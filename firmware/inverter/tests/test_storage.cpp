// Runs the storage on a simulated flash chip, with power cuts, and with a broker that comes and goes. Exit code 0 means
// every check passed.
#include "../storage/recorder.h"
#include "../storage/snapshot.h"
#include "simulated_sofar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <memory>
#include <random>

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

struct PowerCut {};

// Behaves like NOR flash: programming only clears bits, erasing takes time, and a power cut leaves things half done
class SimulatedChip final : public FlashChip
{
public:
	explicit SimulatedChip(size_t sectors, uint8_t content = 0xFF) : bytes(sectors * SectorSize, content) {}

	void read(uint32_t address, void* data, size_t length) override
	{
		CHECK(!erasing && address + length <= bytes.size());
		memcpy(data, &bytes[address], length);
	}
	bool program(uint32_t address, const void* data, size_t length) override
	{
		CHECK(!erasing && address + length <= bytes.size());
		programs++;
		CHECK(!weak.count(address / SectorSize));	// looks erased, but was not finished: it may forget
		if(isStuck)
			return true;
		for(size_t i = 0; i < length; i++)
		{
			const uint8_t wanted = static_cast<const uint8_t*>(data)[i];
			if((bytes[address + i] & wanted) != wanted)
				overwrites++;
			if(cutAfter && !--cutAfter)
			{
				bytes[address + i] = static_cast<uint8_t>(bytes[address + i] & (wanted | chance()));	// some bits made it
				throw PowerCut();
			}
			bytes[address + i] &= wanted;
		}
		return true;
	}
	void beginErase(uint32_t address) override
	{
		CHECK(!erasing && address % SectorSize == 0 && address < bytes.size());
		erases++;
		if((cutAfter && !--cutAfter) || (cutAtErase && !--cutAtErase))
		{
			const bool looksErased = chance() % 2;
			for(size_t i = 0; i < SectorSize; i++)
				bytes[address + i] = static_cast<uint8_t>(bytes[address + i] | (looksErased || chance() % 3 ? 0xFF : chance()));
			weak.insert(address / SectorSize);
			throw PowerCut();
		}
		weak.erase(address / SectorSize);
		if(!isStuck)
			std::fill_n(bytes.begin() + address, SectorSize, 0xFF);
		erasing = 2;
	}
	void beginEraseAll() override
	{
		std::fill(bytes.begin(), bytes.end(), 0xFF);
		erasing = 50;
	}
	bool busy() override { return erasing && erasing--; }

	std::vector<uint8_t> bytes;
	std::set<uint32_t> weak;	// sectors whose erasing was cut short
	unsigned cutAfter = 0;	// bytes programmed or sectors erased until the power goes
	unsigned cutAtErase = 0;	// or the erase it goes at
	bool isStuck = false;	// write protected
	int erasing = 0, programs = 0, erases = 0, overwrites = 0;
	std::mt19937 chance{ 1 };
};

static Bytes bodyOf(uint32_t number, size_t length)
{
	std::mt19937 random(number);
	Bytes body(length);
	for(uint8_t& byte : body)
		byte = static_cast<uint8_t>(random());
	return body;
}

// The uptime counts the records, and says what must be in each
static uint32_t checkLog(RecordLog& log, uint32_t last)
{
	Place place = log.begin();
	Record record;
	uint32_t previous = 0, found = 0;
	Bytes body(RecordLog::LongestBody);
	for(; log.find(place, record); place = RecordLog::after(place, record))
	{
		if(!log.readBody(place, record, body.data()))
			continue;	// was being written when the power went
		CHECK(record.uptime > previous && record.uptime <= last + 1);
		CHECK(!memcmp(body.data(), bodyOf(record.uptime, record.length).data(), record.length));
		CHECK(!record.time || record.time == 1800000000 + record.uptime);
		if(previous && record.uptime != previous + 1)	// only the one a power cut hit may be missing
			CHECK(record.uptime == previous + 2);
		previous = record.uptime;
		found++;
	}
	CHECK(previous >= last);
	return found;
}

static bool add(RecordLog& log, uint32_t number, size_t length, bool timed, Place& place)
{
	for(int tries = 0; tries < 20; tries++)
	{
		log.tick();
		if(log.append({ 7, number, timed ? 1800000000 + number : 0, static_cast<uint16_t>(length), 0, false }, bodyOf(number, length).data(), place))
			return true;
	}
	return false;
}

static void ringKeepsTheNewest()
{
	for(const size_t longest : { size_t(10), size_t(500), RecordLog::LongestBody })
	{
		SimulatedChip chip(12, 0x00);	// whatever was on it before
		RecordLog log(chip, 2, 8);
		log.mount();
		Place place;
		std::mt19937 random(3);
		uint32_t number = 0;
		for(; number < 3000; number++)
			CHECK(add(log, number + 1, 1 + random() % longest, number % 2, place));
		const uint32_t found = checkLog(log, number);
		CHECK(found >= 6);
		RecordLog again(chip, 2, 8);
		again.mount();
		CHECK(checkLog(again, number) == found && again.newestBoot() == 7 && again.current() == log.current());
		CHECK(chip.overwrites == 0);
		// Never outside its own sectors
		for(size_t i = 0; i < 2 * FlashChip::SectorSize; i++)
			CHECK(chip.bytes[i] == 0 && chip.bytes[chip.bytes.size() - 1 - i] == 0);
	}
}

// Cuts the power at every byte of a few records, and at random later on
static void powerCuts()
{
	std::mt19937 random(5);
	unsigned cuts = 0;
	for(unsigned start = 1; start <= 1500; start++)
	{
		SimulatedChip chip(4);
		chip.chance.seed(start);
		uint32_t number = 0;
		unsigned next = start;
		for(int life = 0; life < 4; life++)
		{
			chip.erasing = 0;
			chip.cutAfter = next;
			chip.cutAtErase = start % 3 ? 0 : 1 + static_cast<unsigned>(random() % 3);
			next = 1 + static_cast<unsigned>(random() % 9000);
			RecordLog log(chip, 0, 4);
			log.mount();
			if(number)
				checkLog(log, number);
			// A record that was written completely just before the cut is a good one, though nobody was told
			Place place = log.begin();
			Record record;
			Bytes body(RecordLog::LongestBody);
			for(; log.find(place, record); place = RecordLog::after(place, record))
				if(log.readBody(place, record, body.data()))
					number = record.uptime > number ? record.uptime : number;
			try
			{
				for(int i = 0; i < 40; i++)
				{
					CHECK(add(log, number + 1, 1 + random() % 300, false, place));
					number++;
					if(i % 3 == 0)
						log.setTime(place, 1800000000 + number);
					if(i % 5 == 0)
						log.setDelivered(place);
				}
			}
			catch(const PowerCut&) { cuts++; }
		}
		CHECK(chip.overwrites == 0);
	}
	printf("%u power cuts\n", cuts);
	CHECK(cuts > 2500);
}

static void marksSurvive()
{
	SimulatedChip chip(6);
	RecordLog log(chip, 0, 6);
	log.mount();
	Place places[30];
	for(uint32_t i = 0; i < 30; i++)
		CHECK(add(log, i + 1, 400, false, places[i]));
	log.setTime(places[29], 1800000030);
	log.setTime(places[29], 1900000000);	// a time is given once
	log.setDelivered(places[28]);
	const uint32_t finished = places[29].sequence - 1;
	log.setFinished(finished);
	RecordLog again(chip, 0, 6);
	again.mount();
	Place place = places[29];
	Record record;
	CHECK(again.find(place, record) && record.time == 1800000030 && !record.delivered);
	place = places[28];
	CHECK(again.find(place, record) && !record.time && record.delivered);
	place = again.startOf(finished);
	CHECK(again.find(place, record, false) && place.sequence == finished);
	place = again.startOf(finished);
	CHECK(again.find(place, record, true) && place.sequence == finished + 1);
	// Marks for a record that is not there any more change nothing
	for(uint32_t i = 30; i < 100; i++)
		CHECK(add(again, i + 1, 400, false, place));
	const Bytes before = chip.bytes;
	again.setDelivered(places[0]);
	again.setTime(places[0], 5);
	again.setFinished(places[0].sequence);
	CHECK(chip.bytes == before);
}

static void brokenChip()
{
	SimulatedChip chip(6, 0x5A);
	chip.isStuck = true;
	RecordLog log(chip, 0, 6);
	log.mount();
	Place place;
	CHECK(!add(log, 1, 100, false, place) && log.isBroken());
	const int programs = chip.programs, erases = chip.erases;
	add(log, 1, 100, false, place);
	CHECK(chip.programs == programs && chip.erases == erases && erases <= 4);	// it does not try for ever
}

static void snapshotsOfEveryModel()
{
	std::mt19937 random(9);
	size_t longest = 0, longestText = 0;
	for(const Profile* profile : allProfiles())
	{
		static PollPlan plan;
		static SizedRegisterStore<PollPlan::MaxReads, 1536> before, after;
		plan.build(*profile);
		before.clear();
		for(size_t i = 0; i < plan.size(); i++)
		{
			uint16_t values[RegisterRange::MaxCount];
			for(uint16_t& value : values)
				value = static_cast<uint16_t>(random());
			before.save(plan[i].range, values);
		}
		alignas(4) static uint8_t body[RecordLog::LongestBody];
		const size_t length = packSnapshot(*profile, before, body, sizeof(body));
		longest = length > longest ? length : longest;
		if(!strcmp(profile->id(), "sofar-g3"))
			printf("sofar-g3: %zu bytes\n", length);
		CHECK(length > 0 && unpackSnapshot(body, length, after) == profile);
		for(size_t cut = 1; cut < length; cut += 37)
			unpackSnapshot(body, cut, after);	// the sanitizers watch
		CHECK(unpackSnapshot(body, length, after) == profile);
		Details details;
		details.begin(profile);
		details.observe(after);
		const PastState past = { profile, &after, &details, 1800000000, true, 4294967295 };
		for(size_t message = 0; message < pastMessages(past); message++)
		{
			char live[1792], again[1792];
			Text liveText(live, sizeof(live)), text(again, sizeof(again));
			writePast(past, message, text);
			PastState same = past;
			same.registers = &before;
			writePast(same, message, liveText);
			CHECK(text.fits() && !strcmp(live, again));
			longestText = text.length() > longestText ? text.length() : longestText;
			if(getenv("SHOW_JSON"))
				printf("PAST %s\n", again);
		}
	}
	printf("longest snapshot %zu bytes, longest message %zu\n", longest, longestText);
	CHECK(longest <= RecordLog::LongestBody && packSnapshot(*allProfiles()[0], SizedRegisterStore<1, 1>(), nullptr, 0) == 0);
}

// A logger with its inverter, its chip and a broker. The broker counts what it really got.
struct House
{
	struct Life	// from one start to the next
	{
		Life(SimulatedInverter& inverter, SimulatedChip& chip) : monitor(inverter, detectableProfiles()), recorder(chip)
		{
			monitor.start(0);
			recorder.begin();
		}
		Monitor monitor;
		History history;
		Recorder recorder;
		uint32_t uptime = 0;
	};

	SimulatedInverter inverter = sofar();
	SimulatedChip chip{ 2048 };
	std::unique_ptr<Life> life;
	uint32_t clock = 1800000000;
	bool ntp = true, wanted = true;
	bool brokerUp = true;		// really
	bool connected = false;		// what the logger thinks: it notices with a delay
	int noticeAfter = 0;
	uint32_t connections = 0, errors = 0;
	uint32_t slow = 0;			// seconds until the broker confirms a message
	struct Unconfirmed { uint32_t at; bool arrived; };
	std::deque<Unconfirmed> unconfirmed;
	std::map<uint32_t, std::map<std::string, std::string>> past;	// by timestamp and topic
	std::vector<std::string> withoutTime;
	std::vector<uint32_t> liveAt;	// when live values arrived
	std::map<uint32_t, std::string> truth;	// what the state was then, second by second
	int received = 0, lostSilently = 0;

	void start() { life.reset(new Life(inverter, chip)); connected = false; unconfirmed.clear(); chip.erasing = 0; }

	bool publish()	// true when it arrived
	{
		if(!brokerUp || slow)
			unconfirmed.push_back({ life->uptime, brokerUp });
		lostSilently += !brokerUp;
		return brokerUp;
	}
	static uint32_t number(const std::string& text, const char* key)
	{
		const size_t at = text.find(key);
		return at == std::string::npos ? 0 : static_cast<uint32_t>(strtoul(text.c_str() + at + strlen(key), nullptr, 10));
	}

	void run(uint32_t seconds)
	{
		for(uint32_t s = 0; s < seconds; s++)
		{
			Life& now = *life;
			now.uptime++;
			clock++;
			inverter.set(0x0604, { static_cast<uint16_t>(5000 + clock % 200) });	// so that every moment is another one
			for(int i = 0; i < 10; i++)
				now.monitor.tick(now.uptime * 1000 + static_cast<uint32_t>(i) * 100);
			if(brokerUp && !connected && now.uptime > 5) { connected = true; connections++; unconfirmed.clear(); }
			while(!unconfirmed.empty() && unconfirmed.front().arrived && now.uptime - unconfirmed.front().at >= slow)
				unconfirmed.pop_front();
			while(!unconfirmed.empty() && !unconfirmed.front().arrived && now.uptime - unconfirmed.front().at >= 35) { errors++; unconfirmed.pop_front(); }
			if(!brokerUp && connected && noticeAfter-- <= 0) { connected = false; unconfirmed.clear(); }

			const Surroundings around = { now.uptime * 1000, now.uptime, ntp && now.uptime > 20 ? clock : 0, wanted, connected, connections, errors, unconfirmed.empty() };
			if(now.monitor.profile())
			{
				const Readings readings(*now.monitor.profile(), now.monitor.registers());
				now.history.sample(&readings, around.now);
			}
			else
				now.history.sample(nullptr, around.now);
			char buffer[1792];
			if(now.monitor.link() == Link::Online)
			{
				Text state(buffer, sizeof(buffer));
				writeState(now.monitor, state);
				truth[clock] = buffer;
				if(connected && now.uptime % 10 == 0 && publish())
					liveAt.push_back(clock);
			}
			now.recorder.everySecond(now.monitor, now.history, around);
			for(int i = 0; i < 4 && connected; i++)
			{
				char topicBuffer[32];
				Text topic(topicBuffer, sizeof(topicBuffer)), text(buffer, sizeof(buffer));
				if(!now.recorder.nextMessage(around, topic, text))
					continue;
				now.recorder.messageSent();
				if(!publish())
					continue;
				received++;
				const std::string document = buffer;
				const uint32_t time = number(document, "\"timestamp\":");
				CHECK(document.find("\"age_s\":") == std::string::npos || !time || time + number(document, "\"age_s\":") == clock);
				if(time)
					past[time][topicBuffer] = document;
				else
					withoutTime.push_back(document);
			}
		}
	}

	// Nowhere between two times is there a gap longer than `most` seconds in what the broker got, live or later
	void checkNoGap(uint32_t from, uint32_t to, uint32_t most)
	{
		std::set<uint32_t> times(liveAt.begin(), liveAt.end());
		for(const auto& entry : past)
			times.insert(entry.first);
		uint32_t previous = from;
		for(const uint32_t time : times)
		{
			if(time < from || time > to)
				continue;
			if(time - previous > most)
				printf("gap of %u s, %u s after the start\n", time - previous, previous - from);
			CHECK(time - previous <= most);
			previous = time;
		}
		CHECK(to - previous <= most);
	}
	// What arrived late is exactly what was live then
	void checkTruth()
	{
		for(const auto& entry : past)
		{
			const auto found = entry.second.find("inverter/history");
			CHECK(found != entry.second.end() && truth.count(entry.first) == 1 && entry.second.size() > 2);
			if(found == entry.second.end() || !truth.count(entry.first))
				continue;
			const std::string values = found->second.substr(found->second.find("\"online\""));
			CHECK(values == truth[entry.first].substr(1));
		}
	}
};

static void brokerGoesAway()
{
	House house;
	house.start();
	house.run(3600);
	CHECK(house.life->recorder.state() == Recorder::State::Working);
	CHECK(house.received == 0 && !house.life->recorder.isBehind());	// all was live
	// Gone without a word: the logger believes for a while that all is well
	house.brokerUp = false;
	house.noticeAfter = 80;
	const uint32_t gone = house.clock;
	house.run(5 * 3600);
	CHECK(house.lostSilently > 0 && house.life->recorder.isBehind());
	house.brokerUp = true;
	const uint32_t back = house.clock;
	house.run(3600);
	CHECK(!house.life->recorder.isBehind() && house.past.size() >= 295 && house.past.size() < 320);
	house.checkNoGap(gone - 600, back + 600, 310);
	house.checkTruth();
	// Everything once
	size_t messages = 0;
	for(const auto& entry : house.past)
		messages += entry.second.size();
	CHECK(house.received == static_cast<int>(messages));
	const size_t before = house.past.size();
	house.run(7200);
	house.start();
	house.run(3600);
	CHECK(house.past.size() <= before + 1);	// not again after a restart, except what was not confirmed yet
}

// The worst case: values are lost for a while although the connection looks fine
static void brokerDiesUnnoticed()
{
	for(uint32_t after = 0; after < 300; after += 75)
	{
		House house;
		house.start();
		house.run(1800 + after);
		house.brokerUp = false;
		house.noticeAfter = 700;
		const uint32_t gone = house.clock;
		house.run(2000);
		house.brokerUp = true;
		house.run(1800);
		CHECK(!house.life->recorder.isBehind());
		house.checkNoGap(gone, house.clock, 310);
		house.checkTruth();
	}
}

// A broker that never has confirmed everything, because there is always something new on the way
static void slowBroker()
{
	House house;
	house.start();
	house.slow = 15;
	house.run(1800);
	house.brokerUp = false;
	const uint32_t gone = house.clock;
	house.run(3 * 3600);
	house.brokerUp = true;
	const uint32_t back = house.clock;
	house.run(3 * 3600);
	CHECK(!house.life->recorder.isBehind());
	house.checkNoGap(gone, back + 600, 310);
	house.checkTruth();
	CHECK(house.past.size() < 200);
}

// The connection breaks again and again, sooner than any waiting time is over. What was confirmed stays confirmed.
static void shortConnections()
{
	House house;
	house.start();
	house.run(1800);
	house.brokerUp = false;
	const uint32_t gone = house.clock;
	house.run(4 * 3600);
	const uint32_t back = house.clock;
	for(int i = 0; i < 60; i++)
	{
		house.brokerUp = true;
		house.run(40);
		house.brokerUp = false;
		house.noticeAfter = 0;
		house.run(5);
	}
	CHECK(house.past.size() > 230);
	size_t messages = 0;
	for(const auto& entry : house.past)
		messages += entry.second.size();
	CHECK(house.received < static_cast<int>(messages + messages / 5));	// little comes twice
	house.brokerUp = true;
	house.run(900);
	CHECK(!house.life->recorder.isBehind());
	house.checkNoGap(gone, back, 310);
	house.checkTruth();
}

// Messages that the broker did not confirm, on a connection that stays. Only those are repeated, not everything.
static void errorsWhileCatchingUp()
{
	House house;
	house.start();
	house.run(1800);
	house.brokerUp = false;
	const uint32_t gone = house.clock;
	house.run(4 * 3600);
	house.brokerUp = true;
	const uint32_t back = house.clock;
	for(int i = 0; i < 30; i++)
	{
		house.run(40);
		house.errors++;
	}
	house.run(600);
	CHECK(!house.life->recorder.isBehind());
	size_t messages = 0;
	for(const auto& entry : house.past)
		messages += entry.second.size();
	CHECK(house.received < static_cast<int>(messages + messages / 3));
	house.checkNoGap(gone, back, 310);
	house.checkTruth();
}

static void chipStaysBusy()
{
	House house;
	house.start();
	house.run(600);
	house.chip.erasing = 1000000;
	house.run(400);
	CHECK(house.life->recorder.state() == Recorder::State::Working);
	house.run(300);
	CHECK(house.life->recorder.state() == Recorder::State::Failed && house.life->monitor.link() == Link::Online);
}

static void damagedSnapshot()
{
	House house;
	house.brokerUp = false;
	house.start();
	house.run(1800);
	// One bad bit in the values of one of them, somewhere in the middle of the first sector
	house.chip.bytes[Recorder::StepSectors * FlashChip::SectorSize + FlashChip::SectorSize + 1500] ^= 1;
	house.brokerUp = true;
	house.run(900);
	CHECK(!house.life->recorder.isBehind() && house.past.size() >= 27);
	house.checkTruth();
}

static void restartWhileTheBrokerIsAway()
{
	House house;
	house.start();
	house.run(1800);
	house.brokerUp = false;
	const uint32_t gone = house.clock;
	house.run(3600);
	house.start();	// power cut
	house.run(3600);
	house.brokerUp = true;
	house.run(120);
	house.start();	// and again while it is being sent
	house.run(3000);
	CHECK(!house.life->recorder.isBehind());
	house.checkNoGap(gone, house.clock, 310);
	house.checkTruth();
}

static void timeComesLate()
{
	House house;
	house.ntp = house.brokerUp = false;	// the whole network is away
	house.start();
	house.run(3600);
	house.ntp = true;
	house.run(120);
	house.start();	// the times were added on the chip
	house.brokerUp = true;
	house.run(1800);
	CHECK(house.withoutTime.empty() && house.past.size() > 50);
	house.checkTruth();
	// Without any time, the age says when it was
	House never;
	never.ntp = never.brokerUp = false;
	never.start();
	never.run(1800);
	never.brokerUp = true;
	never.run(1200);
	CHECK(never.past.empty() && never.withoutTime.size() > 25 && never.withoutTime[0].find("\"age_s\":") != std::string::npos);
	// And after a restart nobody knows: it is sent, and does not pretend
	never.brokerUp = false;
	never.run(600);
	never.start();
	never.withoutTime.clear();
	never.brokerUp = true;
	never.run(1200);
	CHECK(!never.withoutTime.empty() && never.withoutTime[0].find("\"age_s\":") == std::string::npos);
}

static void withoutMqtt()
{
	House house;
	house.wanted = house.brokerUp = false;
	house.start();
	house.run(3 * 3600);
	house.wanted = house.brokerUp = true;	// a broker is set later: it does not get a flood
	house.run(1800);
	CHECK(house.received == 0);
}

static std::string chart(const History& history)
{
	static char buffer[4096];
	Text text(buffer, sizeof(buffer));
	writeHistory(history, History::Series::Battery, history.begin(), history.begin(), history.end(), text);
	return buffer;
}

static void chartSurvivesARestart()
{
	House house;
	house.start();
	house.run(6 * 3600);
	const std::string before = chart(house.life->history);
	const uint32_t steps = house.life->history.end();
	CHECK(steps >= 71);
	house.start();
	house.run(10);
	CHECK(house.life->history.end() == 0);
	house.run(60);
	const uint32_t after = house.life->history.end();
	if(after + 1 < steps || after > steps + 1)
		printf("%u steps before, %u after\n", steps, after);
	CHECK(after + 1 >= steps && after <= steps + 1);
	CHECK(chart(house.life->history).find(before.substr(0, before.size() / 2)) != std::string::npos);
	// An hour without power is an empty hour, and new steps follow
	house.clock += 3600;
	house.start();
	house.run(700);
	CHECK(house.life->history.end() >= after + 12 && house.life->history.end() <= after + 16);
	CHECK(chart(house.life->history).find(",null,null,null,null,null,null,null,null,null,null") != std::string::npos);
	// After two days nothing of it belongs on the chart
	house.clock += 48 * 3600;
	house.start();
	house.run(700);
	CHECK(house.life->history.end() == 2);
	// And a full day stays a full day
	house.run(26 * 3600);
	house.start();
	house.run(100);
	CHECK(house.life->history.end() == History::Steps || house.life->history.end() == History::Steps - 1);
}

static void forgetsWhenAsked()
{
	House house;
	house.brokerUp = false;
	house.start();
	house.run(3600);
	house.life->recorder.clear();
	CHECK(house.life->recorder.state() == Recorder::State::Clearing);
	for(const uint8_t byte : house.chip.bytes)
		if(byte != 0xFF) { CHECK(false); break; }
	house.run(60);
	CHECK(house.life->recorder.state() == Recorder::State::Working);
	house.brokerUp = true;
	const uint32_t back = house.clock;
	house.run(900);
	CHECK(house.past.empty() || house.past.begin()->first > back - 120);
	House broken;
	broken.chip.isStuck = true;
	std::fill(broken.chip.bytes.begin(), broken.chip.bytes.end(), 0x11);
	broken.start();
	broken.run(300);
	CHECK(broken.life->recorder.state() == Recorder::State::Failed);
}

// Months of outages and power cuts at any moment. What was on the chip before a cut reaches the broker.
static void roughLife(unsigned seed)
{
	std::mt19937 random(seed);
	House house;
	house.start();
	const uint32_t began = house.clock;
	for(int i = 0; i < 40; i++)
	{
		house.brokerUp = random() % 3 != 0;
		house.noticeAfter = static_cast<int>(random() % 90);
		if(random() % 3 == 0)
			house.chip.cutAfter = 1 + static_cast<unsigned>(random() % 40000);
		try { house.run(600 + static_cast<uint32_t>(random() % 5000)); }
		catch(const PowerCut&) { house.start(); }
		house.chip.cutAfter = 0;
		if(random() % 6 == 0)
			house.start();
	}
	house.brokerUp = true;
	house.run(3 * 3600);
	CHECK(!house.life->recorder.isBehind() && house.chip.overwrites == 0);
	house.checkNoGap(began, house.clock, 420);	// and a start takes a minute until everything was read
	house.checkTruth();
}

int main(int argc, char** argv)
{
	const std::string part = argc > 1 ? argv[1] : "";
	if(part != "life")
	{
		ringKeepsTheNewest();
		marksSurvive();
		brokenChip();
		snapshotsOfEveryModel();
		powerCuts();
	}
	if(part != "log")
	{
		brokerGoesAway();
		brokerDiesUnnoticed();
		slowBroker();
		shortConnections();
		errorsWhileCatchingUp();
		chipStaysBusy();
		damagedSnapshot();
		restartWhileTheBrokerIsAway();
		timeComesLate();
		withoutMqtt();
		chartSurvivesARestart();
		forgetsWhenAsked();
		for(unsigned seed = 1; seed <= 6; seed++)
			roughLife(seed);
	}
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
