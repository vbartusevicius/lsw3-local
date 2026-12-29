// What other programs send through the logger: which requests are passed on, how, and who may. Exit code 0 means every check
// passed.
#include "../web.h"
#include "simulated_modbus.h"

#include <stdio.h>

using namespace inverter;

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

using Bytes = std::vector<uint8_t>;

constexpr IpAddress HomeAssistant = 0xC0A80105, Other = 0xC0A80106;	// 192.168.1.5 and .6

static uint8_t high(int value) { return static_cast<uint8_t>(value >> 8); }
static uint8_t low(int value) { return static_cast<uint8_t>(value); }
static Bytes head(uint8_t function, int a, int b) { return { function, high(a), low(a), high(b), low(b) }; }
static Bytes writing(int start, const std::vector<int>& values)
{
	Bytes pdu = head(16, start, static_cast<int>(values.size()));
	pdu.push_back(static_cast<uint8_t>(2 * values.size()));
	for(const int value : values)
	{
		pdu.push_back(high(value));
		pdu.push_back(low(value));
	}
	return pdu;
}
static Bytes readingAndWriting(int start, int count, int writeStart, const std::vector<int>& values)
{
	const Bytes write = writing(writeStart, values);
	Bytes pdu = head(23, start, count);
	pdu.insert(pdu.end(), write.begin() + 1, write.end());
	return pdu;
}

struct Switchable : SimulatedModbus
{
	bool on = true;
	bool isOn() const override { return on; }
};

struct Bench
{
	explicit Bench(GuestAccess::Mode mode, IpAddress writer = 0) : monitor(inverter, detectableProfiles())
	{
		inverter.beSofar();
		monitor.start(now);
		GuestAccess access;
		access.mode = mode;
		access.writer = writer;
		monitor.allowGuests(access);
		run(20000);
		CHECK(monitor.link() == Link::Online);
	}
	void run(Millis time)
	{
		for(const Millis from = now; now - from < time; now += 25)
			monitor.tick(now);
	}
	Seat seat(const Bytes& pdu, uint8_t unit = 1, IpAddress from = HomeAssistant)
	{
		return monitor.seatGuest({ { unit }, pdu.data(), pdu.size(), from });
	}
	// What the guest gets: the answer, an exception as the inverter sent it, or nothing
	Bytes ask(const Bytes& pdu, uint8_t unit = 1, IpAddress from = HomeAssistant)
	{
		CHECK(seat(pdu, unit, from) == Seat::Taken);
		run(3000);
		Bytes answer;
		if(monitor.guest() == GuestState::Answered)
			answer.assign(monitor.guestAnswer(), monitor.guestAnswer() + monitor.guestAnswerLength());
		if(monitor.guest() == GuestState::Refused)
			answer = { static_cast<uint8_t>(pdu[0] | 0x80), monitor.guestRefusal() };
		monitor.dismissGuest();
		return answer;
	}
	int timesSent(const Bytes& pdu, uint8_t unit = 1) const
	{
		Bytes frame = { unit };
		frame.insert(frame.end(), pdu.begin(), pdu.end());
		frame = SimulatedModbus::withCrc(frame);
		int found = 0;
		for(const Bytes& request : inverter.requests)
			found += request == frame;
		return found;
	}
	std::string overview() const
	{
		char buffer[3072];
		Text text(buffer, sizeof(buffer));
		writeOverview(monitor, { "", "", "", 0, 0, 0, 0, 0, "", false, 0, "" }, now, text);
		CHECK(text.fits());
		return buffer;
	}
	bool shows(const char* part) const { return overview().find(part) != std::string::npos; }

	Switchable inverter;
	Millis now = 0xFFFFFFFF - 30000;	// the clock starts over during most tests
	Monitor monitor;
};

static PduFault judge(const Bytes& pdu) { return judgePdu(pdu.data(), pdu.size()); }

// One good request of every function
static std::vector<Bytes> oneOfEach()
{
	return { head(1, 10, 9), head(2, 10, 1), head(3, 0x1000, 3), head(4, 0x1000, 125), head(5, 10, 0xFF00), head(6, 0x1000, 0x1234),
		{ 15, 0, 10, 0, 9, 2, 0xFF, 1 }, writing(0x1000, { 1, 2, 3 }), { 22, 0x10, 0, 0xFF, 0, 0, 0x55 },
		readingAndWriting(0x1000, 3, 0x1002, { 7 }) };
}

static void onlyWholeRequestsAreGood()
{
	for(const Bytes& good : oneOfEach())
	{
		CHECK(judge(good) == PduFault::None && changesInverter(good[0]) == (good[0] > 4));
		for(size_t length = 1; length < good.size(); length++)
			CHECK(judge(Bytes(good.begin(), good.begin() + static_cast<long>(length))) == PduFault::BadCount);
		Bytes longer = good;
		longer.push_back(0);
		CHECK(judge(longer) == PduFault::BadCount);
	}
	CHECK(judgePdu(nullptr, 0) == PduFault::UnknownFunction);
	int known = 0;
	for(int function = 0; function < 256; function++)
		known += judge(head(static_cast<uint8_t>(function), 0, 1)) != PduFault::UnknownFunction;
	CHECK(known == 10);
}

static void countsHaveLimits()
{
	const auto good = [](const Bytes& pdu) { return judge(pdu) == PduFault::None; };
	const auto values = [](int count) { return std::vector<int>(static_cast<size_t>(count), 5); };
	const auto coils = [](int count) { Bytes pdu = head(15, 0, count); pdu.push_back(low((count + 7) / 8)); pdu.resize(6u + static_cast<size_t>(count + 7) / 8); return pdu; };
	CHECK(!good(head(3, 0, 0)) && good(head(3, 0, 125)) && !good(head(3, 0, 126)) && !good(head(4, 0, 0xFFFF)));
	CHECK(!good(head(1, 0, 0)) && good(head(1, 0, 2000)) && !good(head(2, 0, 2001)));
	CHECK(good(head(3, 0xFFFF, 1)) && !good(head(3, 0xFFFF, 2)) && good(head(6, 0xFFFF, 0xFFFF)));
	CHECK(!good(writing(0, {})) && good(writing(0, values(123))) && !good(writing(0, values(124))));
	CHECK(good(writing(0xFFFE, values(2))) && !good(writing(0xFFFE, values(3))));
	CHECK(!good(coils(0)) && good(coils(1)) && good(coils(1968)) && !good(coils(1969)));
	CHECK(good(readingAndWriting(0, 125, 0, values(121))) && !good(readingAndWriting(0, 126, 0, values(1))));
	CHECK(!good(readingAndWriting(0, 1, 0, values(122))) && !good(readingAndWriting(0, 1, 0xFFFF, values(2))));
	Bytes lying = writing(0, values(4));
	lying[5] = 6;	// says fewer bytes than it has registers
	CHECK(!good(lying));
}

static void everyFunctionIsPassedOnUnchanged()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	const std::vector<Bytes> answers = { { 1, 2, 0, 0 }, { 2, 1, 0 }, { 3, 6, 0, 0, 0, 0, 0, 0 }, {}, head(5, 10, 0xFF00), head(6, 0x1000, 0x1234),
		head(15, 10, 9), head(16, 0x1000, 3), { 22, 0x10, 0, 0xFF, 0, 0, 0x55 }, { 23, 6, 0, 0x55, 0, 2, 0, 7 } };
	size_t i = 0;
	for(const Bytes& pdu : oneOfEach())
	{
		const Bytes answer = bench.ask(pdu);
		CHECK(bench.timesSent(pdu) == 1);
		CHECK(pdu[0] == 4 ? answer.size() == 252 : answer == answers[i]);
		i++;
	}
	CHECK(bench.inverter.get(0x1000) == 0x55 && bench.inverter.get(0x1002) == 7 && bench.inverter.coils[18]);
	CHECK(bench.ask(head(1, 10, 9)) == Bytes({ 1, 2, 0xFF, 1 }));
	// Every register, also those this firmware uses itself, and the longest write there is
	std::vector<int> most;
	for(int value = 0; value < 123; value++)
		most.push_back(value * 517);
	CHECK(bench.ask(writing(0xFF00, most)) == head(16, 0xFF00, 123) && bench.inverter.get(0xFF7A) == 122 * 517 % 0x10000);
	CHECK(bench.ask(writing(0x1023, { 1, 30 })) == head(16, 0x1023, 2) && bench.inverter.get(0x1024) == 30);
	CHECK(bench.monitor.guestWrites().total() == 8 && bench.monitor.guestReads() == 5);
	// The logger's own reading went on all the time
	CHECK(bench.monitor.failures() == 0 && bench.monitor.link() == Link::Online && bench.monitor.writes() == 0);
}

static void refusalsArePassedOn()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	bench.inverter.longest = 60;
	CHECK(bench.ask(readingAndWriting(0, 61, 0x1000, { 1 })) == Bytes({ 0x97, 2 }));
	CHECK(bench.monitor.lastGuestWrite().result == WriteState::Refused && bench.shows("\"result\":\"refused\"}"));
}

static void unitsZeroAndLastMeanTheInverter()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	for(const uint8_t unit : { uint8_t(0), uint8_t(255) })
		CHECK(bench.ask(head(6, 0x1000, unit), unit) == head(6, 0x1000, unit) && bench.timesSent(head(6, 0x1000, unit), 1) == 1);
	// A write for everybody on the line never gets out as such
	for(const Bytes& request : bench.inverter.requests)
		CHECK(request[0] == 1);
	bench.ask(head(6, 0x1000, 9), 7);
	CHECK(bench.timesSent(head(6, 0x1000, 9), 7) == 1);
}

static void aWriteIsSentOnce()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	bench.inverter.loseReplies = 1;
	const Bytes write = writing(0x1187, { 0, 0, 0, 500, 0, 500 });
	CHECK(bench.ask(write).empty());
	bench.run(60000);
	CHECK(bench.timesSent(write) == 1 && bench.monitor.lastGuestWrite().result == WriteState::Unconfirmed);
	CHECK(bench.shows("\"result\":\"unconfirmed\"}") && bench.monitor.link() == Link::Online);
}

static void onlyWhatTheOwnerAllows()
{
	const auto count = [](Bench& bench, Seat expected, IpAddress from)
	{
		for(const Bytes& pdu : oneOfEach())
		{
			const Seat seat = bench.seat(pdu, 1, from);
			CHECK(seat == (changesInverter(pdu[0]) ? expected : Seat::Taken));
			bench.monitor.dismissGuest();
		}
	};
	Bench readOnly(GuestAccess::Mode::ReadOnly), one(GuestAccess::Mode::ReadWrite, HomeAssistant), off(GuestAccess::Mode::Off);
	count(readOnly, Seat::Forbidden, HomeAssistant);
	count(one, Seat::Forbidden, Other);
	count(one, Seat::Taken, HomeAssistant);
	for(const Bytes& pdu : oneOfEach())
		CHECK(off.seat(pdu) == Seat::Forbidden);
	// Not only at the start: forbidden is said also while the inverter sleeps
	readOnly.inverter.on = false;
	readOnly.run(60000);
	CHECK(readOnly.monitor.link() != Link::Online);
	CHECK(readOnly.seat(head(6, 0, 0)) == Seat::Forbidden && readOnly.seat(head(3, 0, 1)) == Seat::Busy);
	readOnly.run(60000);
	CHECK(readOnly.monitor.guestWrites().total() == 0 && one.monitor.guestWrites().total() == 0);
	SimulatedModbus port;
	CHECK(!Monitor(port, detectableProfiles()).guestAccess().mayWrite(HomeAssistant));	// before anybody set anything
}

static void turningOffTakesBackAnUnsentWrite()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	const Bytes write = head(6, 0x1000, 1);
	CHECK(bench.seat(write) == Seat::Taken);
	bench.monitor.allowGuests(GuestAccess());
	CHECK(bench.monitor.guest() == GuestState::Failed);
	bench.run(10000);
	CHECK(bench.timesSent(write) == 0 && bench.monitor.guestWrites().total() == 0);
	bench.monitor.dismissGuest();
	CHECK(!bench.ask(head(3, 0x1000, 1)).empty());
}

// The client is gone, but the inverter got its write
static void aGuestThatLeavesIsStillRecorded()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	CHECK(bench.seat(head(6, 0x1110, 0)) == Seat::Taken);
	while(!bench.monitor.guestWrites().total())
		bench.run(25);
	CHECK(bench.monitor.lastGuestWrite().result == WriteState::Waiting && bench.monitor.takeovers() == 1);
	bench.monitor.dismissGuest();
	bench.run(2000);
	CHECK(bench.monitor.lastGuestWrite().result == WriteState::Confirmed && bench.monitor.takeovers() == 1);
	CHECK(bench.monitor.guest() == GuestState::Empty);
}

static void writesAreShown()
{
	Bench bench(GuestAccess::Mode::ReadWrite, HomeAssistant);
	CHECK(bench.shows("\"access\":\"write 192.168.1.5\"") && !bench.shows("\"outside\""));
	bench.ask(writing(0x1023, { 1, 30 }));
	bench.run(57000);
	const Millis age = bench.now - bench.monitor.lastGuestWrite().at;
	CHECK(age > 57000 && age <= 60000 && bench.shows(("\"age_s\":" + std::to_string(age / 1000) + ",").c_str()));
	CHECK(bench.shows("\"outside\":{\"writes\":1,\"writes_hour\":1,\"age_s\""));
	CHECK(bench.shows("\"function\":16,\"start\":4131,\"count\":2,\"from\":\"192.168.1.5\",\"result\":\"confirmed\"}"));
	for(int i = 0; i < 30; i++)	// none is held back
		CHECK(!bench.ask(head(6, 0x1000, i)).empty());
	CHECK(bench.shows("\"writes\":31,\"writes_hour\":20,"));
	bench.run(3600000);
	CHECK(bench.shows("\"writes\":31,\"writes_hour\":0,"));
	Bench readOnly(GuestAccess::Mode::ReadOnly);
	CHECK(readOnly.shows("\"access\":\"read\""));
}

static void whatWasWrittenIsReadAgain()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	uint16_t mode = 0;
	CHECK(bench.monitor.registers().get(holding(0x1110), mode) && mode == 3);
	CHECK(bench.seat(writing(0x1110, { 0 })) == Seat::Taken);
	bench.run(1500);	// its turn would only come every 30 seconds
	CHECK(bench.monitor.registers().get(holding(0x1110), mode) && mode == 0);
}

static void onlySomeWritesTakeTheBatteryOver()
{
	const auto takesOver = [](const Bytes& pdu, uint8_t unit = 1)
	{
		Bench bench(GuestAccess::Mode::ReadWrite);
		bench.ask(pdu, unit);
		return bench.monitor.takeovers() == 1;
	};
	CHECK(takesOver(writing(0x1110, { 0 })) && takesOver(writing(0x1187, { 0, 0, 0, 0, 0, 0 })) && takesOver(head(6, 0x118C, 1)));
	CHECK(takesOver(writing(0x1100, std::vector<int>(20, 0))) && takesOver({ 22, 0x11, 0x10, 0, 0, 0, 1 }));
	CHECK(takesOver(readingAndWriting(0, 1, 0x1188, { 1 })));
	CHECK(!takesOver(writing(0x1184, { 0, 0 })) && !takesOver(writing(0x118D, { 0 })) && !takesOver(writing(0x1111, { 0 })));
	CHECK(!takesOver(head(3, 0x1110, 1)) && !takesOver(head(5, 0x1110, 0xFF00)) && !takesOver(readingAndWriting(0x1110, 1, 0, { 1 })));
	CHECK(!takesOver(writing(0x1110, { 0 }), 2));	// another device
}

static void changesAreRemembered()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	const Monitor& monitor = bench.monitor;
	CHECK(!monitor.changedByGuest(0, 0, 0xFFFF));
	bench.ask(writing(0x1023, { 1, 30 }));
	bench.ask(writing(0x1110, { 0 }), 2);	// another device
	bench.ask(head(5, 0x1110, 0xFF00));		// not a register
	CHECK(monitor.guestChanges() == 1 && monitor.changedByGuest(0, 0x1024, 1) && monitor.changedByGuest(0, 0x1000, 0x24));
	CHECK(!monitor.changedByGuest(0, 0x1025, 5) && !monitor.changedByGuest(0, 0x1000, 0x23) && !monitor.changedByGuest(1, 0x1023, 2));
	for(int i = 0; i < 7; i++)
		bench.ask(head(6, 0x2000, i));
	CHECK(!monitor.changedByGuest(0, 0x3000, 1) && monitor.changedByGuest(0, 0x1023, 1));
	bench.ask(head(6, 0x2000, 0));
	CHECK(monitor.changedByGuest(0, 0x3000, 1) && !monitor.changedByGuest(1, 0x3000, 1));	// too many to know
}

// The old value must not be taken for the present one, not even for a moment
static void whatIsBeingWrittenIsUnknown()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	uint16_t mode;
	CHECK(bench.monitor.registers().get(holding(0x1110), mode) && bench.seat(writing(0x1110, { 0 })) == Seat::Taken);
	while(!bench.monitor.guestChanges())
	{
		CHECK(bench.monitor.registers().get(holding(0x1110), mode) && mode == 3);
		bench.run(25);
	}
	CHECK(!bench.monitor.registers().get(holding(0x1110), mode));
	bench.run(1500);
	CHECK(bench.monitor.registers().get(holding(0x1110), mode) && mode == 0);
}

static void busyIsNotForEver()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	uint16_t mode;
	bench.ask(writing(0x1110, { 0 }));
	bench.inverter.busyAddress = 0x1110;
	bench.run(5 * 60000);
	CHECK(!bench.monitor.registers().get(holding(0x1110), mode) && bench.monitor.link() == Link::Online);
	bench.inverter.busyAddress = -1;
	bench.run(35000);
	CHECK(bench.monitor.registers().get(holding(0x1110), mode) && mode == 0);
}

static void waitsForALateAnswer()
{
	Bench bench(GuestAccess::Mode::ReadWrite);
	bench.inverter.loseReplies = 1;
	CHECK(bench.seat(head(6, 0x1000, 1)) == Seat::Taken);
	while(bench.monitor.guest() == GuestState::Waiting)
		bench.run(25);
	const size_t before = bench.inverter.requests.size();
	bench.run(Monitor::LateAnswerPause - 50);
	CHECK(bench.inverter.requests.size() == before);
	bench.run(500);
	CHECK(bench.inverter.requests.size() > before);
}

static void lessAccessIsNoticed()
{
	const auto access = [](const char* text) { GuestAccess found; CHECK(parseAccess(text, found)); return found; };
	const auto less = [&](const char* now, const char* before) { return access(now).takesAwayFrom(access(before)); };
	CHECK(less("off", "read") && less("read", "write") && less("write 1.2.3.4", "write") && less("write 1.2.3.4", "write 1.2.3.5"));
	CHECK(!less("read", "off") && !less("write", "read") && !less("write", "write 1.2.3.4") && !less("write", "write"));
	CHECK(!less("write 1.2.3.4", "write 1.2.3.4") && !less("read", "read"));
}

static void accessInWords()
{
	const auto words = [](const char* text)
	{
		GuestAccess access;
		access.writer = Other;
		char buffer[32];
		Text out(buffer, sizeof(buffer));
		if(!parseAccess(text, access))
			return std::string(access.writer == Other ? "wrong" : "changed");
		writeAccess(access, out);
		return std::string(buffer);
	};
	for(const char* same : { "off", "read", "write", "write 192.168.1.5", "write 1.0.0.0", "write 255.255.255.255" })
		CHECK(words(same) == same);
	CHECK(words("0") == "off" && words("1") == "read");
	for(const char* wrong : { "", "2", "on", "Read", "write ", "writes", "write  1.2.3.4", "write 0.0.0.0", "write 1.2.3", "write 1.2.3.4.5",
			"write 1.2.3.256", "write 1.2.3.04", "write 1.2.3.-4", "write 1.2.3.4 ", "write 1.2.3.4444", "write .1.2.3", "read 1.2.3.4", "off " })
		CHECK(words(wrong) == "wrong");
}

static void storedAccessIsStrict()
{
	for(const char* text : { "off", "read", "write", "write 192.168.1.5", "write 255.255.255.255" })
	{
		GuestAccess access, found;
		CHECK(parseAccess(text, access));
		char line[LongestLine];
		Text out(line, sizeof(line));
		writeAccessLine(access, out);
		CHECK(out.fits() && parseAccessLine(line, found) && found.mode == access.mode && found.writer == access.writer);
		const std::string good(line);
		for(size_t i = 0; i < good.size(); i++)
		{
			std::string other = good;
			other[i] = static_cast<char>(other[i] ^ 1);
			found.mode = GuestAccess::Mode::ReadWrite;
			CHECK(!parseAccessLine(other.c_str(), found) && found.mode == GuestAccess::Mode::ReadOnly);
			CHECK(!parseAccessLine(good.substr(0, i).c_str(), found));
		}
	}
	GuestAccess found;
	CHECK(!parseAccessLine((std::string(300, 'x') + " 12").c_str(), found) && !parseAccessLine(" ", found) && !parseAccessLine("1  ", found));
}

int main()
{
	onlyWholeRequestsAreGood();
	countsHaveLimits();
	everyFunctionIsPassedOnUnchanged();
	refusalsArePassedOn();
	unitsZeroAndLastMeanTheInverter();
	aWriteIsSentOnce();
	onlyWhatTheOwnerAllows();
	turningOffTakesBackAnUnsentWrite();
	aGuestThatLeavesIsStillRecorded();
	writesAreShown();
	whatWasWrittenIsReadAgain();
	onlySomeWritesTakeTheBatteryOver();
	changesAreRemembered();
	whatIsBeingWrittenIsUnknown();
	busyIsNotForEver();
	waitsForALateAnswer();
	lessAccessIsNoticed();
	accessInWords();
	storedAccessIsStrict();
	printf(failures ? "%d checks FAILED\n" : "all guest checks passed\n", failures);
	return failures != 0;
}
