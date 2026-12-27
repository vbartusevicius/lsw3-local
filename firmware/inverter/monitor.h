#pragma once

#include "details.h"
#include "detector.h"
#include "poller.h"

namespace inverter {

enum class Link : uint8_t
{
	Silent,		// nothing answers: switched off, asleep or not connected
	Unknown,	// something answers, but no profile recognises it
	Online,
};

enum class GuestState : uint8_t
{
	Empty,
	Waiting,
	Answered,
	Refused,
	Failed,
};

enum class WriteState : uint8_t
{
	Idle,
	Waiting,
	Confirmed,
	Refused,
	Unconfirmed,	// no answer: it may have been carried out or not
};

struct GuestRead
{
	UnitAddress unit;
	RegisterRange range;
};

// Finds the inverter, follows it, and starts looking again when it goes away.
// The speed depends on the connection, not on the inverter: on a USB logger the inverter is the USB host and chooses it.
class Monitor
{
public:
	Monitor(SerialPort& port, ProfileList detectable);

	void start(Millis now, Millis pause = 0);
	// Call often. Never blocks.
	void tick(Millis now);
	// nullptr returns to automatic detection
	void choose(const Profile* profile, Millis now);

	Link link() const { return state; }
	const Profile* profile() const { return active; }
	// What the owner chose; nullptr while it is recognised automatically
	const Profile* choice() const { return chosen; }
	// Whether the inverter itself showed that the profile fits. An owner can choose one for an inverter that is another.
	bool isRecognised() const { return state == Link::Online && active && recognised; }
	// Nothing is ever written without this
	bool takesWrites() const { return isRecognised() && active->takesControl(); }
	const Identity& identity() const { return detector.identity(); }
	const RegisterStore& registers() const { return poller.registers(); }
	Status status() const;
	const Details& details() const { return extra; }

	BaudRate speed() const { return Speeds[speedIndex]; }
	ProfileList profiles() const { return list; }
	// How the last complete search judged a profile
	Verdict verdict(size_t index) const { return index < Detector::MaxProfiles ? verdicts[index] : Verdict::NotTried; }
	// Since the last answer, or since the start
	Millis silence(Millis now) const { return now - lastAnswer; }
	uint32_t answers() const { return answered; }
	uint32_t failures() const { return failed; }

	// One seat for somebody else's read, such as a network client's. False when no inverter is online or the seat is taken.
	bool seatGuest(const GuestRead& read);
	GuestState guest() const { return guestState; }
	const uint16_t* guestValues() const { return guestRegisters; }
	uint8_t guestRefusal() const { return guestRefusalCode; }
	// Frees the seat, at any time
	void dismissGuest();
	uint32_t guestReads() const { return guestCount; }

	// One write at a time, and before any read. False when it cannot be sent now: no inverter that takes it, or one waiting.
	bool requestWrite(const ControlWrite& write);
	WriteState writeState() const { return writing; }
	void forgetWrite();
	// Takes back a write that has not been sent yet. False when it is too late.
	bool cancelWrite();
	uint32_t writes() const { return writeCount; }	// sent since the start

	static constexpr Millis SearchPause = 10000;

private:
	static constexpr size_t SpeedCount = 2;
	static const BaudRate Speeds[SpeedCount];

	void search(Millis now, Millis pause);
	void searchAtSpeed();
	void searchFinished(Millis now);
	void ask(Millis now);
	void openAndAsk(const Request& question, Millis now);
	void guestDone(Outcome outcome);
	void failGuest();
	void failWrite();

	SerialPort& port;
	ModbusClient client;
	Detector detector;
	Poller poller;
	Details extra;
	ProfileList list;
	Activity* activity;
	const Profile* chosen = nullptr;
	const Profile* active = nullptr;
	bool recognised = false;
	Request request = {};
	uint32_t openBaud = 0;
	Millis waitFrom = 0;
	Millis waitFor = 0;
	size_t speedIndex = 0;
	size_t speedsTried = 0;
	bool heard = false;
	Link state = Link::Silent;
	Verdict verdicts[Detector::MaxProfiles] = {};
	Verdict searchVerdicts[Detector::MaxProfiles] = {};
	Millis lastAnswer = 0;
	uint32_t answered = 0;
	uint32_t failed = 0;

	enum class Asker : uint8_t { Own, Guest, Writer, Nobody };

	Asker asker = Asker::Nobody;	// whose request is on the wire
	GuestRead guestRequest = {};
	GuestState guestState = GuestState::Empty;
	bool guestWentLast = false;
	uint8_t guestRefusalCode = 0;
	uint16_t guestRegisters[RegisterRange::MaxCount] = {};
	uint32_t guestCount = 0;
	ControlWrite wantedWrite;
	WriteState writing = WriteState::Idle;
	uint32_t writeCount = 0;
};

}
