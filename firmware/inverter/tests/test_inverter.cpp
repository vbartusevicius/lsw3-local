// Runs the real library against simulated inverters. Exit code 0 means every check passed.
#include "../control/control_entities.h"
#include "../line_test.h"
#include "../history.h"
#include "../publish.h"
#include "../web.h"

#include <math.h>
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
	int refuseFrom = 0x10000;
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
			if((found == registers.end() && refuseUnknown) || count > longest || start + i >= refuseFrom)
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
			CHECK(request.size() == 8 && (request[1] == 3 || request[1] == 4) && request[5] <= RegisterRange::OwnMaxCount);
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

// The high words came with protocol 1.04. Older inverters have something else there, or nothing.
static void readsDeyePowerBeyond16Bits()
{
	SimulatedInverter inverter = deye();
	inverter.set(625, { 40000 });
	inverter.set(690, { 0 });
	inverter.set(653, { 45000 });
	inverter.set(636, { static_cast<uint16_t>(-36000 & 0xFFFF) });
	inverter.set(694, { 0xFFFF });
	Bench bench(inverter);
	bench.run(60000);
	CHECK(bench.has("\"grid_power\":-40000,") && bench.has("\"load_power\":45000,") && bench.has("\"inverter_power\":-36000"));

	// The sign changed between the reads of the two words
	SimulatedInverter turning = deye();
	turning.set(625, { 0xFFFB });
	turning.set(690, { 0 });
	turning.set(636, { 5 });
	turning.set(694, { 0xFFFF });
	Bench turningBench(turning);
	turningBench.run(60000);
	CHECK(turningBench.has("\"grid_power\":5,") && turningBench.has("\"inverter_power\":5,"));

	SimulatedInverter old = deye();
	old.set(2, { 0x0103 });
	old.set(625, { static_cast<uint16_t>(-700 & 0xFFFF) });
	Bench oldBench(old);
	oldBench.run(60000);
	CHECK(oldBench.has("\"grid_power\":700,"));
	CHECK(joinPower(0, 50000) == 50000 && joinPower(0, 50001) == 50001 - 65536 && joinPower(0xFFFF, 15536) == -50000 && joinPower(0xFFFF, 15535) == 15535);
	CHECK(joinPower(1, 4464) == 70000 && joinPower(0xFFFE, 61072) == -70000);

	SimulatedInverter refuses = deye();
	refuses.set(653, { 420 });
	refuses.refuseFrom = 690;
	Bench refusing(refuses);
	refusing.run(60000);
	CHECK(refusing.has("\"pv_power\":1750,") && refusing.has("\"grid_power\":-700,") && refusing.has("\"load_power\":420,"));
}

static std::string sections(const Monitor& monitor)
{
	char buffer[3072];	// as in the driver
	Text text(buffer, sizeof(buffer));
	writeSections(monitor, text);
	CHECK(text.fits());
	return buffer;
}

static void hasAll(const std::string& found, const std::vector<const char*>& parts)
{
	for(const char* part : parts)
		if(found.find(part) == std::string::npos)
		{
			failures++;
			printf("FAIL no %s\n  in %s\n", part, found.c_str());
		}
}

static void showsHowADeyeIsSet()
{
	SimulatedInverter inverter = deye();
	inverter.set(111, { 1 });
	inverter.set(142, { 1, 9000, 0, 1, 1 | 0x1F << 1 });
	inverter.set(148, { 0, 500, 900, 900, 1730, 2200 });
	inverter.set(154, { 5000, 12000, 12000, 12000, 8000, 100 });
	inverter.set(160, { 4900, 4900, 4900, 4900, 4900, 4900 });
	inverter.set(166, { 80, 20, 30, 30, 25, 40 });
	inverter.set(172, { 1, 0, 2, 0, 0, 3 });
	inverter.set(178, { 2 << 2 | 3 << 4 });
	inverter.set(190, { 3000, 6000 });
	Bench bench(inverter);
	bench.run(60000);
	const std::string found = sections(bench.monitor);
	hasAll(found, { "{\"drawer\":\"Inverter mode\",\"title\":\"Mode\",\"state\":\"Zero export to load, time of use\",\"rows\":[[\"Mode\",[\"Zero export to load, time of use\",\"inverter_mode\"]]]",
		"\"title\":\"Time of use\",\"state\":\"On\",\"head\":[[\"Mon Tue Wed Thu Fri\",\"slots_days\"],\"Battery\",\"Power\",\"Charges from\"],"
		"\"rows\":[[\"Time of use\",[\"On\",\"slots\"],\"\",\"\"],"
		"[[\"00:00 to 05:00\",\"slot1_time\"],[\"80 %\",\"slot1_charge\"],[\"5000 W\",\"slot1_power\"],[\"Grid\",\"slot1_source\"],{\"from\":0,\"to\":300,\"charges\":true,\"level\":80}],",
		"[[\"22:00 to 00:00\",\"slot6_time\"],[\"40 %\",\"slot6_charge\"],[\"100 W\",\"slot6_power\"],[\"Grid, generator\",\"slot6_source\"],{\"from\":1320,\"to\":0,\"charges\":true,\"level\":40}]]}",
		"\"title\":\"Peak shaving\",\"state\":\"On\",\"rows\":[[\"From the grid\",[\"On\",\"grid_shaving\"],[\"Up to 6000 W\",\"grid_shaving_power\"]],[\"From the generator\",[\"Off\",\"gen_shaving\"]",
		"\"drawer\":\"Export limit\",\"title\":\"Selling\",\"state\":\"Up to 9000 W\"" });

	for(size_t i = 0; i < bench.monitor.profile()->settings().size(); i++)
	{
		char buffer[LongestSetting];
		Text text(buffer, sizeof(buffer));
		CHECK(writeSetting(bench.monitor, i, ",", text) && text.fits());
		if(!i)
			hasAll(buffer, { "\"value\":\"Zero export to load\"", "\"options\":[\"Export first\",", "\"about\":[\"Sells what the house does not need." });
	}

	inverter.set(111, { 0 });
	inverter.set(145, { 0 });
	bench.run(60000);
	hasAll(sections(bench.monitor), { "\"49.00 V\"", "{\"from\":300,\"to\":540,\"charges\":false}", "\"state\":\"Nothing is sold\"" });

	SimulatedInverter strange = deye();
	strange.set(146, { 1 });
	strange.set(148, { 2575 });
	Bench strangeBench(strange);
	strangeBench.run(60000);
	CHECK(sections(strangeBench.monitor).find("Time of use\"") == std::string::npos);
	CHECK(sections(strangeBench.monitor).find("Peak shaving") == std::string::npos);
}

static void showsHowASofarIsSet()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0x1023, { 1, 50 });
	inverter.set(0x1111, { 0, 1, 0x0001, 0x1700, 0, 0, 0, 1000, 0, 1000, 0, 0, 0, 0, 0 });
	inverter.set(0x1120, { 1, 1, 0x0200, 0x0500, 90, 0, 4000, 0x0A01, 0x021C, 0x7F, 0, 0, 0, 0, 0, 0 });
	inverter.set(0x1130, { 0, 5000, 0, 3000 });
	Bench bench(inverter);
	bench.run(60000);
	hasAll(sections(bench.monitor), { "\"title\":\"Mode\",\"state\":\"Passive\"", "[\"Rule shown\",\"2 of 8, on\"],[\"Time\",\"02:00 to 05:00\"],[\"Charges up to\",\"90 %\"]",
		"[\"Days\",\"Every day\"],[\"Dates (month-day)\",\"10-01 to 02-28\"]", "[\"Charge\",\"00:01 to 23:00\",\"1000 W\"],[\"Discharge\",\"Off\",\"\"]",
		"[\"Most from the grid\",\"5000 W\"],[\"Most to the grid\",\"3000 W\"]", "\"title\":\"Selling\",\"state\":\"5000 W\"" });

	// Rules that nobody filled in
	SimulatedInverter empty = sofar();
	empty.zeros(0x1111, 15);
	empty.zeros(0x1120, 16);
	empty.zeros(0x1130, 4);
	Bench emptyBench(empty);
	emptyBench.run(60000);
	const std::string found = sections(emptyBench.monitor);
	for(const char* title : { "Time of use", "Peak shaving", "Selling" })
		CHECK(found.find(title) == std::string::npos);
}

// What a new kind of section takes: one function and one line, in the profile of the inverter that has it
static void anySectionIsWritten()
{
	static const Section brake = { "Wind turbine", "Brake", [](const RegisterStore&, SectionWriter& section)
	{
		section.open("Released");
		section.row({ "A \"quoted\" name that is much longer than a cell", "1" });
	} };
	static const Section unknown = { "Wind turbine", "Speed", [](const RegisterStore&, SectionWriter&) {} };
	SizedRegisterStore<1, 1> registers;
	char buffer[200];
	Text text(buffer, sizeof(buffer));
	SectionWriter first(brake, "", true, text), second(unknown, ",", true, text);
	brake.write(registers, first);
	unknown.write(registers, second);
	CHECK(first.close() && !second.close());
	CHECK(!strcmp(buffer, "{\"drawer\":\"Wind turbine\",\"title\":\"Brake\",\"state\":\"Released\",\"rows\":[[\"A _quoted_ name that is much longer\",\"1\"]]}"));
}

// What the page and the commands rely on
static void everySettingIsSound()
{
	for(const Profile* profile : allProfiles())
	{
		size_t longest = 2;
		for(const Setting& setting : profile->settings())
			longest += strlen(setting.key) + Setting::LongestValue + 6;
		CHECK(controlEntityCount(*profile) < 64 && longest < 1792);	// one bit for each, and one message, in drv_inverter_control.cpp
	}
	for(const Profile* profile : allProfiles())
		for(size_t i = 0; i < profile->settings().size(); i++)
		{
			const Setting& setting = profile->settings()[i];
			CHECK(strlen(setting.key) < 24 && findSetting(profile->settings(), setting.key) == &setting);
			CHECK(setting.lowest <= setting.highest && setting.bits && setting.shift + setting.bits <= 16 * setting.registers());
			CHECK((setting.kind == Setting::Kind::Choice) == (setting.options != nullptr));
			CHECK(!setting.about || setting.options);
			for(const char* taken : { "control", "battery_mode", "storage_mode", "export_limit", "peak_shaving", "timing", "time_of_use" })
				CHECK(strncmp(setting.key, taken, strlen(taken)));
			for(const int32_t value : { setting.lowest, setting.highest })
			{
				char buffer[64];
				Text text(buffer, sizeof(buffer));
				const uint32_t mask = UINT32_MAX >> (32 - setting.bits), content = ~(mask << setting.shift) | (static_cast<uint32_t>(value) & mask) << setting.shift;
				uint32_t after = 0;
				setting.writeValue(content, text);
				CHECK(text.length() <= Setting::LongestValue && setting.change(buffer, ~(mask << setting.shift), after) && after == content);
			}
		}
}

static std::string overview(const Monitor& monitor)
{
	char buffer[3072];
	Text text(buffer, sizeof(buffer));
	writeOverview(monitor, {}, 0, text);
	CHECK(text.fits());
	return buffer;
}

static void tellsHowADeyeIsDoing()
{
	SimulatedInverter inverter = deye();
	inverter.set(111, { 1 });
	inverter.set(115, { 15 });
	inverter.set(142, { 1, 0, 0, 0, 0x00FF });
	inverter.set(212, { 0, 100, 0, 5210 });
	inverter.set(224, { 97 });
	Bench bench(inverter);
	bench.run(60000);
	for(const char* part : { "\"faults\":\"none\"", "\"mode\":\"Zero export to load, time of use\"", "\"battery_reserve\":15", "\"battery_soh\":97,",
		"\"battery_charge_limit\":0,", "\"battery_discharge_limit\":100," })
		CHECK(bench.has(part));
	for(const char* part : { "battery_capacity", "backup_minutes", "battery_minutes" })
		CHECK(!bench.has(part));
	CHECK(overview(bench.monitor).find("\"faults\"") == std::string::npos);

	// No battery that reports, and one that is managed by its voltage
	SimulatedInverter plain = deye();
	plain.set(111, { 0 });
	plain.set(115, { 15 });
	Bench plainBench(plain);
	plainBench.run(60000);
	for(const char* part : { "battery_reserve", "battery_soh", "battery_charge_limit" })
		CHECK(!plainBench.has(part));
	CHECK(plainBench.has("\"mode\":\"Export first\""));
}

static void namesDeyeFaults()
{
	const struct { uint16_t state; std::vector<uint16_t> words; bool fault; const char* faults; } cases[] = {
		{ 2, { 0, 0x4000, 0, 0, 0, 0 }, false, "W31 Battery lost" },
		{ 2, { 0, 0, 0x1000, 0, 0, 0 }, false, "none" },
		{ 3, { 0, 0, 0, 0, 0, 0 }, false, "Alarm without a code" },
		{ 4, { 4, 0, 0, 0x0080, 4, 0x8000 }, true, "F24 Low solar insulation, F35 No grid, F64 Heatsink too hot, W03 Grid phases in wrong order" },
		{ 4, { 0, 0, 1, 0, 0, 0 }, true, "F01" },
	};
	for(const auto& item : cases)
	{
		SimulatedInverter inverter = deye();
		inverter.set(500, { item.state });
		inverter.set(553, item.words);
		Bench bench(inverter);
		bench.run(60000);
		const std::string shown = "\"faults\":[\"" + std::string(item.faults) + "\"]";
		CHECK(bench.has("\"faults\":\"" + std::string(item.faults) + "\"") && bench.monitor.status().fault == item.fault);
		CHECK((overview(bench.monitor).find(shown) != std::string::npos) == (strcmp(item.faults, "none") != 0));
	}
	SimulatedInverter all = deye();
	all.set(500, { 4 });
	all.set(553, std::vector<uint16_t>(6, 0xFFFF));
	Bench bench(all);
	bench.run(60000);
	CHECK(strstr(bench.monitor.status().faults, "F01, F02") && strstr(bench.monitor.status().faults, " ..."));
}

static std::string detail(const Monitor& monitor, const char* name)
{
	char buffer[200];
	for(size_t i = 0; i < monitor.details().count(); i++)
	{
		Text out(buffer, sizeof(buffer));
		if(!strcmp(monitor.details().field(i).name, name))
			return monitor.details().writeValue(i, monitor.registers(), out) ? buffer : "unknown";
	}
	return "no such value";
}

static void readsOurOwnDeyeValues()
{
	SimulatedInverter inverter = deye();
	inverter.set(78, { static_cast<uint16_t>(-105 & 0xFFFF) });
	inverter.set(228, { 0xC002 });
	inverter.set(336, { 0x0501 | 1 << 1 });
	inverter.set(344, { 0 });
	inverter.set(354, { 2530 });
	inverter.set(504, { 1, 1 });
	inverter.set(589, { 64 });
	inverter.set(593, { 5310, 250, static_cast<uint16_t>(-1300 & 0xFFFF), 1180 });
	inverter.set(710, { static_cast<uint16_t>(-12 & 0xFFFF) });
	// The sign of CT 2 changed between the reads of its two words, and the power factor is not measured
	inverter.set(605, { static_cast<uint16_t>(-536 & 0xFFFF) });
	inverter.set(701, { 0 });
	inverter.set(621, { 0 });
	inverter.set(340, { 20000 });
	Bench bench(inverter);
	bench.run(200000);
	const struct { const char* name; const char* value; } expected[] = {
		{ "Reactive Power Regulation", "-10.5" }, { "Remote Access", "Enabled" }, { "Time Sync", "Disabled" },
		{ "Parallel Role", "Master" }, { "Parallel Phase", "B" }, { "Parallel Address", "1" }, { "Grid Measured By", "CT" },
		{ "Overvoltage Trip 1", "253" }, { "Total Grid-side Energy", "6553.7" }, { "Battery Input 2 SOC", "64" },
		{ "Battery Input 2 Voltage", "53.1" }, { "Battery Input 2 Current", "2.5" }, { "Battery Input 2 Power", "-1300" },
		{ "Battery Input 2 Temperature", "18" }, { "Grid L1 Reactive Power", "-120" },
		{ "Internal CT2 Power", "-536" }, { "Grid Power Factor", "unknown" }, { "Max Solar Power", "20000" }, { "PV Power", "1750" },
	};
	for(const auto& value : expected)
	{
		const std::string found = detail(bench.monitor, value.name);
		if(found != value.value)
			printf("%s is %s\n", value.name, found.c_str());
		CHECK(found == value.value);
	}
	// What a SUN-20K-SG05LP3 with two solar inputs has where it has nothing
	SimulatedInverter real = deye();
	real.set(22, { 0x0203 });
	real.set(111, { 2 });
	real.set(146, { 0xFF });
	real.set(178, { 162 });
	real.set(217, { 80 });
	real.set(230, std::vector<uint16_t>(1, 0xFFFF));
	real.set(234, { 0xFFFF });
	real.set(241, std::vector<uint16_t>(20, 0xFFFF));
	real.set(310, { 0, 900 });
	real.set(363, { 2000, 500, 0, 11000 });
	real.set(374, { 1, 9300, 4360 });
	real.set(404, { 1, 1000, 1000 });
	real.set(384, { 4980, 4980 });
	real.set(390, { 5020, 4000 });
	real.set(672, { 0, 0 });
	real.set(716, { 0xFFFF, 0xFFFF });
	real.set(727, { 60, 0xFFFF, 0, 1100 });
	Bench tester(real);
	tester.run(200000);
	const struct { const char* name; const char* value; } seen[] = {
		{ "PV5 Power", "unknown" }, { "PV6 Power", "unknown" }, { "PV8 Power", "unknown" }, { "Battery Input 2 BMS SOC", "unknown" }, { "Battery Input 2 Brand", "unknown" },
		{ "Power losses", "0" }, { "Battery BMS Temperature", "unknown" }, { "DSP Running Time", "unknown" }, { "Max EV Charge Power", "unknown" }, { "EV Charge Mode", "unknown" },
		{ "Underfrequency Start", "49.8" }, { "Overfrequency Start", "50.2" }, { "Grid Peak shaving", "Off" }, { "Generator Peak shaving", "Off" },
		{ "AC Coupling", "unknown" }, { "Overfrequency Droop", "4" }, { "Battery BMS SOH", "unknown" }, { "Battery BMS Rated Capacity", "unknown" },
		{ "Wind Input", "None" }, { "Wind Voltage 1", "unknown" }, { "Volt-Watt", "Disabled" }, { "Volt-Watt V1", "unknown" },
		{ "Volt-VAR V1", "93" }, { "Volt-VAR VAr1", "43.6" }, { "Volt-VAR Lock-in", "20" }, { "Watt-PF PF1", "1" },
		{ "Time of Use", "Enabled, Monday, Tuesday, Wednesday, Thursday, Friday, Saturday, Sunday" },
	};
	for(const auto& value : seen)
	{
		const std::string found = detail(tester.monitor, value.name);
		if(found != value.value)
			printf("%s is %s\n", value.name, found.c_str());
		CHECK(found == value.value);
	}
	// A large one really has such a power, so nothing is corrected
	SimulatedInverter large = deye();
	large.set(0, { 0x0600 });
	large.set(605, { 60000 });
	large.set(701, { 0 });
	Bench eighty(large);
	eighty.run(200000);
	CHECK(eighty.has("\"profile\":\"deye-3p-hv\"") && detail(eighty.monitor, "Internal CT2 Power") == "60000");
	SimulatedInverter single = deye();
	Bench one(single);
	one.run(200000);
	CHECK(detail(one.monitor, "Battery Input 2 SOC") == "unknown");

	// An older inverter refuses our registers. The ones ha-solarman reads next to them still arrive.
	SimulatedInverter older = deye();
	older.set(680, { 3105 });
	older.refuseFrom = 690;
	Bench olderBench(older);
	olderBench.run(200000);
	CHECK(detail(olderBench.monitor, "PV3 Voltage") == "310.5");
}

static void paceInWords()
{
	ReadingPace pace;
	CHECK(pace.seconds == 5);
	for(const char* good : { "1", "2", "5", "10" })
	{
		char buffer[LongestLine];
		Text line(buffer, sizeof(buffer));
		ReadingPace again;
		CHECK(parsePace(good, pace));
		writePace(pace, line);
		CHECK(parseStoredPace(buffer, again) && again.seconds == pace.seconds);
		buffer[0] = '2';
		CHECK(!parseStoredPace(buffer, again) && again.seconds == 5);
	}
	for(const char* bad : { "", "0", "3", "05", "1 ", "-1", "11", "257", "5.0" })
		CHECK(!parsePace(bad, pace) && pace.seconds == 10);
	CHECK(!parseStoredPace("", pace) && pace.seconds == 5);
}

// A line at 9600 baud. That the inverter thinks for 50 ms is a guess.
class SlowInverter final : public SimulatedInverter
{
public:
	explicit SlowInverter(const SimulatedInverter& like) : SimulatedInverter(like) {}
	const Millis* clock = nullptr;

	void transmit(const uint8_t* data, size_t length) override
	{
		SimulatedInverter::transmit(data, length);
		uint8_t answer[256];
		readyAt = *clock + 50 + static_cast<Millis>(length + SimulatedInverter::received(answer, sizeof(answer))) * 10000 / 9600;
	}
	size_t received(uint8_t* data, size_t capacity) override { return *clock >= readyAt ? SimulatedInverter::received(data, capacity) : 0; }

private:
	Millis readyAt = 0;
};

static void readsPowerAsOftenAsWanted()
{
	const struct { const char* pace; double least, most; } cases[] = { { "1", 1, 3 }, { "2", 1.9, 3 }, { "5", 4.9, 5.5 }, { "10", 9.9, 10.5 } };
	for(const auto& item : cases)
	{
		SlowInverter inverter(deye());
		inverter.baud = 9600;
		Bench bench(inverter);
		inverter.clock = &bench.now;
		ReadingPace pace;
		CHECK(parsePace(item.pace, pace));
		bench.monitor.setPace(pace);
		bench.run(120000);
		CHECK(bench.monitor.link() == Link::Online);
		inverter.requests.clear();
		bench.run(300000);
		size_t power = 0, totals = 0;
		for(const Bytes& request : inverter.requests)
		{
			const int start = request[2] << 8 | request[3];
			power += start == 586;
			totals += start == 514;
		}
		const double every = 300.0 / static_cast<double>(power), slow = 300.0 / static_cast<double>(totals);
		printf("a Deye at 9600 baud, asked every %s s: power every %.1f s, totals every %.1f s\n", item.pace, every, slow);
		CHECK(every >= item.least && every <= item.most && slow <= 100);
	}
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
	otherSpeed.baud = 14400;
	otherSpeed.noisyAtWrongSpeed = true;
	for(SimulatedInverter* inverter : { &otherDeye, &noSerial, &strangeState, &refusesAll, &otherSpeed })
	{
		Bench bench(*inverter);
		bench.run(120000);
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
		writeDiscovery(bench.monitor, i, { "dev1", "My \"solar\"", "base/topic", "1.2.3", "http://192.168.1.2" }, text);
		CHECK(text.fits() && text.length() < 1100);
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
	CHECK(detectableProfiles().size() == 7 && allProfiles().size() > 30);
	for(const Profile* profile : allProfiles())
		for(const Profile* other : allProfiles())
			CHECK(profile == other || profile->definition() != other->definition());	// no inverter is listed twice
	for(const auto& old : std::vector<std::pair<const char*, const char*>>{ { "sofar-g3hyd", "sofar-g3" }, { "sofar-hybrid-v2", "sofar-hyd-es" },
		{ "deye-hybrid", "deye-1p-hybrid" }, { "deye-p3", "deye-3p-lv" }, { "deye-p3-v2", "deye-3p-hv" }, { "sofar-hybrid", "sofar-hybrid" } })
		CHECK(!strcmp(findProfile(allProfiles(), old.first)->id(), old.second));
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
			CHECK(entityCount(bench.monitor) <= MaxEntities);
			sections(bench.monitor);	// fits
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
				CHECK(request.size() == 8 && (request[1] == 3 || request[1] == 4) && request[5] <= RegisterRange::OwnMaxCount);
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

static double derivedValue(const Monitor& monitor, Metric metric)
{
	const Readings readings(*monitor.profile(), monitor.registers());
	for(const DerivedSensor& sensor : derivedSensors())
	{
		int32_t value;
		if(sensor.metric == metric && readDerived(sensor, readings, value))
			return value / (sensor.decimals ? 10.0 : 1.0);
	}
	return -1;	// unknown
}

static double derivedFor(const std::vector<std::pair<uint16_t, uint16_t>>& changes, Metric metric)
{
	SimulatedInverter inverter = sofar();
	// The registers of the real inverter, 2026-12-27
	for(const auto& change : std::vector<std::pair<uint16_t, uint16_t>>{ { 0x0586, 25 }, { 0x0589, 19 }, { 0x0485, 29 },
		{ 0x0488, 0xFFC9 }, { 0x04AF, 87 }, { 0x0604, 3993 }, { 0x0605, 1 }, { 0x0606, 0 }, { 0x0608, 80 }, { 0x0609, 98 },
		{ 0x066B, 37 }, { 0x1046, 1 }, { 0x104D, 80 }, { 0x104E, 90 }, { 0x0685, 72 }, { 0x0689, 1253 }, { 0x068D, 1315 },
		{ 0x0691, 0 }, { 0x0493, 0xFFD2 }, { 0x049E, 0xFFD3 }, { 0x04A9, 0xFFD2 } })
		inverter.set(change.first, { change.second });
	for(const auto& change : changes)
		inverter.set(change.first, { change.second });
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	return derivedValue(bench.monitor, metric);
}

static void ratedCycles()
{
	const auto has8000 = [](uint16_t protocol, uint16_t ampereHours, uint16_t voltage)
	{
		SimulatedInverter inverter = sofar();
		inverter.refuseUnknown = false;
		inverter.set(0x1046, { protocol });
		inverter.set(0x066B, { ampereHours });
		inverter.set(0x0604, { voltage });
		Bench bench(inverter);
		bench.run(20000);
		char buffer[2560];
		Text text(buffer, sizeof(buffer));
		writeOverview(bench.monitor, { "a", "b", "off", 0, 0, 0, 0, 0, "working", false, 0, "power" }, bench.now, text);
		CHECK(bench.monitor.link() == Link::Online && text.fits() && !bench.has("rated_cycles"));	// not in MQTT
		const std::string json = buffer;
		const bool found = json.find("\"battery_rated_cycles\":8000,") != std::string::npos;
		CHECK(found || json.find("rated_cycles") == std::string::npos);
		return found && json.find("rated_cycles") < json.find("\"values\"");
	};
	CHECK(has8000(1, 37, 3993) && has8000(1, 74, 3993) && has8000(1, 37 * 270, 3993));
	CHECK(has8000(1, 37, 1500) && has8000(1, 37, 5600));
	CHECK(!has8000(1, 37, 1499) && !has8000(1, 37, 5601) && !has8000(1, 37, 0));
	CHECK(!has8000(0, 37, 3993) && !has8000(2, 37, 3993) && !has8000(11, 37, 3993));
	CHECK(!has8000(1, 0, 3993) && !has8000(1, 36, 3993) && !has8000(1, 38, 3993) && !has8000(1, 37 * 271, 3993));
}

// The longest overview there can be, with the longest value everywhere at the same time
static void overviewFitsItsBuffer()
{
	constexpr size_t BufferSize = 3072;		// of sendOverview() in drv_inverter_web.cpp
	constexpr size_t LongestNumber = 12;	// -2147483648 and a decimal point
	constexpr size_t LongestDetail = 127, LongestSerial = 23, LongestStateText = 32, LongestName = 64;
	const char* const frame = "{\"inverter\":{\"link\":\"unknown\",\"model\":\"\",\"serial\":\"\",\"software\":\"\",\"battery_rated_cycles\":65535,"
		"\"state\":\"\",\"mode\":\"\",\"fault\":false,\"faults\":[\"\"],\"silent_s\":4294967295},\"values\":{},\"logger\":{\"uptime_s\":4294967295,"
		"\"rssi\":-2147483648,\"clients\":4294967295,\"client_reads\":4294967295,\"answers\":4294967295,\"failed\":4294967295,"
		"\"baud\":4294967295,\"free_memory\":4294967295,\"name\":\"\",\"version\":\"\",\"mqtt\":\"disconnected\",\"storage\":\"clearing\",\"restart\":\"unexplained\","
		"\"access\":\"write 255.255.255.255\",\"outside\":{\"writes\":4294967295,\"writes_hour\":20,\"age_s\":4294967,\"function\":255,"
		"\"start\":65535,\"count\":65535,\"from\":\"255.255.255.255\",\"result\":\"unconfirmed\"},\"behind\":false,\"time\":4294967295}}";
	size_t longest = 0, longestSeen = 0;
	for(const Profile* profile : allProfiles())
	{
		size_t values = 0;
		for(const Sensor& sensor : profile->sensors())
			values += strlen(describe(sensor.metric).key) + strlen("\"\":,") + LongestNumber;
		for(const DerivedSensor& sensor : derivedSensors())
			values += strlen(describe(sensor.metric).key) + strlen("\"\":,") + LongestNumber;
		const size_t length = strlen(frame) + strlen(profile->name()) + LongestSerial + 2 * LongestDetail + 2 * LongestStateText
			+ 2 * LongestName + values;
		longest = length > longest ? length : longest;

		// And what really comes out with extreme registers
		for(const uint16_t fill : std::vector<uint16_t>{ 0xFFFF, 0x8000, 0x7FFF, 0x4242 })
		{
			if(!profile->sensors().size())
				continue;
			SimulatedInverter inverter;
			for(const RegisterRange& run : profile->definition()->runs)
				inverter.set(run.start, std::vector<uint16_t>(run.count, fill), static_cast<int>(run.function));
			for(const Block& block : profile->blocks())
				inverter.set(block.range.start, std::vector<uint16_t>(block.range.count, fill));
			for(const RegisterRange& range : profile->fingerprint())
				inverter.set(range.start, std::vector<uint16_t>(range.count, fill), static_cast<int>(range.function));
			Bench bench(inverter);
			bench.monitor.choose(profile, bench.now);
			bench.run(60000);
			const std::string name(LongestName, 'x');
			char buffer[BufferSize];
			Text text(buffer, sizeof(buffer));
			writeOverview(bench.monitor, { name.c_str(), name.c_str(), "disconnected", UINT32_MAX, INT32_MIN, UINT32_MAX, UINT32_MAX, UINT32_MAX,
				"clearing", false, UINT32_MAX, "unexplained" },
				bench.now, text);
			CHECK(bench.monitor.link() == Link::Online && text.fits() && text.length() <= length);
			longestSeen = text.length() > longestSeen ? text.length() : longestSeen;
		}
	}
	printf("longest overview: %zu bytes at most, %zu seen, buffer %zu\n", longest, longestSeen, BufferSize);
	CHECK(longest < BufferSize);
}

static void webDocuments()
{
	SimulatedInverter inverter = sofar();
	inverter.refuseUnknown = false;
	inverter.set(0x0405, { 0x0002 });
	Bench bench(inverter);
	const LoggerFacts logger = { "My \"solar\"", "1.2.3", "off", 1000, -61, 1, 120, 122000, "working", false, 1800000000, "stuck" };
	const auto overview = [&]
	{
		char buffer[2560];
		Text text(buffer, sizeof(buffer));
		writeOverview(bench.monitor, logger, bench.now, text);
		CHECK(text.fits());
		if(getenv("SHOW_JSON"))
			printf("JSON %s\n", buffer);
		return std::string(buffer);
	};
	const auto has = [&](const char* part) { return overview().find(part) != std::string::npos; };
	CHECK(has("\"link\":\"silent\"") && has("\"values\":{}"));
	bench.run(40000);
	CHECK(has("\"link\":\"online\"") && has("\"fault\":true") && has("ID02 Grid Undervoltage Protection") && has("\"pv_power\":1300,"));
	size_t rows = 0, index = 0;
	do
	{
		char buffer[2048];
		Text text(buffer, sizeof(buffer));
		index = writeDetailRows(bench.monitor, index, text);
		CHECK(text.fits());
		if(getenv("SHOW_JSON"))
			printf("JSON [%s]\n", buffer);
		for(const char* c = buffer; *c; c++)
			rows += *c == '[';
	} while(index);
	CHECK(rows > 70);
	inverter.on = false;
	bench.run(90000);
	CHECK(has("\"link\":\"silent\"") && has("\"silent_s\":9") && has("\"values\":{}"));
	for(const Profile* profile : allProfiles())
	{
		char buffer[192];
		Text text(buffer, sizeof(buffer));
		writeModel(*profile, text);
		CHECK(text.fits());
	}
}

static void calculatedValues()
{
	const double Unknown = -1;
	const struct { Metric metric; std::vector<std::pair<uint16_t, uint16_t>> changes; double expected; } cases[] = {
		{ Metric::SelfSufficiency, {}, 0 },										// more bought than used
		{ Metric::SelfSufficiency, { { 0x068D, 500 } }, 60 },					// (12.53 - 5) / 12.53
		{ Metric::SelfSufficiency, { { 0x068D, 0 } }, 100 },
		{ Metric::SelfSufficiency, { { 0x0689, 9 } }, Unknown },				// 0.09 kWh used
		{ Metric::SelfConsumption, {}, 100 },
		{ Metric::SelfConsumption, { { 0x0691, 18 } }, 75 },
		{ Metric::SelfConsumption, { { 0x0685, 0 } }, Unknown },
		{ Metric::GridImportPower, {}, 550 },
		{ Metric::GridExportPower, {}, 0 },
		{ Metric::GridExportPower, { { 0x0488, 120 } }, 1200 },
		{ Metric::GridImportPower, { { 0x0488, 120 } }, 0 },
		{ Metric::BatteryChargePower, { { 0x0606, 150 } }, 1500 },
		{ Metric::BatteryDischargePower, { { 0x0606, 0xFF6A } }, 1500 },
		{ Metric::BatteryChargePower, { { 0x0604, 0 } }, Unknown },				// no battery
		{ Metric::InverterLoss, {}, 150 },										// 440 - 0 - 290
		{ Metric::InverterLoss, { { 0x0485, 60 } }, 0 },
		{ Metric::BatteryCapacity, {}, 14.5 },									// 37 Ah * 399.3 V * 98 %
		{ Metric::BatteryCapacity, { { 0x1046, 11 } }, 1.9 },					// 37 Ah * 51.2 V * 98 %
		{ Metric::BatteryCapacity, { { 0x066B, 0 } }, Unknown },
		{ Metric::BatteryCapacity, { { 0x066B, 10000 } }, Unknown },
		{ Metric::BatteryCapacity, { { 0x0609, 0 } }, Unknown },
		{ Metric::BatteryReserve, {}, 20 },
		{ Metric::BatteryMinutes, {}, Unknown },								// idle
		{ Metric::BatteryMinutes, { { 0x0606, 4 } }, Unknown },					// 40 W
		{ Metric::BatteryMinutes, { { 0x0606, 100 } }, 174 },					// 20 % of 14.48 kWh at 1 kW
		{ Metric::BatteryMinutes, { { 0x0606, 0xFF9C } }, 521 },				// 60 % of 14.48 kWh at 1 kW
		{ Metric::BatteryMinutes, { { 0x0606, 0xFF9C }, { 0x0608, 15 } }, 0 },	// below the reserve
		{ Metric::BatteryMinutes, { { 0x0606, 100 }, { 0x0608, 100 } }, 0 },
		{ Metric::BackupMinutes, {}, 699 },										// 70 % of 14.48 kWh at 870 W
		{ Metric::BackupMinutes, { { 0x04AF, 4 } }, Unknown },
		{ Metric::BackupMinutes, { { 0x04AF, 5 } }, 5999 },
		{ Metric::PhaseImbalance, {}, 10 },
		{ Metric::BatteryChargePower, { { 0x060B, 4000 }, { 0x060D, 50 }, { 0x060F, 40 }, { 0x0606, 100 } }, 1500 },	// two batteries
	};
	for(const auto& item : cases)
	{
		const double value = derivedFor(item.changes, item.metric);
		if(fabs(value - item.expected) > 0.01)
			printf("%s: %g instead of %g\n", describe(item.metric).key, value, item.expected);
		CHECK(fabs(value - item.expected) <= 0.01);
	}
}

static void historyKeepsADay()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter, 0xFFFFFFFF - 1000000);	// the clock wraps on the way
	bench.run(8000);
	const Readings readings(*bench.monitor.profile(), bench.monitor.registers());
	static History history;
	Millis now = bench.now;
	const auto minutes = [&](int count, const Readings* source)
	{
		for(int i = 0; i < count * 60; i++, now += 1000)
			history.sample(source, now);
	};
	int32_t value;
	CHECK(history.end() == 0);
	minutes(11, &readings);
	CHECK(history.end() == 2 && history.get(History::Series::Solar, 0, value) && value == 1300);
	CHECK(history.get(History::Series::Grid, 1, value) && value == -100);
	CHECK(history.get(History::Series::Charge, 1, value) && value == 55);
	CHECK(history.newestAge(now) >= 60000 && history.newestAge(now) < 62000);
	minutes(20, nullptr);
	CHECK(history.end() == 6 && !history.get(History::Series::Solar, 4, value));
	char buffer[256];
	Text text(buffer, sizeof(buffer));
	writeHistory(history, History::Series::Solar, 0, 0, 3, text);
	writeHistory(history, History::Series::Solar, 0, 3, 6, text);
	CHECK(!strcmp(buffer, "1300,1300,1300,null,null,null"));
	minutes(30 * 60, &readings);
	CHECK(history.end() - history.begin() == History::Steps && !history.get(History::Series::Solar, history.begin() - 1, value));
	CHECK(history.get(History::Series::Solar, history.begin(), value) && history.get(History::Series::Solar, history.end() - 1, value));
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
	for(const uint32_t baud : { 115200u, 9600u, 19200u, 38400u, 57600u, 4800u })
		for(const bool noisy : { false, true })
		{
			SimulatedInverter inverter = sofar();
			inverter.baud = baud;
			inverter.noisyAtWrongSpeed = noisy;
			Bench bench(inverter);
			bench.run(110000);
			CHECK(bench.monitor.link() == Link::Online && bench.monitor.speed().value == baud);
			CHECK(bench.has("\"pv_power\":1300"));
			inverter.on = false;
			bench.run(30000);
			inverter.on = true;
			bench.run(120000);
			CHECK(bench.monitor.link() == Link::Online && bench.monitor.speed().value == baud);
		}
}

static void searchBeginsWithTheSpeedThatWorked()
{
	SimulatedInverter inverter = sofar();
	inverter.baud = 9600;
	Bench bench(inverter);
	bench.run(40000);
	CHECK(bench.monitor.link() == Link::Online);
	inverter.on = false;
	bench.run(30000);
	for(int search = 0; search < 3; search++)
	{
		size_t asked;
		do
		{
			asked = inverter.requests.size();
			bench.run(Monitor::SearchPause / 2);
		}
		while(asked != inverter.requests.size());
		CHECK(bench.monitor.speed().value == inverter.baud);
		bench.run(Monitor::SearchPause);
	}
	inverter.baud = 57600;	// another inverter
	inverter.on = true;
	bench.run(300000);
	CHECK(bench.monitor.link() == Link::Online && bench.monitor.speed().value == inverter.baud);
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

struct GuestRead
{
	GuestRead(uint16_t start, uint8_t count) : pdu{ 3, static_cast<uint8_t>(start >> 8), static_cast<uint8_t>(start), 0, count } {}
	bool takesSeat(Monitor& monitor) const { return monitor.seatGuest({ { 1 }, pdu, sizeof(pdu), 0 }) == Seat::Taken; }

	uint8_t pdu[5];
};

static uint16_t guestValue(const Monitor& monitor, int index)
{
	CHECK(monitor.guestAnswerLength() > static_cast<size_t>(3 + 2 * index));
	return static_cast<uint16_t>(monitor.guestAnswer()[2 + 2 * index] << 8 | monitor.guestAnswer()[3 + 2 * index]);
}

// A guest read interleaves with the poller over 60 s; both make progress.
static void guestTurnsWithBusyPoller()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const uint32_t before = bench.monitor.answers();
	const uint32_t guestBefore = bench.monitor.guestReads();
	// Seat a guest read for 125 registers and wait for it.
	const GuestRead read(0x1000, 125);
	CHECK(read.takesSeat(bench.monitor));
	CHECK(bench.monitor.guest() == GuestState::Waiting);
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	CHECK(guestValue(bench.monitor, 0) == 0);
	CHECK(guestValue(bench.monitor, 124) == 0);
	bench.monitor.dismissGuest();
	// The poller kept running.
	CHECK(bench.monitor.answers() > before);
	CHECK(bench.monitor.guestReads() == guestBefore + 1);
	// Seat several guests over 60 s; the poller keeps up.
	for(int i = 0; i < 10; i++)
	{
		bench.run(2000);
		CHECK(read.takesSeat(bench.monitor));
		bench.run(5000);
		CHECK(bench.monitor.guest() == GuestState::Answered);
		bench.monitor.dismissGuest();
	}
	CHECK(bench.monitor.answers() > before + 20);
}

// Guest A on the wire, then dismiss and seat B with the same count but a different register.
// B must get B's value, not A's late answer.
static void guestDismissOnWireThenSeat()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	inverter.set(0x1000, { 0x1111 });
	inverter.set(0x1001, { 0x2222 });
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	// Seat A for register 0x1000, count 1.
	const GuestRead a(0x1000, 1);
	CHECK(a.takesSeat(bench.monitor));
	// Tick once so the request is really sent on the wire.
	bench.run(25);
	// Dismiss A before its answer arrives.
	bench.monitor.dismissGuest();
	CHECK(bench.monitor.guest() == GuestState::Empty);
	// Seat B for a different register with the same count.
	const GuestRead b(0x1001, 1);
	CHECK(b.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	// B gets B's value, not A's.
	CHECK(guestValue(bench.monitor, 0) == 0x2222);
	bench.monitor.dismissGuest();
}

// A guest re-seated the instant it is answered for 60 s: the fast blocks are still
// read about every 5 s (count them) AND many guests are served.
static void guestReseatedContinuously()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	inverter.refuseUnknown = false;
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const GuestRead read(0x1000, 1);
	const size_t before = inverter.requests.size();
	const uint32_t failedBefore = bench.monitor.failures();
	uint32_t guests = 0;
	for(Millis elapsed = 0; elapsed < 60000; elapsed += 25)
	{
		if(bench.monitor.guest() == GuestState::Answered || bench.monitor.guest() == GuestState::Refused || bench.monitor.guest() == GuestState::Failed)
		{
			bench.monitor.dismissGuest();
			guests++;
		}
		if(bench.monitor.guest() == GuestState::Empty)
			read.takesSeat(bench.monitor);
		bench.run(25);
	}
	CHECK(guests > 300);
	// The power values still come every 5 seconds
	int powerReads = 0;
	for(size_t i = before; i < inverter.requests.size(); i++)
		powerReads += inverter.requests[i][2] == 0x04 && inverter.requests[i][3] == 0x84;
	CHECK(powerReads >= 11 && powerReads <= 13);
	CHECK(bench.monitor.failures() == failedBefore);
}

// Dismiss a guest before it was ever sent, then a new guest works.
static void dismissBeforeSent()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const GuestRead a(0x1000, 1);
	CHECK(a.takesSeat(bench.monitor));
	// Dismiss immediately, before any tick.
	bench.monitor.dismissGuest();
	CHECK(bench.monitor.guest() == GuestState::Empty);
	// A new guest works.
	const GuestRead b(0x1000, 1);
	CHECK(b.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	bench.monitor.dismissGuest();
}

// A waiting guest becomes Failed when the link is lost.
static void guestDuringLinkLoss()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const GuestRead read(0x0404, 1);
	CHECK(read.takesSeat(bench.monitor));
	inverter.on = false;
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Failed);
	bench.monitor.dismissGuest();
}

// dismissGuest while the request is still on the wire: the late answer is dropped.
static void dismissWhileOnWire()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const GuestRead read(0x0404, 1);
	CHECK(read.takesSeat(bench.monitor));
	// Dismiss before the answer arrives.
	bench.monitor.dismissGuest();
	CHECK(bench.monitor.guest() == GuestState::Empty);
	// Run until the answer would have arrived; it must not change the guest state.
	bench.run(2000);
	CHECK(bench.monitor.guest() == GuestState::Empty);
	// The poller's counters are unaffected.
	const uint32_t answers = bench.monitor.answers();
	const uint32_t failed = bench.monitor.failures();
	bench.run(5000);
	CHECK(bench.monitor.answers() >= answers);
	CHECK(bench.monitor.failures() >= failed);
}

// A late guest answer does not get mixed up with the next guest.
static void lateGuestAnswerNotMixedUp()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	inverter.set(0x1000, { 0x1111 });
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	// First guest for register 0x1000.
	const GuestRead first(0x1000, 1);
	CHECK(first.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	CHECK(guestValue(bench.monitor, 0) == 0x1111);
	bench.monitor.dismissGuest();
	// Change the register and seat a second guest.
	inverter.set(0x1000, { 0x2222 });
	const GuestRead second(0x1000, 1);
	CHECK(second.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	CHECK(guestValue(bench.monitor, 0) == 0x2222);
	bench.monitor.dismissGuest();
}

// A guest can read 125 registers.
static void guestReads125Registers()
{
	SimulatedInverter inverter = sofar();
	inverter.longest = 125;
	inverter.zeros(0x1000, 125);
	for(int i = 0; i < 125; i++)
		inverter.set(static_cast<uint16_t>(0x1000 + i), { static_cast<uint16_t>(0x1000 + i) });
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	const GuestRead read(0x1000, 125);
	CHECK(read.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Answered);
	for(int i = 0; i < 125; i++)
		CHECK(guestValue(bench.monitor, i) == 0x1000 + i);
	bench.monitor.dismissGuest();
}

// The refusal code from the inverter is passed on to the guest.
static void guestRefusalPassedOn()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(20000);
	CHECK(bench.monitor.link() == Link::Online);
	// Ask for a register the inverter refuses (unknown register with refuseUnknown=true).
	const GuestRead read(0x9999, 1);
	CHECK(read.takesSeat(bench.monitor));
	bench.run(5000);
	CHECK(bench.monitor.guest() == GuestState::Refused);
	CHECK(bench.monitor.guestRefusal() == 2);	// illegal data address
	bench.monitor.dismissGuest();
}

int main()
{
	detectsSofarAndReadsIt();
	onlyEverReads();
	detectsDeye();
	readsDeyePowerBeyond16Bits();
	tellsHowADeyeIsDoing();
	namesDeyeFaults();
	showsHowADeyeIsSet();
	showsHowASofarIsSet();
	anySectionIsWritten();
	everySettingIsSound();
	readsOurOwnDeyeValues();
	paceInWords();
	readsPowerAsOftenAsWanted();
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
	ratedCycles();
	overviewFitsItsBuffer();
	webDocuments();
	calculatedValues();
	historyKeepsADay();
	lineTestKeepsEveryByte();
	findsTheSpeed();
	searchBeginsWithTheSpeedThatWorked();
	startCanWait();
	numbersAndText();
	guestTurnsWithBusyPoller();
	guestDuringLinkLoss();
	dismissWhileOnWire();
	lateGuestAnswerNotMixedUp();
	guestReads125Registers();
	guestRefusalPassedOn();
	guestDismissOnWireThenSeat();
	guestReseatedContinuously();
	dismissBeforeSent();
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
