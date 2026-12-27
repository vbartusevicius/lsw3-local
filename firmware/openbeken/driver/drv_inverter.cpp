// Connects the inverter library to OpenBeken: serial port, web page, MQTT and Home Assistant. Read only.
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
#include "drv_uart.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
}

#include "drv_inverter.h"
#include "inverter/line_test.h"
#include "inverter/publish.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

class ObkSerialPort final : public SerialPort
{
public:
	void open(BaudRate baud) override
	{
		UART_InitReceiveRingBuffer(256);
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
// the details and the introduction of new entities to Home Assistant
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
		if(!connected)
			return;
		const int turn = second++ % StateSeconds;
		if(turn == 0)
			sendState(monitor);
		else if(turn % 2)
			announceNext(monitor);
		else
			sendDetails(monitor);
	}

	void announceAgain()
	{
		memset(announced, 0, sizeof(announced));
		second = 0;
	}

	void setPrefix(const char* topic)
	{
		strncpy(prefix, topic, sizeof(prefix) - 1);
	}

private:
	static const int StateSeconds = 10;
	static const size_t MaxEntities = 768;

	bool isAnnounced(size_t index) const { return announced[index / 8] >> index % 8 & 1; }

	void sendState(const Monitor& monitor)
	{
		Text text(buffer, sizeof(buffer));
		writeState(monitor, text);
		if(text.fits())
			MQTT_Publish(CFG_GetMQTTClientId(), "inverter", buffer, 0);
	}

	void sendDetails(const Monitor& monitor)
	{
		for(size_t tried = 0; tried < detailMessages(monitor); tried++)
		{
			const size_t message = nextDetails++ % detailMessages(monitor);
			Text text(buffer, sizeof(buffer));
			if(!writeDetails(monitor, message, text) || !text.fits())
				continue;
			char topicBuffer[24];
			Text topic(topicBuffer, sizeof(topicBuffer));
			topic.addFormat("inverter/%u", static_cast<unsigned>(message));
			MQTT_Publish(CFG_GetMQTTClientId(), topicBuffer, buffer, 0);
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
			topic.addFormat("sensor/%s_", CFG_GetDeviceName());
			writeEntityKey(monitor, i, topic);
			topic.add("/config");
			Text text(buffer, sizeof(buffer));
			const Device device = { CFG_GetDeviceName(), CFG_GetShortDeviceName(), CFG_GetMQTTClientId() };
			writeDiscovery(monitor, i, device, text);
			if(!text.fits() || !topic.fits()
				|| MQTT_Publish(prefix, topicBuffer, buffer, OBK_PUBLISH_FLAG_RETAIN) == OBK_PUBLISH_OK)
				announced[i / 8] = static_cast<uint8_t>(announced[i / 8] | 1 << i % 8);
			return;
		}
	}

	bool connected = false;
	const Profile* profile = nullptr;
	Link link = Link::Silent;
	unsigned second = 0;
	size_t nextDetails = 0;
	uint8_t announced[MaxEntities / 8] = {};
	char prefix[32] = "homeassistant";
	char buffer[1792];
};

ObkSerialPort serialPort;
Monitor monitor(serialPort, detectableProfiles());
LineTest lineTest(serialPort);
MqttPublisher publisher;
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
	static char buffer[1792];
	http_setup(request, httpMimeTypeJson);
	if(DRV_Mutex_Take(500))
	{
		Text text(buffer, sizeof(buffer));
		writeState(monitor, text);
		poststr(request, buffer);
		DRV_Mutex_Free();
	}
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

void printChoices(http_request_t* request)
{
	poststr(request, "<h4>Choose the inverter</h4><p><a href='/inverter_all?use=auto'>Recognise it automatically</a></p>");
	for(const Profile* profile : allProfiles())
		hprintf255(request, "<a href='/inverter_all?use=%s'>%s</a> (%s)<br>", profile->id(), profile->name(), profile->id());
	poststr(request, "<p>The choice lasts until a restart. To keep it, put <b>startDriver Inverter; inverterProfile NAME</b> in "
		"Config, Startup command.</p>");
}

bool choose(const char* id)
{
	const Profile* profile = findProfile(allProfiles(), id);
	if((!profile && strcmp(id, "auto")) || !DRV_Mutex_Take(500))
		return false;
	monitor.choose(profile, g_timeMs);
	DRV_Mutex_Free();
	return true;
}

int http_fn_inverter_all(http_request_t* request)
{
	char id[48];
	http_setup(request, httpMimeTypeHTML);
	http_html_start(request, "Inverter");
	if(http_getArg(request->url, "use", id, sizeof(id)))
		poststr(request, choose(id) ? "<h4>Chosen. Give it a minute, then look again.</h4>" : "<h4>Unknown inverter</h4>");
	else
		printDetails(request);
	printChoices(request);
	poststr(request, htmlFooterReturnToMainPage);
	http_html_end(request);
	poststr(request, NULL);
	return 0;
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

commandResult_t chooseProfile(const void*, const char*, const char* args, int)
{
	return choose(args) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

}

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

bool Inverter_IsSending(void)
{
	return serialPort.isSending();
}

void Inverter_Init(void)
{
	CFG_SetFlag(OBK_FLAG_USE_SECONDARY_UART, true);
	monitor.start(g_timeMs, StartPause);
	testing = false;
	running = true;
	// OpenBeken takes the first one the address starts with, so the longer one goes first
	HTTP_RegisterCallback("/inverter_test", HTTP_GET, http_fn_inverter_test, 1);
	HTTP_RegisterCallback("/inverter_all", HTTP_GET, http_fn_inverter_all, 1);
	HTTP_RegisterCallback("/inverter", HTTP_GET, http_fn_inverter, 1);
	//cmddetail:{"name":"inverterProfile","args":"[auto or profile name]",
	//cmddetail:"descr":"Chooses the inverter model by hand when automatic detection does not recognise it. The page /inverter_all lists the names.",
	//cmddetail:"fn":"chooseProfile","file":"driver/drv_inverter.cpp","requires":"",
	//cmddetail:"examples":"inverterProfile auto"}
	CMD_RegisterCommand("inverterProfile", chooseProfile, NULL);
}

void Inverter_Stop(void)
{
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
	hprintf255(request, "<h5>Read only, %u baud. %u answers, %u failed reads. <a href='/inverter_all'>All values and models</a>, <a href='/inverter'>JSON</a></h5>",
		static_cast<unsigned>(monitor.speed().value), static_cast<unsigned>(monitor.answers()), static_cast<unsigned>(monitor.failures()));
}

}

#endif
