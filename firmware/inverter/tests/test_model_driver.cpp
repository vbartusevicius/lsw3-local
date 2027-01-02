// Runs the whole driver with a pretended OpenBeken and a simulated inverter: how the choice of the model is made, stored and
// found again. Every start of the program is a restart of the logger. Prints the file at the end.
#include "pretended_openbeken.h"
#include "simulated_sofar.h"
#include "src/driver/drv_inverter.h"
#include "src/driver/drv_inverter_net.h"
#include "src/driver/drv_inverter_storage.h"
#include "src/driver/inverter/monitor.h"

static SimulatedInverter simulated = sofar();
static std::set<int> searched;	// registers that were asked for before the inverter was found

// ---- The serial port. The driver sends byte by byte, and the inverter answers a whole question.
static Bytes sending, received;

extern "C" {

void UART_InitReceiveRingBuffer(int) {}
int UART_InitUART(int baud, int, bool) { simulated.open({ static_cast<uint32_t>(baud) }); return 1; }
void UART_SendByte(byte data) { CHECK(Inverter_IsSending()); sending.push_back(data); }
int UART_GetDataSize()
{
	if(!sending.empty() && Inverter_GetLink() != INVERTER_LINK_ONLINE)
		searched.insert(sending[2] << 8 | sending[3]);
	if(!sending.empty())
		simulated.transmit(sending.data(), sending.size());
	sending.clear();
	received.resize(512);
	received.resize(simulated.received(received.data(), received.size()));
	return static_cast<int>(received.size());
}
byte UART_GetByte(int index) { return received[static_cast<size_t>(index)]; }
void UART_ConsumeBytes(int) { simulated.discardInput(); }
void CFG_SetFlag(int, bool) {}
void Inverter_Init(void);
void Inverter_Stop(void);
void Inverter_RunQuickTick(void);
void Inverter_OnEverySecond(void);
void Inverter_AppendInformationToHTTPIndexPage(http_request_t* request, int bPreState);

}

// ---- The second flash chip. An erase takes a while.
static Bytes chip;	// empty: it does not answer
static int erasing = 0;
static uint32_t ticks = 0xFFFF0000;	// starts over soon

extern "C" {

uint32_t InverterClock_Read(void) { return ticks; }
uint32_t InverterClock_PerSecond(void) { return 1000; }
const char* InverterRestart_Name(void) { return "power"; }
const char* InverterRestart_Log(void) { return ""; }
bool InverterFlash_IsThere(void) { return !chip.empty() && !erasing; }
bool InverterFlash_IsBusy(void) { return erasing && erasing--; }
void InverterFlash_Read(uint32_t address, void* data, uint32_t count)
{
	CHECK(locked && !erasing && address + count <= chip.size());
	memcpy(data, &chip[address], count);
}
bool InverterFlash_Program(uint32_t address, const void* data, uint32_t count)
{
	CHECK(locked && !erasing && address + count <= chip.size());
	for(uint32_t i = 0; i < count; i++)
		chip[address + i] &= static_cast<const uint8_t*>(data)[i];
	return true;
}
void InverterFlash_EraseSector(uint32_t address) { CHECK(locked && !erasing); std::fill_n(chip.begin() + address, 4096, 0xFF); erasing = 2; }
void InverterFlash_EraseAll(void) { CHECK(locked && !erasing); std::fill(chip.begin(), chip.end(), 0xFF); erasing = 60; }

}

// ---- The network server's thread, which does not run here
extern "C" {

void rtos_delay_milliseconds(unsigned) {}
int rtos_create_thread(beken_thread_t, int, const char*, beken_thread_function_t, int, beken_thread_arg_t) { return kNoErr; }
void WiFI_GetMacAddress(char* mac) { memset(mac, 1, 6); }

}

static void run(int seconds)
{
	for(int second = 0; second < seconds; second++)
	{
		for(int i = 0; i < 40; i++, g_timeMs += 25)
		{
			simulated.advance(25);
			Inverter_RunQuickTick();
		}
		CHECK(DRV_Mutex_Take(100));
		Inverter_OnEverySecond();
		DRV_Mutex_Free();
		ticks += 1000;
		if(second % 20)	// OpenBeken's own seconds fall behind
			g_secondsElapsed++;
	}
}

static void start()
{
	CHECK(DRV_Mutex_Take(0));
	Inverter_Init();
	DRV_Mutex_Free();
}

static const char* choice() { return Inverter_Monitor().choice() ? Inverter_Monitor().choice()->id() : "auto"; }

static const std::string Host = "Host: 192.168.1.2", Ours = "Origin: http://192.168.1.2", Foreign = "Origin: http://evil.example";
static const std::string Header = "X-Requested-With: solar";

static bool form(const char* id, std::vector<std::string> headers)
{
	return ask(HTTP_POST, "/inverter_all", (std::string("inverter_all?use=") + id).c_str(), headers) == 200;
}
static bool script(const char* id, std::vector<std::string> headers)
{
	return ask(HTTP_POST, "/solar/model", (std::string("solar/model?use=") + id).c_str(), headers) == 200;
}

static void neverChanged()
{
	run(600);
	CHECK(!strcmp(choice(), "auto") && Inverter_GetLink() == INVERTER_LINK_ONLINE && Inverter_Monitor().isRecognised());
	CHECK(command("inverterProfile", "auto") && form("auto", { Host, Ours }) && script("auto", { Host, Header }));
	run(60);
	CHECK(fileWrites == 0 && !fileSystem);
}

static void onlyOwnPagesChoose()
{
	// A link, as any page could have one, only shows the page
	CHECK(ask(HTTP_GET, "/inverter_all", "inverter_all?use=sofar-g3", { Host }) == 200 && !strcmp(choice(), "auto"));
	CHECK(answer.find("<form method='post'>") != std::string::npos && answer.find("href='/inverter_all?use") == std::string::npos);
	for(const Profile* profile : allProfiles())
		CHECK(answer.find(std::string("<button formaction='/inverter_all?use=") + profile->id() + "'>") != std::string::npos);
	CHECK(!script("sofar-g3", { Host, Ours }) && !script("sofar-g3", { Host }) && !script("sofar-g3", { Host, Header, Foreign }));
	CHECK(!form("nonsense", { Host, Ours }) && answer.find("Unknown inverter") != std::string::npos && !script("nonsense", { Host, Header, Ours }));
	CHECK(!command("inverterProfile", "nonsense") && !command("inverterProfile", ""));
	CHECK(!strcmp(choice(), "auto"));
	CHECK(form("deye-hybrid", { Host, Ours }) && !strcmp(choice(), "deye-1p-hybrid"));	// the name of its table, as older versions had it
	CHECK(script("deye-micro", { Host, Header, Ours }) && !strcmp(choice(), "deye-micro"));
	CHECK(command("inverterProfile", "sofar-g3") && !strcmp(choice(), "sofar-g3"));
	run(60);
	CHECK(fileWrites == 1 && files["/inverter.cfg"].find("1 sofar-g3 ") == 0 && files.size() == 1);
}

static void repeatingWritesNothing()
{
	const unsigned answers = Inverter_Monitor().answers();
	for(int i = 0; i < 20; i++)
	{
		CHECK(command("inverterProfile", "sofar-g3") && form("sofar-g3", { Host, Ours }));
		run(15);
	}
	CHECK(fileWrites == 1 && Inverter_GetLink() == INVERTER_LINK_ONLINE && Inverter_Monitor().answers() > answers + 100);
	otaProgress = 1;	// not during an update
	CHECK(command("inverterProfile", "auto"));
	run(60);
	CHECK(fileWrites == 1);
	otaProgress = -1;
	run(2);
	CHECK(fileWrites == 2 && files["/inverter.cfg"].find("1 auto ") == 0);
	CHECK(command("inverterProfile", "sofar-g3"));
	run(20);
	CHECK(fileWrites == 3);
}

static bool network(const char* access, std::vector<std::string> headers)
{
	return ask(HTTP_POST, "/solar/network", (std::string("solar/network?access=") + access).c_str(), headers) == 200;
}

static bool interval(const char* seconds, std::vector<std::string> headers)
{
	return ask(HTTP_POST, "/solar/model", (std::string("solar/model?interval=") + seconds).c_str(), headers) == 200;
}

static bool hasInterval(const char* seconds)
{
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	return answer.find(std::string("\"power_interval\":") + seconds + ",") != std::string::npos;
}

// What MQTT gets of the common values
static size_t statesIn(int seconds)
{
	mqttConnected = true;
	run(2);
	published.clear();
	run(seconds);
	mqttConnected = false;
	size_t states = 0;
	for(const Message& message : published)
		states += message.topic == "logger1/inverter";
	return states;
}

static void readingInterval()
{
	fileWrites = 0;
	files.erase("/reading.cfg");
	CHECK(hasInterval("5") && command("inverterInterval", "5") && interval("5", { Host, Header }));
	CHECK(!interval("3", { Host, Header }) && !interval("1", { Host, Ours }) && !interval("1", { Host, Header, Foreign }) && !command("inverterInterval", ""));
	run(60);
	CHECK(fileWrites == 0 && hasInterval("5"));
	const size_t usual = statesIn(60);
	CHECK(usual >= 5 && usual <= 6);
	CHECK(interval("1", { Host, Header, Ours }) && hasInterval("1"));
	run(20);
	CHECK(fileWrites == 1 && files["/reading.cfg"].find("1 1 ") == 0);
	const size_t quick = statesIn(60);
	printf("states a minute: %zu, and %zu when read every second\n", usual, quick);
	CHECK(quick >= 55 && quick <= 61);
	CHECK(command("inverterInterval", "5"));
	run(20);
	CHECK(fileWrites == 2 && hasInterval("5"));
	CHECK(command("inverterInterval", "2"));	// and it is found again, see test_control_driver.py
	run(20);
	CHECK(fileWrites == 3);
}

static std::string access()
{
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	const size_t at = answer.find("\"access\":\"") + 10;
	return answer.substr(at, answer.find('"', at) - at);
}

static void networkAccess()
{
	fileWrites = 0;
	CHECK(access() == "read");
	CHECK(command("inverterNetwork", "1") && command("inverterNetwork", "read") && network("read", { Host, Header }));
	run(60);
	CHECK(fileWrites == 0);	// nothing to keep
	CHECK(!network("write", { Host, Ours }) && !network("write", { Host }) && !network("write", { Host, Header, Foreign }));
	CHECK(!network("nonsense", { Host, Header, Ours }) && !network("write%201.2.3", { Host, Header, Ours }));
	CHECK(!network("write%20192.168.111.222x", { Host, Header, Ours }) && !network("write%20192.168.111.222%20%20%20%20x", { Host, Header, Ours }));
	CHECK(!command("inverterNetwork", "") && !command("inverterNetwork", "2") && access() == "read");
	CHECK(network("write%20192.168.111.222", { Host, Header, Ours }) && access() == "write 192.168.111.222");
	run(20);
	CHECK(fileWrites == 1 && files["/network.cfg"].find("1 write 192.168.111.222 ") == 0);
	CHECK(command("inverterNetwork", "write") && access() == "write");
	run(20);
	CHECK(fileWrites == 2);
	otaProgress = 1;	// it would be forgotten at the restart
	CHECK(!command("inverterNetwork", "read") && access() == "write");
	otaProgress = -1;
	CHECK(command("inverterNetwork", "write 192.168.111.222"));
	run(20);
	CHECK(command("inverterNetwork", "0") && access() == "off");
	run(1);		// less than before is stored at once
	CHECK(fileWrites == 4 && files["/network.cfg"].find("1 off ") == 0);
	run(20);
	CHECK(command("inverterNetwork", "write"));
	run(20);
	CHECK(DRV_Mutex_Take(0));	// not while the driver is stopped
	Inverter_Stop();
	DRV_Mutex_Free();
	CHECK(!command("inverterNetwork", "read"));
	start();
	run(30);
	CHECK(access() == "write");
	http_request_t request = {};
	answer.clear();
	Inverter_AppendInformationToHTTPIndexPage(&request, 0);
	CHECK(answer.find("Modbus TCP: write. ") != std::string::npos);
}

static size_t missedMessages(const char* topic)
{
	size_t found = 0;
	for(const Message& message : published)
		found += message.topic == topic && message.text.find("{\"timestamp\":18000") == 0 && !message.retained;
	return found;
}

// What the page shows
static uint32_t shownTime()
{
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	const size_t at = answer.find("\"time\":18");
	return at == std::string::npos ? 0 : static_cast<uint32_t>(strtoul(answer.c_str() + at + 7, nullptr, 10));
}

// Exact although OpenBeken's own seconds fall behind, and not taken in by a time server that answers with nothing
static void keepsTheTime()
{
	const uint32_t before = shownTime(), told = deviceTime;
	CHECK(before);
	run(1000);
	CHECK(shownTime() == before + 1000);
	deviceTime = 2085978496;
	timeAnswers++;
	run(100);
	CHECK(shownTime() == before + 1100);
	deviceTime = told + 5000;
	timeAnswers++;
	run(1);
	CHECK(shownTime() == TIME_GetCurrentTimeWithoutOffset() - 1 || shownTime() == TIME_GetCurrentTimeWithoutOffset());
}

static void sendsWhatMqttMissed()
{
	// Without the chip everything else works
	mqttConnected = true;
	run(700);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"storage\":\"no_chip\",\"behind\":false,\"restart\":\"power\",") != std::string::npos && !command("inverterStorage", "clear"));
	chip.assign(8 * 1024 * 1024, 0xFF);
	deviceTime = 1800000000;
	run(700);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"storage\":\"working\",\"behind\":false,\"time\":18000") != std::string::npos);
	CHECK(missedMessages("logger1/inverter/history") == 0);
	const auto told = []
	{
		size_t found = 0;
		for(const Message& message : published)
			found += message.topic == "logger1/inverter/logger" && message.text.find("{\"uptime\":") == 0 && message.text.find(",\"signal\":-60,\"restart\":\"power\"}") != std::string::npos;
		return found;
	};
	const size_t before = told();
	run(600);
	CHECK(told() >= before + 9 && told() <= before + 10);	// once a minute
	keepsTheTime();
	mqttConnected = false;
	run(620);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"behind\":true") != std::string::npos);
	mqttConnected = true;
	mqttConnections++;
	run(15);
	publishFails = true;	// nothing is lost
	run(20);
	publishFails = false;
	// The network does not take anything for a while: what was missed waits, and causes no errors
	const size_t waiting = missedMessages("logger1/inverter/history") + missedMessages("logger1/inverter/history/0");
	connection.snd_buf = 0;
	run(20);
	mqtt_request_t requests[8] = {};
	for(int i = 0; i < 7; i++)
		requests[i].next = &requests[i + 1];
	connection.snd_buf = 1608;
	client.pend_req_queue = requests;
	run(20);
	CHECK(missedMessages("logger1/inverter/history") + missedMessages("logger1/inverter/history/0") == waiting);
	client.pend_req_queue = nullptr;
	run(200);
	const size_t missed = missedMessages("logger1/inverter/history");
	CHECK(missed >= 10 && missed <= 13 && missedMessages("logger1/inverter/history/0") == missed);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"behind\":false") != std::string::npos);
	CHECK(!command("inverterStorage", "") && command("inverterStorage", "clear"));
	run(5);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"storage\":\"clearing\"") != std::string::npos);
	run(120);
	ask(HTTP_GET, "/solar.json", "solar.json", {});
	CHECK(answer.find("\"storage\":\"working\"") != std::string::npos);
	if(!failures)
		puts("missed values arrived");
}

// The model, whether it answers, and what the start wrote
// Recorded messages through the whole driver: what the page orders and gets, and that a restart goes on with it
static std::string messages(const char* ring, const char* from)
{
	CHECK(ask(HTTP_GET, "/solar/messages.json", (std::string("solar/messages.json?ring=") + ring + "&from=" + from).c_str(), { Host }) == 200);
	return answer;
}
static std::string allMessages(const char* ring)
{
	std::string all, next;
	for(int i = 0; i < 2000; i++)
	{
		const std::string part = messages(ring, next.c_str());
		const size_t items = part.find("\"items\":[") + 9, end = part.rfind("],\"next\":");
		CHECK(items <= end && end != std::string::npos);
		const std::string found = part.substr(items, end - items);
		all += (all.empty() || found.empty() ? "" : ",") + found;
		const size_t at = part.find("\"", end + 9);
		if(part.find("\"next\":null") == std::string::npos)
			next = part.substr(at + 1, part.find("\"", at + 1) - at - 1);
		if(part.find("\"more\":false}", end) != std::string::npos)
			return "[" + all + "]";
	}
	CHECK(false);
	return all;
}
static size_t countOf(const std::string& text, const std::string& part)
{
	size_t found = 0;
	for(size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1))
		found++;
	return found;
}
static bool order(const char* what, std::vector<std::string> headers)
{
	return ask(HTTP_POST, "/solar/messages", (std::string("solar/messages?do=") + what).c_str(), headers) == 200;
}

static void recordsMessages(const char* part)
{
	if(!strcmp(part, "nochip"))
	{
		run(30);
		CHECK(messages("notable", "tail") == "{\"state\":\"no_chip\",\"empty\":true,\"items\":[],\"next\":null,\"more\":false}");
		CHECK(!order("record", { Host, Header }));
		return;
	}
	chip.assign(8 << 20, 0x00);
	deviceTime = 1800000000;
	run(30);
	CHECK(messages("notable", "tail").find("{\"state\":\"off\",\"empty\":true,\"items\":[]") == 0 && !files.count("/messages.cfg"));
	CHECK(!order("record", { Host, Ours }) && !order("record", { Host, Header, Foreign }) && !order("nonsense", { Host, Header }) && !order("stop", { Host, Header }));
	CHECK(order("record", { Host, Header, Ours }) && !order("record", { Host, Header }));	// one at a time
	run(12);
	CHECK(files["/messages.cfg"] == "1" && messages("notable", "tail").find("{\"state\":\"recording\",\"empty\":false") == 0);
	timeAnswers++;
	run(300);
	CHECK(!order("record", { Host, Header }) && !order("delete", { Host, Header }));
	CHECK(command("inverterControl", "control on") && command("inverterControl", "storage_mode self_use"));
	run(10);
	// A place from another log, or nonsense, is the oldest one
	for(const char* from : { "99999.12.0", "1.9999999.0", "x", "1.13.0", "-1.-1.-1", "1.12.999999" })
		CHECK(messages("notable", from).find("\"next\":\"") != std::string::npos);
	const std::string notable = allMessages("notable"), reads = allMessages("reads");
	CHECK(countOf(notable, "\"by\":\"console\",\"is\":\"ok\",\"do\":\"write\"") == 1 && countOf(notable, "firmware 1.2.3") == 1);
	CHECK(countOf(reads, "\"is\":\"ok\"") > 150);
	printf("MESSAGES %s\nMESSAGES %s\n", notable.c_str(), reads.c_str());
	CHECK(order("stop", { Host, Header }));
	run(8);
	CHECK(files["/messages.cfg"] == "0" && messages("notable", "tail").find("{\"state\":\"off\",\"empty\":false") == 0);
	const std::string kept = allMessages("reads");
	run(60);
	CHECK(allMessages("reads") == kept && order("delete", { Host, Header }));	// nothing was added
	run(12);
	CHECK(allMessages("reads") == "[]" && allMessages("notable") == "[]" && messages("reads", "tail").find("\"empty\":true") != std::string::npos);
	// Erasing the whole chip while it records: it goes on afterwards
	CHECK(order("record", { Host, Header }));
	run(12);
	for(int i = 0; i < 5 && !command("inverterStorage", "clear"); i++)	// not while a sector is erased
		run(1);
	CHECK(messages("reads", "tail").find("\"next\":null,\"more\":true") != std::string::npos);
	run(120);
	CHECK(countOf(allMessages("reads"), "\"is\":\"ok\"") > 20 && Inverter_GetLink() == INVERTER_LINK_ONLINE);
}

// The file says that it was recording before the restart
static void recordsAfterARestart()
{
	chip.assign(8 << 20, 0xFF);
	files["/messages.cfg"] = "1";
	fileSystem = true;
	run(90);
	CHECK(countOf(allMessages("notable"), "Logger restarted, firmware 1.2.3") == 1 && countOf(allMessages("reads"), "\"is\":\"ok\"") > 10 && fileWrites == 0);
}

static void printState(const char* title)
{
	printf("%s: model=%s link=%d recognised=%d windows=%zu saves=%d\n", title, choice(), static_cast<int>(Inverter_GetLink()),
		Inverter_Monitor().isRecognised(), simulated.writes.size(), fileWrites);
}

int main(int count, char** arguments)
{
	mqttConnected = false;
	const std::string mode = count > 1 ? arguments[1] : "";
	for(int i = 2; i + 1 < count; i += 2)
	{
		fileSystem = true;
		files[arguments[i]] = std::string(arguments[i + 1]) + "\n";
	}
	if(mode == "deye")
	{
		simulated.registers.clear();
		simulated.set(0, { 0x0500, 1, 0x0104 });
		putText(simulated, 3, "2301234567");
		simulated.set(500, { 2 });
		simulated.set(0x1110, { 3 });
	}
	simulated.on = mode != "silent";
	start();
	if(mode.empty())
	{
		neverChanged();
		onlyOwnPagesChoose();
		repeatingWritesNothing();
		readingInterval();
		networkAccess();
	}
	else if(mode == "storage")
		sendsWhatMqttMissed();
	else if(mode == "messages" || mode == "nochip")
	{
		modeWritesAllowed = true;
		recordsMessages(mode.c_str());
	}
	else if(mode == "restarted")
		recordsAfterARestart();
	else
	{
		if(mode == "startup")	// what somebody has in the startup command
			CHECK(command("inverterProfile", "sofar-g3"));
		run(600);
		// A fixed model is asked for its own fingerprint only, from the first question
		CHECK((searched == std::set<int>{ 0x0404, 0x0445 } || searched == std::set<int>{ 0x0445 }) == (strcmp(choice(), "auto") != 0));
		printState("start");
		if(mode == "deye")
		{
			CHECK(command("inverterControl", "control on") && command("inverterControl", "battery_mode standby"));
			CHECK(!command("inverterControl", "storage_mode self_use"));
			run(600);
			ask(HTTP_GET, "/solar/control.json", "solar/control.json", {});
			CHECK(answer.find("\"condition\":\"not_recognised\"") != std::string::npos && simulated.writes.empty());
		}
		printf("access: %s\n", access().c_str());
		printf("interval: %u\n", static_cast<unsigned>(Inverter_Monitor().readingPace().seconds));
		CHECK(DRV_Mutex_Take(0));	// stopping and starting the driver keeps the choice
		Inverter_Stop();
		Inverter_Init();
		DRV_Mutex_Free();
		run(30);
		printState("again");
	}
	CHECK(forbiddenRequests == 0);
	for(const auto& file : files)
		printf("FILE %s %s", file.first.c_str(), file.second.c_str());
	if(failures)
		printf("%d checks FAILED\n", failures);
	return failures != 0;
}
