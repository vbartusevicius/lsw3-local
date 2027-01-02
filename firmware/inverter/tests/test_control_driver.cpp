// Runs the driver's part of battery control (drv_inverter_control.cpp and drv_inverter_web.cpp) with a pretended OpenBeken:
// what it subscribes to, publishes, stores and answers. Exit code 0 means every check passed.
#include "pretended_openbeken.h"
#include "simulated_sofar.h"
#include "invented_brand.h"
#include "src/driver/drv_inverter.h"
#include "src/driver/drv_inverter_control.h"
#include "src/driver/drv_inverter_file.h"
#include "src/driver/drv_inverter_net.h"
#include "src/driver/drv_inverter_storage.h"
#include "src/driver/drv_inverter_web.h"
#include "src/driver/inverter/history.h"
#include "src/driver/inverter/publish.h"

static InverterLink link = INVERTER_LINK_ONLINE;

static SimulatedInverter simulated = sofar();
// All that the firmware knows, and one whose battery cannot be told a window
static ProfileList profilesAndReserve()
{
	static const ReserveBrand reserve;
	static std::vector<const Profile*> all(detectableProfiles().begin(), detectableProfiles().end());
	all.push_back(&reserve);
	return { all.data(), all.size() };
}
static Monitor monitor(simulated, profilesAndReserve());
static History history;

Monitor& Inverter_Monitor() { return monitor; }
History& Inverter_History() { return history; }
bool Inverter_Choose(const char*) { return false; }
bool Inverter_SetPace(const char*) { return false; }
unsigned InverterNetwork_ClientCount(void) { return 0; }
unsigned InverterNetwork_ReadCount(void) { return 0; }
bool InverterNetwork_Allow(const char*) { return false; }
const char* InverterStorage_State(void) { return "working"; }
bool InverterStorage_IsBehind(void) { return false; }
uint32_t InverterStorage_Time(void) { return 0; }
extern "C" const char* InverterRestart_Name(void) { return "power"; }
extern "C" const char* InverterRestart_Log(void) { return ""; }
extern "C" InverterLink Inverter_GetLink(void) { return link; }

// As the driver does it
static void run(int seconds)
{
	const Device device = { CFG_GetDeviceName(), CFG_GetShortDeviceName(), CFG_GetMQTTClientId(), "1.2.3", "http://192.168.1.2" };
	static char buffer[1792];
	for(int second = 0; second < seconds; second++)
	{
		for(int i = 0; i < 40; i++, g_timeMs += 25)
		{
			simulated.advance(25);
			monitor.tick(g_timeMs);
		}
		CHECK(DRV_Mutex_Take(100));
		InverterControl_OnEverySecond();
		const size_t before = published.size();
		if(mqttConnected)
			CHECK(InverterControl_SendNext("homeassistant", device, buffer, sizeof(buffer)) || published.size() == before);
		CHECK(published.size() <= before + 1);
		DRV_Mutex_Free();
	}
}

static size_t count(const std::string& part, bool emptyOnly = false)
{
	size_t found = 0;
	for(const Message& message : published)
		found += message.topic.find(part) != std::string::npos && (!emptyOnly || message.text.empty());
	return found;
}

static bool command(const char* args) { return command("inverterControl", args); }

static int receive(const std::string& topic, const std::string& payload)
{
	obk_mqtt_request_t request = {};
	const std::string notTerminated = payload + "0";
	request.received = reinterpret_cast<const unsigned char*>(notTerminated.data());
	request.receivedLen = static_cast<int>(payload.size());
	snprintf(request.topic, sizeof(request.topic), "%s", topic.c_str());
	return subscriber(&request);
}

static std::string state()
{
	ask(HTTP_GET, "/solar/control.json", "solar/control.json", {});
	return answer;
}
static bool stateHas(const char* part) { return state().find(part) != std::string::npos; }

static int post(const char* url, std::vector<std::string> headers, bool complete = true)
{
	const int code = ask(HTTP_POST, "/solar/control", url, headers, complete);
	CHECK(answer == (code == 200 ? "{\"ok\":true}" : "{\"ok\":false}"));
	return code;
}

// ---- The tests, in one story

static void nothingWhileOff()
{
	run(3600);
	CHECK(monitor.link() == Link::Online && monitor.writes() == 0);
	// What an earlier run may have left in Home Assistant goes, once
	CHECK(count("homeassistant/", true) == 32 && published.size() == 32 && subscriptions == 0 && fileWrites == 0 && !fileSystem && !InverterControl_IsOn());
	published.clear();
	CHECK(stateHas("\"enabled\":false") && stateHas("\"condition\":\"off\""));
	mqttConnected = false;
	run(5);
	mqttConnected = true;
	InverterControl_AnnounceAgain();
	run(60);
	CHECK(published.empty() && subscriptions == 0 && fileWrites == 0);
}

static void turnedOn()
{
	CHECK(!command("") && !command("control") && !command("control maybe") && !command("nonsense 5") && !command("control  on"));
	CHECK(command("control on") && InverterControl_IsOn() && !locked);
	run(40);
	CHECK(subscriptions == 1 && subscribed == "logger1/inverter/set/+");
	CHECK(count("homeassistant/") == 32 && count("logger1/inverter/control") == 1);
	CHECK(count("homeassistant/select/Logger_1_control_battery_mode/config") == 1 && count("homeassistant/number/Logger_1_control_charge_floor/config") == 1);
	for(const Message& message : published)
		CHECK(message.retained == (message.topic.find("homeassistant/") == 0) && !message.text.empty());
	CHECK(fileWrites == 1 && files["/battery.cfg"].find("1 1 monitor ") == 0 && monitor.writes() == 0);
	published.clear();
	run(600);
	CHECK(count("logger1/inverter/control") == 10 && count("homeassistant/") == 0 && fileWrites == 1 && monitor.writes() == 0);
	published.clear();
	InverterControl_AnnounceAgain();
	run(40);
	CHECK(count("homeassistant/") == 32 && count("logger1/inverter/rules") == 1 && subscriptions == 1);
}

static void commandsOverMqtt()
{
	published.clear();
	CHECK(receive("logger1/inverter/set/battery_mode", "standby") == 1);
	run(5);
	CHECK(simulated.writes.size() == 1 && simulated.writes[0].is(0, 0) && count("inverter/control") >= 1);
	CHECK(stateHas("\"mode\":\"standby\"") && stateHas("\"condition\":\"active\""));
	CHECK(receive("logger1/inverter/set/charge_power", "250") == 1 && stateHas("\"charge_power\":250,"));	// and not 2500
	for(const std::string& payload : { std::string(), std::string(33, '1'), std::string("25001") })
		CHECK(receive("logger1/inverter/set/charge_power", payload) == 1 && stateHas("\"charge_power\":250,"));
	CHECK(receive("logger1/1/set", "1") == 0 && receive("other/inverter/set/charge_power", "9") == 0);
	CHECK(!locked);
	CHECK(receive("logger1/inverter/set/reading_interval", "2") == 1 && monitor.readingPace().seconds == 2 && stateHas("\"reading_interval\":2,"));
	CHECK(receive("logger1/inverter/set/reading_interval", "3") == 1 && monitor.readingPace().seconds == 2 && command("reading_interval 5"));
	// In the middle of the driver's own work a command is refused, and nothing hangs
	CHECK(DRV_Mutex_Take(0));
	CHECK(!command("charge_power 300") && locked);
	DRV_Mutex_Free();
	CHECK(stateHas("\"charge_power\":250,"));
	// The MQTT settings changed: OpenBeken forgets all subscriptions
	clientId = "logger2";
	run(2);
	CHECK(subscriptions == 2 && subscribed == "logger2/inverter/set/+");
	subscribed.clear();
	mqttConnected = false;
	run(2);
	mqttConnected = true;
	run(2);
	CHECK(subscriptions == 3);
	clientId = "logger1";
	run(2);
}

static void savingIsSlow()
{
	run(30);
	const int before = fileWrites;
	for(int i = 0; i < 60; i++)
	{
		CHECK(command(i % 2 ? "auto_limit 5000" : "auto_limit 6000"));
		run(1);
	}
	CHECK(fileWrites - before >= 4 && fileWrites - before <= 7);
	run(20);
	CHECK(files["/battery.cfg"].find(" 5000 ") != std::string::npos);
	const int settled = fileWrites;
	run(600);
	CHECK(fileWrites == settled);
	otaProgress = 50;	// never during an update
	CHECK(command("auto_limit 7000"));
	run(60);
	CHECK(fileWrites == settled);
	otaProgress = -1;
	run(2);
	CHECK(fileWrites == settled + 1);
	fileSystemFails = true;
	CHECK(command("auto_limit 7100"));
	run(600);
	CHECK(fileWrites == settled + 4);	// gives up after three tries
	fileSystemFails = false;
	CHECK(command("auto_limit 7200"));
	run(20);
	CHECK(fileWrites == settled + 5 && files["/battery.cfg"].find(" 7200 ") != std::string::npos);
}

static void onlyOurPageMayPost()
{
	const std::string ours = "X-Requested-With: solar", host = "Host: 192.168.1.2";
	CHECK(post("solar/control?key=charge_power&value=400", { host, ours, "Origin: http://192.168.1.2" }) == 200 && stateHas("\"charge_power\":400,"));
	CHECK(post("solar/control?key=charge_power&value=500", { "host: 192.168.1.2", "x-requested-with: solar" }) == 200 && stateHas("\"charge_power\":500,"));
	const char* url = "solar/control?key=charge_power&value=600";
	CHECK(post(url, { host, ours, "Origin: http://evil.example" }) == 400 && post(url, { host, ours, "Origin: null" }) == 400);
	CHECK(post(url, { host, "Origin: http://192.168.1.2" }) == 400 && post(url, { host }) == 400 && post(url, {}) == 400);
	CHECK(post(url, { host, ours }, false) == 400);		// the rest of the headers is missing
	std::vector<std::string> many(14, "Accept: x");
	many.push_back(host);
	many.push_back(ours);
	CHECK(post(url, many) == 400);			// there may have been an Origin after these
	many[0] = "Origin: http://192.168.1.2";
	CHECK(stateHas("\"charge_power\":500,") && post(url, many) == 200 && stateHas("\"charge_power\":600,"));
	CHECK(post("solar/control?key=charge_power&value=20001", { host, ours }) == 400 && post("solar/control?key=charge_power", { host, ours }) == 400);
	CHECK(post("solar/control", { host, ours }) == 400 && stateHas("\"charge_power\":600,"));
}

static void storageModeByCommand()
{
	modeWritesAllowed = true;
	const size_t before = simulated.writes.size();
	CHECK(!command("storage_mode off_grid") && command("storage_mode passive") && command("storage_mode self_use"));
	run(60);
	CHECK(simulated.writes.size() == before + 1 && simulated.registers[0x1110] == 0 && stateHas("\"storage_mode\":\"self_use\""));
	CHECK(command("storage_mode passive"));
	run(60);
	CHECK(simulated.writes.size() == before + 2 && stateHas("\"storage_mode\":\"passive\"") && stateHas("\"condition\":\"active\""));
	modeWritesAllowed = false;
}

static void exportLimitByCommand()
{
	exportWritesAllowed = true;
	const size_t before = simulated.writes.size();
	CHECK(stateHas("\"export_limit_on\":false,\"export_limit\":0"));
	CHECK(!command("export_limit 150") && !command("export_limit_on on") && command("export_limit 5000"));
	run(60);
	CHECK(simulated.writes.size() == before + 1 && simulated.registers[0x1023] == 1 && simulated.registers[0x1024] == 50);
	CHECK(stateHas("\"export_limit_on\":true,\"export_limit\":5000,\"export_request\":\"done\""));
	CHECK(command("export_limit_on off"));
	run(60);
	CHECK(simulated.writes.size() == before + 2 && simulated.registers[0x1023] == 0 && simulated.registers[0x1024] == 50);
	exportWritesAllowed = false;
}

static void schedulesByCommand()
{
	scheduleWritesAllowed = true;
	const size_t before = simulated.writes.size();
	CHECK(!command("peak_shaving 0 0") && command("peak_shaving 5000 3000"));
	run(60);
	CHECK(simulated.writes.size() == before + 1 && stateHas("\"peak_shaving\":\"5000 3000\""));
	const std::string rule = "0 on 22:30-05:15 80 3500 11-01 03-31 1234567";
	std::string address = "solar/control?key=time_of_use&value=";	// as the page sends it
	for(const char c : rule)
		address += c == ' ' ? "%20" : c == ':' ? "%3A" : std::string(1, c);
	CHECK(post(address.c_str(), { "Host: 192.168.1.2", "X-Requested-With: solar" }) == 200);
	run(120);
	CHECK(simulated.writes.size() == before + 2 && stateHas(("\"time_of_use\":\"" + rule + "\"").c_str()) && stateHas("\"schedule_request\":\"done\""));
	CHECK(receive("logger1/inverter/set/timing_slot", "1") == 1);
	run(60);
	CHECK(simulated.writes.size() == before + 3 && stateHas("\"timing\":\"1 "));
	ask(HTTP_GET, "/solar/sections.json", "solar/sections.json", {});	// all rules seen so far, for the page
	CHECK(answer.find("\"rules\":{\"timing\":[\"0 ") != std::string::npos && answer.find("\",\"1 ") != std::string::npos && answer.find("\"time_of_use\":[\"" + rule + "\",null,") != std::string::npos);
	scheduleWritesAllowed = false;
}

static void turnedOff()
{
	published.clear();
	run(20);
	CHECK(command("auto_limit 7300"));
	run(2);
	const int saves = fileWrites;
	const size_t writes = simulated.writes.size();
	published.clear();
	publishFails = true;
	CHECK(command("control off") && !InverterControl_IsOn());
	run(2);
	CHECK(fileWrites == saves + 1 && files["/battery.cfg"].find("1 0 ") == 0);	// at once
	publishFails = false;
	run(60);
	CHECK(count("homeassistant/", true) == 32 && count("homeassistant/") == 32 && count("inverter/control") == 1);
	CHECK(published[0].text.find("\"enabled\":false") != std::string::npos);
	for(const Message& message : published)
		CHECK(message.retained == message.text.empty());
	published.clear();
	run(3600);
	CHECK(published.empty() && simulated.writes.size() == writes);
	CHECK(receive("logger1/inverter/set/control", "on") == 1 && !InverterControl_IsOn());	// not by a left over subscription
	CHECK(command("control on"));
	run(5);
	CHECK(command("control off") && command("control on"));
	run(30);
	CHECK(count("homeassistant/", true) == 0);
	link = INVERTER_LINK_OFF;	// the driver was stopped
	CHECK(!command("control off"));
	link = INVERTER_LINK_ONLINE;
}

static std::string sections()
{
	ask(HTTP_GET, "/solar/sections.json", "solar/sections.json", {});
	return answer;
}

// Another inverter on the same logger: its own settings, and no battery control
static void settingsOfADeye()
{
	const std::vector<std::string> ours = { "Host: 192.168.1.2", "X-Requested-With: solar" };
	CHECK(command("control off"));
	run(60);
	CHECK(sections().find("\"settings\":[],\"saver\":[],\"rules\":{\"timing\":[") != std::string::npos && sections().find("\"state\":\"Passive\"") != std::string::npos);
	simulated.registers.clear();
	simulated.rules.clear();
	simulated.isDeye = true;
	simulated.set(0, { 0x0500, 1, 0x0104 });
	putText(simulated, 3, "2301234567");
	simulated.set(500, { 2 });
	simulated.set(142, { 1, 9000, 0, 1, 0xFF });
	simulated.on = false;
	run(120);
	simulated.on = true;
	run(180);
	CHECK(sections().find("[\"Mode\",[\"Zero export to load, time of use\",\"inverter_mode\"]]") != std::string::npos && sections().find("\"settings\":[],\"saver\":[],\"rules\":{\"timing\":[") != std::string::npos);
	CHECK(post("solar/control?key=slots&value=Off", ours) == 400);
	published.clear();
	CHECK(command("control on"));
	run(60);
	CHECK(count("homeassistant/", true) == 5);	// those of the experiment, which may be left from before a restart
	for(const char* topic : { "number/Logger_1_control_sell_power", "switch/Logger_1_control_slots", "select/Logger_1_control_inverter_mode" })
		CHECK(count(std::string("homeassistant/") + topic + "/config") == 1);
	CHECK(count("_control_battery_mode") == count("_control_battery_mode", true) && count("inverter/control") && count("logger1/inverter/settings"));
	CHECK(sections().find("\"settings\":[{\"key\":\"inverter_mode\",\"name\":\"Work mode\",\"kind\":\"choice\",\"value\":\"Zero export to load\",\"options\":[\"Export first\",") != std::string::npos);
	CHECK(answer.find("\"key\":\"gen_shaving_power\"") != std::string::npos && answer.find("}],\"saver\":[],\"rules\":{\"timing\":[null,null,null,null],") != std::string::npos && answer.substr(answer.size() - 3) == "]}}");
	if(getenv("SHOW_JSON"))
		printf("JSON %s\n", answer.c_str());
	settingWritesAllowed = true;
	const size_t before = simulated.writes.size();
	CHECK(post("solar/control?key=inverter_mode&value=Export first", {}) == 400);
	CHECK(post("solar/control?key=inverter_mode&value=Export first", ours) == 200 && stateHas("\"setting\":\"inverter_mode\",\"setting_request\":\"waiting\""));
	run(5);
	CHECK(simulated.writes.size() == before + 1 && simulated.registers[142] == 0 && stateHas("\"setting_request\":\"done\""));
	CHECK(receive("logger1/inverter/set/slot2_time", "05:30") == 1);
	run(5);
	CHECK(simulated.registers[149] == 530 && !command("storage_mode self_use") && !command("sell_power 99999"));
	// An automation sets a whole slot at once, and each gets its turn
	for(const auto& item : std::vector<std::pair<std::string, std::string>>{ { "slot1_power", "1000" }, { "slot1_charge", "70" }, { "sell_power", "1" }, { "sell_power", "7000" } })
		CHECK(receive("logger1/inverter/set/" + item.first, item.second) == 1);
	published.clear();
	run(60);
	CHECK(simulated.registers[154] == 1000 && simulated.registers[166] == 70 && simulated.registers[143] == 7000);
	bool isTold = false;
	for(const Message& message : published)
		isTold = isTold || (message.topic == "logger1/inverter/settings" && message.text.find("\"sell_power\":7000") != std::string::npos);
	CHECK(isTold);
	// What builds on a change that failed is not sent
	simulated.refuseNext = 1;
	CHECK(receive("logger1/inverter/set/slot3_power", "1300") == 1 && receive("logger1/inverter/set/inverter_mode", "Zero export to CT") == 1);
	run(60);
	CHECK(simulated.registers[156] != 1300 && simulated.registers[142] == 0);
	// Nor when something for the logger itself came in between
	simulated.refuseNext = 1;
	CHECK(receive("logger1/inverter/set/slot3_power", "1300") == 1 && receive("logger1/inverter/set/inverter_mode", "Zero export to CT") == 1);
	CHECK(receive("logger1/inverter/set/reading_interval", "5") == 1);
	run(60);
	CHECK(simulated.registers[156] != 1300 && simulated.registers[142] == 0);
	// The page's order is the latest
	CHECK(receive("logger1/inverter/set/slot3_power", "1400") == 1 && receive("logger1/inverter/set/sell_power", "5000") == 1);
	for(int i = 0; i < 60 && !command("sell_power 0"); i++)
		run(1);
	run(60);
	CHECK(simulated.registers[156] == 1400 && simulated.registers[143] == 0);
	// Nothing comes late when the driver was stopped
	link = INVERTER_LINK_OFF;
	CHECK(receive("logger1/inverter/set/sell_power", "9000") == 1);
	link = INVERTER_LINK_ONLINE;
	run(60);
	CHECK(simulated.registers[143] == 0);
	CHECK(receive("logger1/inverter/set/slot1_power", "1000") == 1 && receive("logger1/inverter/set/slot2_power", "1200") == 1);
	CHECK(command("control off") && command("control on"));	// before the next second
	run(60);
	CHECK(simulated.registers[155] != 1200);
	const size_t done = simulated.writes.size();
	CHECK(receive("logger1/inverter/set/slot1_power", "1100") == 1 && receive("logger1/inverter/set/slot2_power", "1200") == 1);
	published.clear();
	CHECK(command("control off"));	// what waits is forgotten, and Home Assistant loses all of them
	run(90);
	CHECK(simulated.writes.size() <= done + 1 && simulated.registers[155] != 1200 && count("homeassistant/", true) == 40);
	CHECK(command("control on"));
	run(20);
	settingWritesAllowed = false;
}

static std::string loadedLine;
static bool takeGood(const char* line)
{
	loadedLine = line;
	return !line[0] || loadedLine.back() == '\n';
}

// A line, or none, is never lost: whenever the power goes, the next start finds the one before or the new one
static void safeFileSurvives()
{
	const auto restarted = [] { loadedLine = "?"; return SafeFile("/a", "/b"); };
	const std::vector<std::string> lines = { "", "one\n", "two\n" };
	for(const std::string& before : lines)
		for(const std::string& after : lines)
			for(int steps = 0; steps < 8; steps++)
			{
				files.erase("/a");
				files.erase("/b");
				SafeFile file("/a", "/b");
				CHECK(file.load(takeGood) && file.holds("") && !file.holds("one\n"));
				file.everySecond(before.c_str());
				CHECK(file.holds(before.c_str()));
				cutAfter = steps;
				try { file.everySecond(after.c_str()); }
				catch(const PowerCut&) {}
				cutAfter = -1;
				SafeFile next = restarted();
				CHECK(next.load(takeGood));
				const std::string found = loadedLine == "?" ? "" : loadedLine;
				CHECK(found == before || found == after);
				next.everySecond(found.c_str());	// both copies again
				CHECK(next.holds(found.c_str()));
				files.erase("/a");
				SafeFile last = restarted();
				CHECK(last.load(takeGood) && (loadedLine == "?" ? "" : loadedLine) == found);
			}
	SafeFile file("/a", "/b");
	closingFails = true;
	CHECK(file.load(takeGood));
	file.everySecond("three\n");
	CHECK(!file.holds("three\n"));
	closingFails = false;
	g_timeMs += 10000;
	file.everySecond("three\n");
	CHECK(file.holds("three\n") && files["/a"] == "three\n" && files["/b"] == "three\n");
	files["/a"] = files["/b"] = "damaged";
	SafeFile damaged = restarted();
	CHECK(!damaged.load(takeGood) && !damaged.holds(""));
	files["/a"] = files["/b"] = std::string(1000, 'x') + "\n";
	CHECK(!restarted().load(takeGood));
}

// The controls of an experiment are in Home Assistant only while it is on, and the page tells what it would change
static void experimentComesAndGoes()
{
	simulated.set(111, { 1 });
	simulated.set(148, { 0, 500, 900, 1300, 1730, 2200, 5000, 5000, 5000, 5000, 5000, 5000 });
	simulated.set(166, { 20, 20, 20, 20, 20, 20 });
	simulated.set(172, { 1, 1, 1, 1, 1, 1 });
	simulated.set(588, { 80 });
	CHECK(command("control off"));
	run(240);
	const std::string shown = sections();
	CHECK(shown.find("\"saver\":[{\"name\":\"Slot 1 charges from\",\"now\":\"Grid\",\"hold\":\"Solar\",\"topup\":\"Grid\"},{") != std::string::npos);
	CHECK(shown.find("}],\"advice\":\"Grid charging must") != std::string::npos && shown.find("\",\"rules\":{") != std::string::npos);
	CHECK(!command("experimental on") && command("control on"));
	published.clear();
	InverterControl_AnnounceAgain();
	run(120);
	CHECK(count("battery_mode/config") == count("battery_mode/config", true) && count("charge_floor/config") == count("charge_floor/config", true) && count("slot1_source/config") == 1);
	published.clear();
	CHECK(command("experimental on"));
	run(60);
	CHECK(count("homeassistant/") == 5 && count("homeassistant/", true) == 0 && count("battery_mode/config") == 1 && count("charge_floor/config") == 1);
	CHECK(files["/battery.cfg"].find("1 1 ") == std::string::npos && files["/battery.cfg"].find(" monitor ") != std::string::npos);
	published.clear();
	CHECK(receive("logger1/inverter/set/experimental", "off") == 1);
	run(60);
	CHECK(count("homeassistant/", true) == 5 && count("homeassistant/") == 5 && files["/battery.cfg"].find("1 1 monitor ") == 0);
}

// What the owner had is in the file before the first change, and the file is empty once it is back
static void savedBeforeChanged()
{
	using Brand = ReserveBrand;
	inventedWrites = { { Brand::Flags, 1 }, { Brand::Reserve, 1 }, { Brand::Power, 1 } };
	simulated = SimulatedInverter();
	simulated.set(Brand::Mark, { 0xACE1, 80 });
	simulated.set(Brand::Flags, { 0 });
	simulated.set(Brand::Reserve, { 20 });
	simulated.set(Brand::Power, { 1500 });
	run(300);
	CHECK(monitor.isRecognised() && !strcmp(monitor.profile()->id(), "reserve"));
	fileSystemFails = true;
	CHECK(command("battery_mode battery_saver") && command("control on"));
	run(120);
	CHECK(simulated.writes.empty() && stateHas("\"reason\":\"not_stored\""));
	CHECK(command("battery_mode monitor"));
	run(60);
	fileSystemFails = false;
	CHECK(command("battery_mode battery_saver"));
	for(int second = 0; second < 180; second++)
	{
		run(1);
		CHECK(simulated.writes.empty() || files["/before.cfg"].find(" 3 0 20 1500 ") != std::string::npos);
	}
	CHECK(simulated.registers[Brand::Reserve] == 100 && stateHas("\"strategy\":\"hold\"") && stateHas("\"condition\":\"active\""));
	CHECK(command("battery_mode monitor"));
	run(120);
	CHECK(simulated.registers[Brand::Reserve] == 20 && simulated.registers[Brand::Power] == 1500 && files["/before.cfg"] == "0\n" && files["/before2.cfg"] == "0\n");
	inventedWrites.clear();
}

int main(int count, char** arguments)
{
	monitor.start(0);
	const std::string saved = count > 1 ? arguments[1] : "";
	if(!saved.empty())
	{
		fileSystem = true;
		files["/battery.cfg"] = saved == "none" ? "" : saved + "\n";
		if(saved == "none")
			files.clear();
	}
	CHECK(DRV_Mutex_Take(0));
	InverterControl_Init();
	InverterWeb_Init();
	DRV_Mutex_Free();
	if(!saved.empty())	// only tell what the start made of the file
	{
		run(120);
		printf("on=%d writes=%zu saves=%d subscriptions=%d\n", InverterControl_IsOn(), simulated.writes.size(), fileWrites, subscriptions);
		return failures != 0;
	}
	nothingWhileOff();
	turnedOn();
	commandsOverMqtt();
	savingIsSlow();
	onlyOurPageMayPost();
	storageModeByCommand();
	exportLimitByCommand();
	schedulesByCommand();
	turnedOff();
	settingsOfADeye();
	printf("FILE %s", files["/battery.cfg"].c_str());
	experimentComesAndGoes();
	savedBeforeChanged();
	safeFileSurvives();
	CHECK(forbiddenRequests == 0);
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
