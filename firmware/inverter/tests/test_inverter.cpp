// Runs the real library against simulated inverters. Exit code 0 means every check passed.
#include "../line_test.h"
#include "../publish.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

using namespace inverter;

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

using Key = std::pair<int, int>;
using Bytes = std::vector<uint8_t>;

static Bytes withCrc(Bytes frame)
{
	const uint16_t crc = modbusCrc(frame.data(), frame.size());
	frame.push_back(static_cast<uint8_t>(crc & 0xFF));
	frame.push_back(static_cast<uint8_t>(crc >> 8));
	return frame;
}

class SimulatedInverter : public SerialPort
{
public:
	std::map<Key, uint16_t> registers;
	bool on = true;
	bool refuseUnknown = true;
	bool noisyAtWrongSpeed = false;
	uint32_t baud = 115200;
	int garbleNext = 0, dropNext = 0, strayBytes = 0;
	size_t longest = 60;
	std::vector<Bytes> requests;
	Bytes nextAnswerInstead;

	void set(uint16_t address, std::vector<uint16_t> values, int function = 3)
	{
		for(size_t i = 0; i < values.size(); i++)
			registers[{ function, address + static_cast<int>(i) }] = values[i];
	}
	void zeros(uint16_t address, int count) { set(address, std::vector<uint16_t>(static_cast<size_t>(count), 0)); }
	void text(uint16_t address, const std::string& value)
	{
		for(size_t i = 0; i < value.size(); i += 2)
			set(static_cast<uint16_t>(address + i / 2),
				{ static_cast<uint16_t>(value[i] << 8 | (i + 1 < value.size() ? value[i + 1] : 0)) });
	}

	void open(BaudRate rate) override { openBaud = rate.value; }
	void discardInput() override { line.clear(); }
	size_t received(uint8_t* data, size_t capacity) override
	{
		const size_t length = line.size() < capacity ? line.size() : capacity;
		if(length)
			memcpy(data, line.data(), length);
		return length;
	}
	void transmit(const uint8_t* data, size_t length) override
	{
		const Bytes request(data, data + length);
		requests.push_back(request);
		if(!on)
			return;
		if(openBaud != baud)
		{
			if(noisyAtWrongSpeed)
				line = { 0xF8, 0x00, 0xE6 };
			return;
		}
		if(dropNext && dropNext--)
			return;
		Bytes reply = nextAnswerInstead.empty() ? answer(request) : nextAnswerInstead;
		nextAnswerInstead.clear();
		if(garbleNext && garbleNext--)
			reply[reply.size() / 2] ^= 0x10;
		line.assign(static_cast<size_t>(strayBytes), 0x01);
		line.insert(line.end(), reply.begin(), reply.end());
	}

	Bytes answer(const Bytes& request) const
	{
		const int start = request[2] << 8 | request[3];
		const uint8_t count = request[5];
		Bytes reply = { 1, request[1], static_cast<uint8_t>(2 * count) };
		for(int i = 0; i < count; i++)
		{
			const auto found = registers.find({ request[1], start + i });
			if((found == registers.end() && refuseUnknown) || count > longest)
				return withCrc({ 1, static_cast<uint8_t>(request[1] | 0x80), 2 });
			const uint16_t value = found == registers.end() ? 0 : found->second;
			reply.push_back(static_cast<uint8_t>(value >> 8));
			reply.push_back(static_cast<uint8_t>(value & 0xFF));
		}
		return withCrc(reply);
	}

private:
	uint32_t openBaud = 0;
	Bytes line;
};

static SimulatedInverter sofar()
{
	SimulatedInverter i;
	i.zeros(0x0404, 40);
	i.set(0x0404, { 2 });
	i.set(0x0418, { 25 });
	i.set(0x042B, { 5000 });
	i.zeros(0x0445, 8);
	i.text(0x0445, "SP1TESTFAKE001");
	i.zeros(0x0484, 44);
	i.set(0x0484, { 5001, 0xFF9C });
	i.set(0x0488, { 0xFFF6 });
	i.set(0x04AF, { 42 });
	i.set(0x0584, { 4000, 250, 100, 3000, 100, 30 });
	i.zeros(0x0604, 14);
	i.set(0x0604, { 5120, 0xFF38, 0xFF9C, 0xFFFB, 55, 99, 12 });
	i.zeros(0x0684, 24);
	i.set(0x0684, { 0, 1234, 1, 0 });
	i.set(0x1110, { 3 });
	return i;
}

static SimulatedInverter deye()
{
	SimulatedInverter i;
	i.refuseUnknown = false;
	i.set(0, { 0x0500, 1, 0x0104 });
	i.text(3, "2301234567");
	i.set(500, { 2 });
	i.set(516, { 5, 1 });
	i.set(586, { 1235, 5210, 80, 0, 0xFE0C });
	i.set(625, { 700 });
	i.set(672, { 1500, 250 });
	return i;
}

struct Bench
{
	explicit Bench(SimulatedInverter& inverter, Millis start = 0) : now(start), monitor(inverter, detectableProfiles())
	{
		monitor.start(now);
	}
	void run(Millis time)
	{
		for(const Millis from = now; now - from < time; now += 25)
			monitor.tick(now);
	}
	std::string state() const
	{
		char buffer[1792];
		Text text(buffer, sizeof(buffer));
		writeState(monitor, text);
		CHECK(text.fits());
		return buffer;
	}
	bool has(const std::string& part) const { return state().find(part) != std::string::npos; }

	Millis now;
	Monitor monitor;
};

static void detectsSofarAndReadsIt()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(8000);
	CHECK(bench.monitor.link() == Link::Online);
	CHECK(!strcmp(bench.monitor.identity().serial, "SP1TESTFAKE001"));
	for(const char* part : { "\"online\":true", "\"profile\":\"sofar-g3\"", "\"state\":\"On grid\"", "\"mode\":\"Passive\"",
		"\"faults\":\"none\"", "\"pv_power\":1300,", "\"load_power\":420,", "\"grid_power\":-100,", "\"battery_power\":-1000,",
		"\"battery_soc\":55,", "\"battery_current\":-2.00,", "\"battery_temperature\":-5,", "\"battery_voltage\":512.0,",
		"\"grid_frequency\":50.01,", "\"solar_today\":12.34,", "\"solar_total\":6553.6,", "\"pv_insulation\":5000" })
	{
		if(!bench.has(part))
			printf("missing %s in %s\n", part, bench.state().c_str());
		CHECK(bench.has(part));
	}
	CHECK(!bench.has("battery2"));
}

static void onlyEverReads()
{
	SimulatedInverter first = sofar(), second = deye();
	for(SimulatedInverter* inverter : { &first, &second })
	{
		Bench bench(*inverter);
		bench.run(120000);
		CHECK(inverter->requests.size() > 60);
		for(const Bytes& request : inverter->requests)
			CHECK(request.size() == 8 && (request[1] == 3 || request[1] == 4) && request[5] <= 60);
	}
}

static void detectsDeye()
{
	SimulatedInverter inverter = deye();
	Bench bench(inverter);
	bench.run(8000);
	CHECK(bench.has("\"profile\":\"deye-3p-lv\""));
	CHECK(bench.has("\"battery_power\":500,") && bench.has("\"grid_power\":-700,") && bench.has("\"pv_power\":1750,"));
	CHECK(bench.has("\"battery_temperature\":23.5") && bench.has("\"charge_total\":6554.1"));
}

static void unknownInverterIsNotGuessed()
{
	SimulatedInverter otherDeye = deye();
	otherDeye.set(0, { 0x0900 });
	SimulatedInverter noSerial = sofar();
	noSerial.zeros(0x0445, 8);
	SimulatedInverter strangeState = sofar();
	strangeState.set(0x0404, { 77 });
	SimulatedInverter refusesAll;
	SimulatedInverter otherSpeed = sofar();
	otherSpeed.baud = 19200;
	otherSpeed.noisyAtWrongSpeed = true;
	for(SimulatedInverter* inverter : { &otherDeye, &noSerial, &strangeState, &refusesAll, &otherSpeed })
	{
		Bench bench(*inverter);
		bench.run(60000);
		CHECK(bench.monitor.link() == Link::Unknown);
		CHECK(bench.state() == "{\"online\":false}");
	}
}

static void ambiguousInverterIsNotGuessed()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0, { 0x0500, 1, 0x0104 });
	inverter.text(3, "2301234567");
	Bench bench(inverter);
	bench.run(5000);
	CHECK(bench.monitor.link() == Link::Unknown);
	CHECK(bench.monitor.verdict(0) == Verdict::Match && bench.monitor.verdict(5) == Verdict::Match);
}

static void ownerCanChoose()
{
	SimulatedInverter inverter = sofar();
	inverter.zeros(0x0445, 8);
	Bench bench(inverter);
	bench.run(5000);
	CHECK(bench.monitor.link() == Link::Unknown);
	bench.monitor.choose(findProfile(allProfiles(), "sofar-g3"), bench.now);
	bench.run(5000);
	CHECK(bench.monitor.link() == Link::Online && bench.has("\"pv_power\":1300"));
	bench.monitor.choose(nullptr, bench.now);
	bench.run(5000);
	CHECK(bench.monitor.link() == Link::Unknown);
	CHECK(!findProfile(allProfiles(), "nonsense"));
}

static void olderFirmwareWithFewerRegisters()
{
	SimulatedInverter inverter = sofar();
	for(int address = 0x0404 + 23; address < 0x0404 + 40; address++)
		inverter.registers.erase({ 3, address });
	inverter.registers.erase({ 3, 0x1110 });
	for(int address = 0x0604; address < 0x0612; address++)
		inverter.registers.erase({ 3, address });
	Bench bench(inverter);
	bench.run(150000);
	CHECK(bench.monitor.link() == Link::Online);
	CHECK(bench.has("\"inverter_temperature\":25") && bench.has("\"pv_power\":1300"));
	CHECK(!bench.has("pv_insulation") && !bench.has("\"mode\"") && !bench.has("battery_soc"));
	const size_t before = inverter.requests.size();
	bench.run(60000);
	for(size_t i = before; i < inverter.requests.size(); i++)
		CHECK(inverter.requests[i][2] != 0x06 || inverter.requests[i][3] == 0x84);
}

static void modelWithoutBattery()
{
	SimulatedInverter inverter = sofar();
	inverter.zeros(0x0604, 14);
	Bench bench(inverter);
	bench.run(8000);
	CHECK(bench.has("\"pv_power\":1300") && !bench.has("battery") && !bench.has("charge_"));
}

static void nightAndMorning()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(8000);
	inverter.on = false;
	bench.run(30000);
	CHECK(bench.monitor.link() == Link::Silent);
	CHECK(bench.state() == "{\"online\":false}");
	const size_t before = inverter.requests.size();
	bench.run(600000);
	CHECK(inverter.requests.size() - before < 450);
	inverter.on = true;
	bench.run(50000);
	CHECK(bench.monitor.link() == Link::Online && bench.has("\"pv_power\":1300"));
}

static void anotherInverterIsNoticed()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(8000);
	inverter.on = false;
	bench.run(15000);
	const SimulatedInverter other = deye();
	inverter.registers = other.registers;
	inverter.refuseUnknown = false;
	inverter.on = true;
	bench.run(50000);
	CHECK(bench.has("\"profile\":\"deye-3p-lv\""));
}

static void badLine()
{
	SimulatedInverter inverter = sofar();
	inverter.strayBytes = 1;
	Bench bench(inverter);
	bench.run(8000);
	CHECK(bench.monitor.link() == Link::Online);
	inverter.garbleNext = 2;
	bench.run(6000);
	CHECK(bench.monitor.link() == Link::Online && bench.has("\"pv_power\":1300"));
	inverter.dropNext = 2;
	bench.run(6000);
	CHECK(bench.monitor.link() == Link::Online && bench.has("\"pv_power\":1300"));
	CHECK(bench.monitor.failures() >= 4);
}

static void lateAnswerIsNotMixedUp()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(8000);
	inverter.nextAnswerInstead = inverter.answer({ 1, 3, 0x05, 0x84, 0, 6 });
	bench.run(8000);
	CHECK(bench.monitor.link() == Link::Online && bench.has("\"load_power\":420,") && bench.has("\"grid_power\":-100,"));
}

static void faults()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0x0405, { 0x0001, 0x8000 });
	Bench bench(inverter);
	bench.run(8000);
	CHECK(bench.monitor.status().fault && bench.has("\"faults\":\"ID001 ID032\""));
	inverter.set(0x0405, std::vector<uint16_t>(12, 0xFFFF));
	bench.run(31000);
	CHECK(bench.monitor.status().fault && bench.has("\"faults\":\"ID001 ID002"));
}

static void clockWraps()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter, 0xFFFFFFFF - 20000);
	bench.run(60000);
	CHECK(bench.monitor.link() == Link::Online);
	const size_t before = inverter.requests.size();
	bench.run(10000);
	CHECK(inverter.requests.size() - before >= 6 && inverter.requests.size() - before <= 40);
}

static void discovery()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	CHECK(entityCount(bench.monitor) == 0);
	bench.run(8000);
	CHECK(entityCount(bench.monitor) > 40);
	size_t known = 0;
	for(size_t i = 0; i < entityCount(bench.monitor); i++)
	{
		char buffer[1024];
		Text text(buffer, sizeof(buffer));
		writeDiscovery(bench.monitor, i, { "dev1", "My \"solar\"", "base/topic" }, text);
		CHECK(text.fits() && text.length() < 800);
		char keyBuffer[96];
		Text keyText(keyBuffer, sizeof(keyBuffer));
		writeEntityKey(bench.monitor, i, keyText);
		CHECK(keyText.fits());
		const std::string key = keyBuffer, json = buffer;
		CHECK(json.find("\"uniq_id\":\"dev1_" + key + "\"") != std::string::npos);
		CHECK(json.find("My _solar_") != std::string::npos && json.find("base/topic") != std::string::npos);
		known += entityHasValue(bench.monitor, i);
		if(getenv("SHOW_JSON"))
			printf("JSON %s\n", buffer);
	}
	CHECK(known > 40 && known < entityCount(bench.monitor));
	if(getenv("SHOW_JSON"))
		printf("JSON %s\n", bench.state().c_str());
}

static void profilesAreConsistent()
{
	CHECK(detectableProfiles().size() == 7 && allProfiles().size() > 35);
	for(const Profile* profile : allProfiles())
	{
		CHECK(findProfile(allProfiles(), profile->id()) == profile);
		CHECK(profile->definition() != nullptr);
		for(const Field& field : profile->definition()->fields)
		{
			char key[96];
			Text text(key, sizeof(key));
			writeKey(field.name, text);
			CHECK(text.fits() && key[0] >= '0' && key[0] != '_');
		}
		SizedRegisterStore<PollPlan::MaxReads, 1536> store;
		const uint16_t values[RegisterRange::MaxCount] = {};
		for(const RegisterRange& range : profile->fingerprint())
			CHECK(range.count > 0 && range.count <= RegisterRange::MaxCount);
		PollPlan plan;
		plan.build(*profile);
		CHECK(plan.size() > 0 && plan.size() < PollPlan::MaxReads);
		size_t total = 0;
		for(size_t i = 0; i < plan.size(); i++)
			total += plan[i].range.count;
		if(getenv("SHOW_PLAN"))
			printf("%-28s %3zu reads %4zu registers\n", profile->id(), plan.size(), total);
		for(size_t i = 0; i < plan.size(); i++)
		{
			CHECK(plan[i].range.count > 0 && plan[i].range.count <= RegisterRange::MaxCount);
			CHECK(plan[i].shorterCount < plan[i].range.count);
			CHECK(store.save(plan[i].range, values));
		}
		for(const RegisterRange& run : profile->definition()->runs)
			for(unsigned r = run.start; r < run.start + run.count; r++)
			{
				uint16_t value;
				CHECK(store.get({ run.function, static_cast<uint16_t>(r) }, value));
			}
		bool seen[static_cast<size_t>(Metric::Count)] = {};
		for(const Sensor& sensor : profile->sensors())
		{
			uint16_t value;
			CHECK(store.get(sensor.source, value));
			CHECK(!seen[static_cast<size_t>(sensor.metric)]);
			seen[static_cast<size_t>(sensor.metric)] = true;
			CHECK(sensor.factor != 0 && sensor.decimals <= 3);
		}
	}
}

// Every family, with an inverter that has every register set to the same number
static void everyFamilyCanBeRead()
{
	for(const Profile* profile : allProfiles())
		for(const uint16_t fill : std::vector<uint16_t>{ 1, 0x1234, 0xFFFF })
		{
			SimulatedInverter inverter;
			for(const RegisterRange& run : profile->definition()->runs)
				inverter.set(run.start, std::vector<uint16_t>(run.count, fill), static_cast<int>(run.function));
			for(const Block& block : profile->blocks())
				inverter.set(block.range.start, std::vector<uint16_t>(block.range.count, fill));
			Bench bench(inverter);
			bench.monitor.choose(profile, bench.now);
			bench.run(150000);
			CHECK(bench.monitor.link() == Link::Online);
			size_t values = 0;
			for(size_t m = 0; m < detailMessages(bench.monitor); m++)
			{
				char buffer[1792];
				Text text(buffer, sizeof(buffer));
				values += writeDetails(bench.monitor, m, text);
				CHECK(text.fits());
				if(getenv("SHOW_JSON"))
					printf("JSON %s\n", buffer);
			}
			if(fill == 1 && values * 10 < bench.monitor.details().count() * 6)
				printf("only %zu of %zu values for %s\n", values, bench.monitor.details().count(), profile->id());
			CHECK(values > 0);
			for(const Bytes& request : inverter.requests)
				CHECK(request.size() == 8 && (request[1] == 3 || request[1] == 4) && request[5] <= 60);
		}
}

static void sofarDetails()
{
	SimulatedInverter inverter = sofar();
	inverter.refuseUnknown = false;
	inverter.set(0x0504, { 12, 0, 13, 5000 });
	inverter.text(0x044D, "V001");
	inverter.set(0x0426, { 321 });
	inverter.set(0x1113, { 0x0A1E });
	Bench bench(inverter);
	bench.run(40000);
	std::string all;
	for(size_t m = 0; m < detailMessages(bench.monitor); m++)
	{
		char buffer[1792];
		Text text(buffer, sizeof(buffer));
		writeDetails(bench.monitor, m, text);
		all += buffer;
	}
	for(const char* part : { "\"activepower_load_total_eps\":120", "\"production_time_today\":", "\"device_hardware_version\":\"V001\"" })
	{
		if(all.find(part) == std::string::npos)
			printf("missing %s in %s\n", part, all.c_str());
		CHECK(all.find(part) != std::string::npos);
	}
	CHECK(all.find("\"pv3_") == std::string::npos);
	for(const char* common : { "\"grid_frequency\"", "\"today_production\"", "\"total_energy_import\"" })
		CHECK(all.find(common) == std::string::npos);
}

static void lineTestKeepsEveryByte()
{
	SimulatedInverter inverter = sofar();
	inverter.strayBytes = 2;
	LineTest test(inverter);
	const Request request = { { 115200 }, { 1 }, { FunctionCode::ReadHolding, 0x0584, 6 } };
	test.begin(request.baud, &request, 1000, 500);
	for(Millis now = 525; test.running(); now += 25)
		test.tick(now);
	CHECK(test.length() == 2 + 5 + 12 && test.firstByteAfter() == 25 && test.bytes()[2] == 1 && test.bytes()[3] == 3);
	const size_t before = inverter.requests.size();
	test.begin({ 19200 }, nullptr, 1000, 5000);
	for(Millis now = 5025; test.running(); now += 25)
		test.tick(now);
	CHECK(test.length() == 0 && inverter.requests.size() == before);
}

static void findsTheSpeed()
{
	for(const uint32_t baud : { 9600u, 115200u })
		for(const bool noisy : { false, true })
		{
			SimulatedInverter inverter = sofar();
			inverter.baud = baud;
			inverter.noisyAtWrongSpeed = noisy;
			Bench bench(inverter);
			bench.run(40000);
			CHECK(bench.monitor.link() == Link::Online && bench.monitor.speed().value == baud);
			CHECK(bench.has("\"pv_power\":1300"));
			inverter.on = false;
			bench.run(30000);
			inverter.on = true;
			bench.run(45000);
			CHECK(bench.monitor.link() == Link::Online);
		}
}

static void startCanWait()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.monitor.start(bench.now, 20000);
	bench.run(19000);
	CHECK(inverter.requests.empty());
	bench.run(5000);
	CHECK(bench.monitor.link() == Link::Online);
}

static void numbersAndText()
{
	const struct { int32_t value; uint8_t decimals; const char* text; } cases[] = {
		{ 0, 0, "0" }, { -5, 2, "-0.05" }, { 1234, 2, "12.34" }, { -1000, 1, "-100.0" }, { INT32_MIN, 0, "-2147483648" } };
	for(const auto& item : cases)
	{
		char buffer[16];
		Text text(buffer, sizeof(buffer));
		writeNumber(text, item.value, item.decimals);
		CHECK(!strcmp(buffer, item.text));
	}
	char small[4];
	Text text(small, sizeof(small));
	text.add("abc");
	CHECK(text.fits());
	text.add("d");
	CHECK(!text.fits() && !strcmp(small, "abc"));
}

int main()
{
	detectsSofarAndReadsIt();
	onlyEverReads();
	detectsDeye();
	unknownInverterIsNotGuessed();
	ambiguousInverterIsNotGuessed();
	ownerCanChoose();
	olderFirmwareWithFewerRegisters();
	modelWithoutBattery();
	nightAndMorning();
	anotherInverterIsNoticed();
	badLine();
	lateAnswerIsNotMixedUp();
	faults();
	clockWraps();
	discovery();
	profilesAreConsistent();
	everyFamilyCanBeRead();
	sofarDetails();
	lineTestKeepsEveryByte();
	findsTheSpeed();
	startCanWait();
	numbersAndText();
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
