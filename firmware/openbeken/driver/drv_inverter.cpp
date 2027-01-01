// Connects the inverter library to OpenBeken: serial port, web page, MQTT and Home Assistant. Read only, except for
// drv_inverter_control.cpp, and for what drv_inverter_net.cpp passes on when the owner allows it.
// Everything about inverters themselves is in the inverter folder.

extern "C" {
#include "../new_common.h"
#include "../new_pins.h"
#include "../new_cfg.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../httpserver/new_http.h"
#include "../mqtt/new_mqtt.h"
#include "../hal/hal_wifi.h"
#include "drv_uart.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
}

#include "drv_inverter.h"
#include "drv_inverter_control.h"
#include "drv_inverter_file.h"
#include "drv_inverter_net.h"
#include "drv_inverter_storage.h"
#include "drv_inverter_web.h"
#include "inverter/control/stopwatch.h"
#include "inverter/history.h"
#include "inverter/line_test.h"
#include "inverter/model_choice.h"
#include "inverter/publish.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

class ObkSerialPort final : public SerialPort
{
public:
	void open(BaudRate baud) override
	{
		// 125-register answer is 255 bytes; the ring needs one byte of headroom.
		UART_InitReceiveRingBuffer(512);
		UART_InitUART(static_cast<int>(baud.value), 0, false);
	}

	void discardInput() override
	{
		UART_ConsumeBytes(UART_GetDataSize());
	}

	void transmit(const uint8_t* data, size_t length) override
	{
		sending = true;
		for(size_t i = 0; i < length; i++)
			UART_SendByte(data[i]);
		sending = false;
	}

	size_t received(uint8_t* data, size_t capacity) override
	{
		const size_t waiting = static_cast<size_t>(UART_GetDataSize());
		const size_t length = waiting < capacity ? waiting : capacity;
		for(size_t i = 0; i < length; i++)
			data[i] = UART_GetByte(static_cast<int>(i));
		return length;
	}

	bool isSending() const { return sending; }

private:
	volatile bool sending = false;
};

// Sends one message a second, so the MQTT buffer never fills up: the common values every ten seconds, and in between
// the details and the introduction of new entities to Home Assistant. What MQTT missed comes on top, a few a second, and so
// do the common values while the owner has them read more often than usual.
class MqttPublisher
{
public:
	void everySecond(const Monitor& monitor)
	{
		const bool isConnected = Main_HasMQTTConnected();
		if((isConnected && !connected) || monitor.profile() != profile)
			announceAgain();
		if(monitor.link() != link)
			second = 0;
		connected = isConnected;
		profile = monitor.profile();
		link = monitor.link();
		if(connected && !buffer)
			buffer = static_cast<char*>(os_malloc(BufferSize));
		if(!connected || !buffer)
			return;
		sendMissed();	// first, because now the network had the most time to take what was sent before
		const int turn = static_cast<int>(second % StateSeconds);
		sendNow(monitor);
		const ReadingPace pace = monitor.readingPace();
		if(turn && pace.isQuick() && turn % pace.seconds == 0)
			sendState(monitor, true);
	}

	void announceAgain()
	{
		memset(announced, 0, sizeof(announced));
		second = 0;
		loggerSent.stop();
		InverterControl_AnnounceAgain();
	}

	void setPrefix(const char* topic)
	{
		strncpy(prefix, topic, sizeof(prefix) - 1);
	}

private:
	static const size_t BufferSize = 1792;
	static const int StateSeconds = 10;
	static const int MissedAtOnce = 4;
	static constexpr Millis LoggerPeriod = 60000;

	void sendNow(const Monitor& monitor)
	{
		const int turn = second++ % StateSeconds;
		const bool controlMayGo = turn && !controlWentLast;
		controlWentLast = controlMayGo && sendControl();
		if(controlWentLast)
			return;
		if(turn == 0)
			sendState(monitor);
		else if(!loggerSent.isRunning() || loggerSent.passed(g_timeMs, LoggerPeriod))
			sendLogger();
		else if(turn % 2)
			announceNext(monitor);
		else
			sendDetails(monitor);
	}

	void sendMissed()
	{
		for(int i = 0; i < MissedAtOnce; i++)
		{
			char topicBuffer[32];
			Text topic(topicBuffer, sizeof(topicBuffer)), text(buffer, BufferSize);
			if(!InverterStorage_NextMessage(topic, text))
				continue;
			if(!InverterStorage_MqttHasRoom(topic.length() + text.length()) || !publish(CFG_GetMQTTClientId(), topicBuffer, 0))
				return;
			InverterStorage_MessageSent();
		}
	}

	bool publish(const char* topic, const char* channel, int flags)
	{
		return MQTT_Publish(topic, channel, buffer, flags) == OBK_PUBLISH_OK;
	}

	bool isAnnounced(size_t index) const { return announced[index / 8] >> index % 8 & 1; }

	static Device describeUs(char (&url)[32])
	{
		snprintf(url, sizeof(url), "http://%s", HAL_GetMyIPString());
		return { CFG_GetDeviceName(), CFG_GetShortDeviceName(), CFG_GetMQTTClientId(), USER_SW_VER, url };
	}

	bool sendControl()
	{
		char url[32];
		return InverterControl_SendNext(prefix, describeUs(url), buffer, BufferSize);
	}

	// An extra one is left out on a connection that is too slow for it
	void sendState(const Monitor& monitor, bool isExtra = false)
	{
		Text text(buffer, BufferSize);
		writeState(monitor, text);
		if(text.fits() && (!isExtra || InverterStorage_MqttHasRoom(text.length())))
			publish(CFG_GetMQTTClientId(), "inverter", 0);
	}

	void sendLogger()
	{
		Text text(buffer, BufferSize);
		writeLogger(InverterWeb_LoggerFacts(), text);
		if(publish(CFG_GetMQTTClientId(), "inverter/logger", 0))
			loggerSent.start(g_timeMs);
	}

	void sendDetails(const Monitor& monitor)
	{
		for(size_t tried = 0; tried < detailMessages(monitor); tried++)
		{
			const size_t message = nextDetails++ % detailMessages(monitor);
			Text text(buffer, BufferSize);
			if(!writeDetails(monitor, message, text) || !text.fits())
				continue;
			char topicBuffer[24];
			Text topic(topicBuffer, sizeof(topicBuffer));
			topic.addFormat("inverter/%u", static_cast<unsigned>(message));
			publish(CFG_GetMQTTClientId(), topicBuffer, 0);
			return;
		}
	}

	void announceNext(const Monitor& monitor)
	{
		for(size_t i = 0; i < entityCount(monitor) && i < MaxEntities; i++)
		{
			if(isAnnounced(i) || !entityHasValue(monitor, i))
				continue;
			char topicBuffer[160];
			Text topic(topicBuffer, sizeof(topicBuffer));
			topic.addFormat("%s/%s_", entityComponent(monitor, i), CFG_GetDeviceName());
			writeEntityKey(monitor, i, topic);
			topic.add("/config");
			Text text(buffer, BufferSize);
			char url[32];
			writeDiscovery(monitor, i, describeUs(url), text);
			if(!text.fits() || !topic.fits()
				|| publish(prefix, topicBuffer, OBK_PUBLISH_FLAG_RETAIN))
				announced[i / 8] = static_cast<uint8_t>(announced[i / 8] | 1 << i % 8);
			return;
		}
	}

	bool connected = false;
	bool controlWentLast = false;
	const Profile* profile = nullptr;
	Link link = Link::Silent;
	unsigned second = 0;
	size_t nextDetails = 0;
	Stopwatch loggerSent;
	uint8_t announced[MaxEntities / 8] = {};
	char prefix[32] = "homeassistant";
	char* buffer = nullptr;	// from the free memory, because the fixed part is almost full; kept from the first message on
};

ObkSerialPort serialPort;
Monitor monitor(serialPort, detectableProfiles());
LineTest lineTest(serialPort);
History history;
MqttPublisher publisher;
InverterFile modelFile("/inverter.cfg");
InverterFile paceFile("/reading.cfg");
bool running;
bool testing;	// reading stops while someone uses the line test

// Stock firmware also waits before its first question
const Millis StartPause = 20000;

const char* describeVerdict(Verdict verdict)
{
	switch(verdict)
	{
		case Verdict::Silent: return "no answer";
		case Verdict::Refused: return "refused";
		case Verdict::Different: return "not this one";
		case Verdict::Match: return "matches";
		default: return "not tried yet";
	}
}

void printSearch(http_request_t* request)
{
	poststr(request, monitor.link() == Link::Unknown ? "<h4>Inverter: it answers, but it is not a supported model</h4>"
		: "<h4>Inverter: no answer. This is normal while it is switched off</h4>");
	const ProfileList profiles = monitor.profiles();
	for(size_t i = 0; i < profiles.size(); i++)
		hprintf255(request, "<h5>%s: %s</h5>", profiles[i]->name(), describeVerdict(monitor.verdict(i)));
}

const char* direction(Metric metric, int32_t value)
{
	if(metric == Metric::GridPower)
		return value > 0 ? " (exporting)" : value < 0 ? " (importing)" : "";
	if(metric == Metric::BatteryPower)
		return value > 0 ? " (charging)" : value < 0 ? " (discharging)" : "";
	return "";
}

void printValues(http_request_t* request)
{
	const Status status = monitor.status();
	hprintf255(request, "<h4>%s %s</h4>", monitor.profile()->name(), monitor.identity().serial);
	if(status.state)
		hprintf255(request, "<h4>%s%s%s</h4>", status.state, status.mode ? ", " : "", status.mode ? status.mode : "");
	if(status.fault)
		hprintf255(request, "<h4>Faults: %s</h4>", status.faults);
	poststr(request, "<table style='width:100%'>");
	for(const Sensor& sensor : monitor.profile()->sensors())
	{
		int32_t value;
		if(!readSensor(sensor, monitor.registers(), value))
			continue;
		const MetricInfo& info = describe(sensor.metric);
		char number[16];
		Text text(number, sizeof(number));
		writeNumber(text, value, sensor.decimals);
		hprintf255(request, "<tr><td>%s%s</td><td style='text-align:right'>%s %s</td></tr>", info.name,
			direction(sensor.metric, value), number, info.unit ? info.unit : "");
	}
	poststr(request, "</table>");
}

int http_fn_inverter(http_request_t* request)
{
	constexpr size_t Size = 1792;
	char* buffer = static_cast<char*>(os_malloc(Size));
	http_setup(request, httpMimeTypeJson);
	if(buffer && DRV_Mutex_Take(500))
	{
		Text text(buffer, Size);
		writeState(monitor, text);
		DRV_Mutex_Free();
		poststr(request, buffer);
	}
	os_free(buffer);
	poststr(request, NULL);
	return 0;
}

// All details, a few at a time so that a slow browser never holds up reading the inverter
void printDetails(http_request_t* request)
{
	static const size_t RowsAtOnce = 16;
	poststr(request, "<table style='width:100%'>");
	for(size_t first = 0;; first += RowsAtOnce)
	{
		char rows[RowsAtOnce * 160];
		Text text(rows, sizeof(rows));
		if(!DRV_Mutex_Take(500))
			break;
		const Details& details = monitor.details();
		const bool more = first < details.count();
		for(size_t i = first; i < first + RowsAtOnce && i < details.count(); i++)
		{
			char value[128];
			Text valueText(value, sizeof(value));
			if(!details.writeValue(i, monitor.registers(), valueText))
				continue;
			const char* unit = unitOf(details.field(i));
			text.addFormat("<tr><td>%s</td><td style='text-align:right'>%s %s</td></tr>", details.field(i).name, value, unit ? unit : "");
		}
		DRV_Mutex_Free();
		if(!more)
			break;
		poststr(request, rows);
	}
	poststr(request, "</table>");
}

// Buttons, because following a link must not change anything. Each says in its address what it chooses: a browser may send the
// contents of a form separately, and OpenBeken does not wait for them.
void printChoices(http_request_t* request)
{
	const Profile* choice = monitor.choice();
	hprintf255(request, "<h4>Choose the inverter</h4><p>Now: %s</p><form method='post'>", choice ? choice->name() : "recognised automatically");
	poststr(request, "<button formaction='/inverter_all?use=auto'>Recognise it automatically</button><br>");
	for(const Profile* profile : allProfiles())
		hprintf255(request, "<button formaction='/inverter_all?use=%s'>%s</button> (%s)<br>", profile->id(), profile->name(), profile->id());
	poststr(request, "</form><p>The choice is kept after a restart. An <b>inverterProfile</b> in Config, Startup command, goes "
		"before it, and is not needed any more.</p>");
}

const char* lineOfChoice(char (&buffer)[LongestLine])
{
	Text text(buffer, sizeof(buffer));
	writeChoice(monitor.choice(), text);
	return buffer;
}

void loadChoice()
{
	const Profile* choice = nullptr;
	const char* line = modelFile.load();
	if(line[0] && !parseChoice(line, allProfiles(), choice))
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the stored model is damaged or unknown, so it is recognised automatically");
	if(choice)
		monitor.choose(choice, g_timeMs);
	char buffer[LongestLine];
	modelFile.standsFor(lineOfChoice(buffer));
}

const char* lineOfPace(char (&buffer)[LongestLine])
{
	Text text(buffer, sizeof(buffer));
	writePace(monitor.readingPace(), text);
	return buffer;
}

void loadPace()
{
	ReadingPace pace;
	const char* line = paceFile.load();
	if(line[0] && !parseStoredPace(line, pace))
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the stored reading interval is damaged, so power is read every 5 seconds");
	monitor.setPace(pace);
	char buffer[LongestLine];
	paceFile.standsFor(lineOfPace(buffer));
}

bool setPace(const char* seconds)
{
	ReadingPace pace;
	if(!parsePace(seconds, pace) || !DRV_Mutex_Take(500))
		return false;
	monitor.setPace(pace);
	DRV_Mutex_Free();
	return true;
}

bool choose(const char* id)
{
	const Profile* profile = findProfile(allProfiles(), id);
	if((!profile && strcmp(id, "auto")) || !DRV_Mutex_Take(500))
		return false;
	if(profile != monitor.choice())	// a startup command repeats it at every start
		monitor.choose(profile, g_timeMs);
	DRV_Mutex_Free();
	return true;
}

int finishPage(http_request_t* request)
{
	printChoices(request);
	poststr(request, htmlFooterReturnToMainPage);
	http_html_end(request);
	poststr(request, NULL);
	return 0;
}

int http_fn_inverter_all(http_request_t* request)
{
	http_setup(request, httpMimeTypeHTML);
	http_html_start(request, "Inverter");
	printDetails(request);
	return finishPage(request);
}

int http_fn_inverter_choose(http_request_t* request)
{
	char id[48];
	const bool good = http_getArg(request->url, "use", id, sizeof(id)) && choose(id);
	if(!good)
		request->responseCode = 400;
	http_setup(request, httpMimeTypeHTML);
	http_html_start(request, "Inverter");
	poststr(request, good ? "<h4>Chosen. Give it a minute, then <a href='/inverter_all'>look again</a>.</h4>"
		: "<h4>Unknown inverter</h4>");
	return finishPage(request);
}

long numberArgument(http_request_t* request, const char* name, long otherwise)
{
	char text[16];
	return http_getArg(request->url, name, text, sizeof(text)) ? strtol(text, NULL, 0) : otherwise;
}

// inverter_test?baud=9600&function=3&start=0x400&count=50&time=3000 asks once. Without count it only listens.
// inverter_test shows the result, inverter_test?resume=1 goes back to normal.
void startLineTest(http_request_t* request)
{
	const long baud = numberArgument(request, "baud", 9600), count = numberArgument(request, "count", 0);
	const long time = numberArgument(request, "time", 3000);
	if(baud < 1200 || baud > 921600 || count < 0 || count > RegisterRange::MaxCount || time < 100 || time > 600000)
		return;
	const Request question = { { static_cast<uint32_t>(baud) }, { static_cast<uint8_t>(numberArgument(request, "unit", 1)) },
		{ numberArgument(request, "function", 3) == 4 ? FunctionCode::ReadInput : FunctionCode::ReadHolding,
			static_cast<uint16_t>(numberArgument(request, "start", 0)), static_cast<uint8_t>(count) } };
	testing = true;
	lineTest.begin(question.baud, count ? &question : nullptr, static_cast<Millis>(time), g_timeMs);
}

int http_fn_inverter_test(http_request_t* request)
{
	http_setup(request, httpMimeTypeJson);
	if(DRV_Mutex_Take(500))
	{
		if(numberArgument(request, "resume", 0))
		{
			testing = false;
			lineTest.stop();
			monitor.start(g_timeMs);
		}
		else if(numberArgument(request, "time", 0))
			startLineTest(request);
		hprintf255(request, "{\"testing\":%s,\"running\":%s,\"first_ms\":%u,\"last_ms\":%u,\"bytes\":\"", testing ? "true" : "false",
			lineTest.running() ? "true" : "false", static_cast<unsigned>(lineTest.firstByteAfter()),
			static_cast<unsigned>(lineTest.lastByteAfter()));
		for(size_t i = 0; i < lineTest.length(); i++)
			hprintf255(request, "%02x", static_cast<unsigned>(lineTest.bytes()[i]));
		poststr(request, "\"}");
		DRV_Mutex_Free();
	}
	poststr(request, NULL);
	return 0;
}

commandResult_t changeInterval(const void*, const char*, const char* args, int)
{
	return setPace(args) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

commandResult_t chooseProfile(const void*, const char*, const char* args, int)
{
	return choose(args) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

}

inverter::Monitor& Inverter_Monitor() { return monitor; }
inverter::History& Inverter_History() { return history; }
bool Inverter_Choose(const char* id) { return choose(id); }
bool Inverter_SetPace(const char* seconds) { return setPace(seconds); }

extern "C" {

InverterLink Inverter_GetLink(void)
{
	if(!running)
		return INVERTER_LINK_OFF;
	switch(monitor.link())
	{
		case Link::Online: return INVERTER_LINK_ONLINE;
		case Link::Unknown: return INVERTER_LINK_UNKNOWN;
		default: return INVERTER_LINK_SILENT;
	}
}

bool Inverter_HasFault(void)
{
	return running && monitor.status().fault;
}

unsigned int Inverter_AnswerCount(void)
{
	return monitor.answers();
}

bool Inverter_IsSending(void)
{
	return serialPort.isSending();
}

void Inverter_Init(void)
{
	CFG_SetFlag(OBK_FLAG_USE_SECONDARY_UART, true);
	static bool loaded = false;
	if(!loaded)
	{
		loadChoice();
		loadPace();
	}
	loaded = true;
	monitor.start(g_timeMs, StartPause);
	testing = false;
	running = true;
	// OpenBeken takes the first one the address starts with, so the longer one goes first
	HTTP_RegisterCallback("/inverter_test", HTTP_GET, http_fn_inverter_test, 1);
	HTTP_RegisterCallback("/inverter_all", HTTP_GET, http_fn_inverter_all, 1);
	HTTP_RegisterCallback("/inverter_all", HTTP_POST, http_fn_inverter_choose, 1);
	HTTP_RegisterCallback("/inverter", HTTP_GET, http_fn_inverter, 1);
	//cmddetail:{"name":"inverterProfile","args":"[auto or profile name]",
	//cmddetail:"descr":"Fixes the inverter model when automatic detection does not recognise it, also over a restart. auto goes back. The page /inverter_all lists the names.",
	//cmddetail:"fn":"chooseProfile","file":"driver/drv_inverter.cpp","requires":"",
	//cmddetail:"examples":"inverterProfile auto"}
	CMD_RegisterCommand("inverterProfile", chooseProfile, NULL);
	//cmddetail:{"name":"inverterInterval","args":"[1, 2, 5 or 10]",
	//cmddetail:"descr":"How often solar, grid, home and battery power are read, in seconds. Kept over a restart. 5 is the default.",
	//cmddetail:"fn":"changeInterval","file":"driver/drv_inverter.cpp","requires":"",
	//cmddetail:"examples":"inverterInterval 5"}
	CMD_RegisterCommand("inverterInterval", changeInterval, NULL);
	InverterControl_Init();
	InverterNetwork_Init();
	InverterWeb_Init();
	InverterStorage_Init();
}

void Inverter_Stop(void)
{
	InverterNetwork_Stop();
	running = false;
}

void Inverter_RunQuickTick(void)
{
	if(testing)
		lineTest.tick(g_timeMs);
	else
		monitor.tick(g_timeMs);
}

void Inverter_OnEverySecond(void)
{
	static Link reported = Link::Silent;
	if(monitor.link() != reported)
	{
		reported = monitor.link();
		ADDLOG_INFO(LOG_FEATURE_DRV, "Inverter: %s", monitor.profile() ? monitor.profile()->name()
			: reported == Link::Unknown ? "not a supported model" : "no answer");
	}
	if(monitor.profile())
	{
		const Readings readings(*monitor.profile(), monitor.registers());
		history.sample(&readings, g_timeMs);
	}
	else
		history.sample(nullptr, g_timeMs);
	char line[LongestLine];
	modelFile.everySecond(lineOfChoice(line), false);
	paceFile.everySecond(lineOfPace(line), false);
	InverterControl_OnEverySecond();
	InverterNetwork_OnEverySecond();
	InverterStorage_OnEverySecond();
	publisher.everySecond(monitor);
}

void Inverter_OnHassDiscovery(const char* topic)
{
	publisher.setPrefix(topic);
	publisher.announceAgain();
}

void Inverter_AppendInformationToHTTPIndexPage(http_request_t* request, int bPreState)
{
	if(bPreState)
		return;
	if(monitor.profile())
		printValues(request);
	else
		printSearch(request);
	hprintf255(request, "<h5>%s, %u baud. %u answers, %u failed reads. <a href='/solar'>Overview</a>, <a href='/inverter_all'>all values and models</a>, <a href='/inverter'>JSON</a></h5>",
		InverterControl_IsOn() ? "Changes allowed" : "Read only", static_cast<unsigned>(monitor.speed().value), static_cast<unsigned>(monitor.answers()), static_cast<unsigned>(monitor.failures()));
	char buffer[24];
	Text access(buffer, sizeof(buffer));
	writeAccess(monitor.guestAccess(), access);
	hprintf255(request, "<h5>Modbus TCP: %s. %u clients, %u reads, %u writes</h5>", buffer, InverterNetwork_ClientCount(),
		InverterNetwork_ReadCount(), static_cast<unsigned>(monitor.guestWrites().total()));
}

}

#endif
