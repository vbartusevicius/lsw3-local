#pragma once

#include "../control/stopwatch.h"
#include "../message_listener.h"
#include "../monitor.h"
#include "record_log.h"

namespace inverter {

struct Surroundings;

// One question and how it ended, or something that happened, as it is kept in a record. Behind it come the bytes of the question and the
// answer, both without a checksum unless the answer was damaged.
struct MessageHead
{
	enum class Kind : uint8_t
	{
		Exchange,
		Started,	// the logger, or the recording. The bytes are a text
		Found,		// an inverter, with its profile
		Lost,
		Missed,		// so many could not be kept
	};

	uint32_t at;		// on the clock of RecordStart::clock
	uint32_t until;		// of the last repeat
	uint32_t times;		// 0: once. Otherwise this stands for so many repeats of one that is listed already
	IpAddress from;		// only of a program
	uint16_t took;		// ms
	uint16_t received;	// bytes
	uint8_t sent;		// bytes
	Kind kind;
	Origin by;
	Outcome outcome;
};
// Repeats and addresses are rare, so they are only there when they are needed
constexpr size_t LongestHead = 24;
size_t packHead(const MessageHead& head, uint8_t (&bytes)[LongestHead]);
// Returns how long it was, 0 when it does not fit into `length`
size_t unpackHead(const uint8_t* bytes, size_t length, MessageHead& head);

// Each record begins with this
struct RecordStart
{
	uint32_t clock;		// what the clock of the entries showed at the time of the record
	uint32_t profile;	// whose registers they are, see markOf(). 0 for none
};
uint32_t markOf(const Profile* profile);
const Profile* profileOfMark(uint32_t mark);

// Keeps everything that is said on the inverter's line, while the owner wants that. Two rings on the chip: one for successful reads, which
// come all the time, and one for all that somebody may look for weeks later.
class MessageLog final : public MessageListener
{
public:
	static constexpr uint32_t FirstSector = 256, NotableSectors = 112, ReadsSectors = 144;	// 1 MB together
	enum class Ring : uint8_t { Notable, Reads };
	static constexpr size_t Rings = 2;
	enum class State : uint8_t { Off, Recording, Stopping, Failed };

	static constexpr size_t LongestRecord = 1536;
	static constexpr Millis Patience = 60000;		// then reads are stored, however few
	static constexpr Millis RepeatPeriod = 3600000;	// how often repeats are summed up
	static constexpr Millis WatchTime = 15000;		// somebody looks: everything is stored at once

	// What it needs only while it records
	struct Memory
	{
		struct Repeat
		{
			uint8_t message[6];	// a read
			uint8_t refusal;
			Origin by;
			Outcome outcome;
			IpAddress from;
			bool used;
			uint32_t times;
			Millis first, last, since;
		};
		alignas(4) uint8_t page[Rings][LongestRecord];
		uint8_t question[256];
		Repeat repeats[12];
	};

	explicit MessageLog(FlashChip& chip);

	// Call once the chip has been looked at, and again after it was erased
	void mount(uint32_t boot);
	bool isMounted() const { return mounted; }
	void unmount() { mounted = false; }

	// Goes on behind what is there. `isRestart` is only for the entry about it
	void start(Memory& memory, bool isRestart, const char* version, Millis now);
	void stop();
	// Only while nothing is recorded, and the chip is not busy. Call it until it is true: everything at once would hold up the others
	bool clear();
	State state() const { return current; }
	// Nothing uses the memory any more
	bool isDone() const { return current == State::Off || current == State::Failed; }

	// Under the same lock as the monitor
	void everySecond(const Monitor& monitor, const Surroundings& around);
	void watch(Millis now) { watched.start(now); }

	// The chip must not be busy
	RecordLog& ring(Ring which) { return rings[static_cast<size_t>(which)]; }
	// Where the newest ones begin: at least a sector full
	Place tail(Ring which);

	void asked(Origin by, IpAddress from, const uint8_t* message, size_t length, Millis now) override;
	void answered(Outcome outcome, const uint8_t* message, size_t length, Millis now) override;

private:
	struct Page
	{
		size_t used;
		Millis oldest;
		uint32_t missed;
	};

	void note(MessageHead::Kind kind, const char* text, Millis now);
	void add(const MessageHead& head, const uint8_t* sent, const uint8_t* received);
	bool isRepeat(Outcome outcome, uint8_t refusal, Millis now);
	void sumUp(Memory::Repeat& repeat);
	void followLink(const Monitor& monitor, Millis now);
	void store(Ring which, const Monitor& monitor, const Surroundings& around);

	RecordLog rings[Rings];
	FlashChip& chip;
	Memory* memory = nullptr;
	State current = State::Off;
	bool mounted = false;
	uint32_t boot = 0;
	size_t clearing = 0;	// which ring, and how far
	uint32_t cleared = 0;
	Page pages[Rings] = {};
	Place withoutTime[Rings] = {};
	bool timesMissing[Rings] = {};
	Stopwatch watched;

	bool isOpen = false;	// a question without its answer
	size_t asking = 0;
	Millis askedAt = 0;
	Origin by = Origin::Logger;
	IpAddress from = 0;

	const Profile* profile = nullptr;
};

}
