// Runs the whole driver with a pretended OpenBeken and a simulated inverter: how the choice of the model is made, stored and
// found again. Every start of the program is a restart of the logger. Prints the file at the end.
#include "pretended_openbeken.h"
#include "simulated_sofar.h"
#include "src/driver/drv_inverter.h"
#include "src/driver/drv_inverter_net.h"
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

}

void InverterNetwork_Init(void) {}
void InverterNetwork_Stop(void) {}
unsigned InverterNetwork_ClientCount(void) { return 0; }
unsigned InverterNetwork_ReadCount(void) { return 0; }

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

static bool form(const char* id, std::vector<std::string> headers, bool complete = true)
{
	return ask(HTTP_POST, "/inverter_all", (std::string("inverter_all?use=") + id).c_str(), headers, complete) == 200;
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
	CHECK(!form("sofar-g3", { Host, Foreign }) && !form("sofar-g3", { Host, "Origin: null" }) && !form("sofar-g3", { Host }));
	CHECK(answer.find("Refused") != std::string::npos && !form("sofar-g3", { Host, Header, Foreign }) && !form("sofar-g3", { Host, Header }, false));
	CHECK(!script("sofar-g3", { Host, Ours }) && !script("sofar-g3", { Host }) && !script("sofar-g3", { Host, Header, Foreign }));
	CHECK(!form("nonsense", { Host, Ours }) && answer.find("Unknown inverter") != std::string::npos && !script("nonsense", { Host, Header, Ours }));
	CHECK(!command("inverterProfile", "nonsense") && !command("inverterProfile", ""));
	CHECK(!strcmp(choice(), "auto"));
	CHECK(form("deye-hybrid", { Host, Ours }) && !strcmp(choice(), "deye-hybrid"));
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

// The model, whether it answers, and what the start wrote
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
	}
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
