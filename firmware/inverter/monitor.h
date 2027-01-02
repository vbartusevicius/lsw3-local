#pragma once

#include "control/write_budget.h"
#include "details.h"
#include "detector.h"
#include "guest_access.h"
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

// What another program asks for. judgePdu() must have found it good.
struct GuestRequest
{
	UnitAddress unit;	// 0 and 255 mean the inverter
	const uint8_t* pdu;
	size_t length;
	IpAddress from;
};

enum class Seat : uint8_t
{
	Taken,		// now by this guest
	Forbidden,	// by the owner's setting
	Busy,		// no inverter is online, or another guest is there
};

// A write of another program, once it is on its way to the inverter
struct GuestWrite
{
	Millis at;
	IpAddress from;
	uint8_t function;
	WrittenRange range;
	WriteState result;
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
	bool takes(const ControlWrite& write) const;
	// The register is unknown until it has been read again, which is soon
	void readAgain(uint16_t address, uint16_t count) { poller.readAgain(address, count); }
	const Identity& identity() const { return detector.identity(); }
	const RegisterStore& registers() const { return poller.registers(); }
	Status status() const;
	const Details& details() const { return extra; }

	// How often the power values are read. The line is slow: with many values it can take longer than that.
	void setPace(ReadingPace pace) { poller.setPace(pace); }
	ReadingPace readingPace() const { return poller.readingPace(); }

	BaudRate speed() const { return Speeds[speedIndex]; }
	ProfileList profiles() const { return list; }
	// How the last complete search judged a profile
	Verdict verdict(size_t index) const { return index < Detector::MaxProfiles ? verdicts[index] : Verdict::NotTried; }
	// Since the last answer, or since the start
	Millis silence(Millis now) const { return now - lastAnswer; }
	uint32_t answers() const { return answered; }
	uint32_t failures() const { return failed; }

	// The owner's setting. A write that waits and is no longer allowed is not sent.
	void allowGuests(const GuestAccess& access);
	const GuestAccess& guestAccess() const { return access; }
	// One seat for somebody else's request, such as a network client's. It is sent once, never repeated.
	Seat seatGuest(const GuestRequest& guest);
	GuestState guest() const { return guestState; }
	// Of an answered guest, as it came: the function and what follows it
	const uint8_t* guestAnswer() const { return guestPdu; }
	size_t guestAnswerLength() const { return guestLength; }
	uint8_t guestRefusal() const { return guestRefusalCode; }
	// Frees the seat, at any time
	void dismissGuest();
	uint32_t guestReads() const { return guestCount; }
	// Nothing is held back because of these numbers, they are only shown. The last write is empty before the first one.
	const WriteBudget& guestWrites() const { return guestBudget; }
	const GuestWrite& lastGuestWrite() const { return guestWrite; }
	// These two count from the moment a write is sent, whatever becomes of it: an order the owner gives after that is the later one.
	// Goes up when another program may have changed who decides what the battery does
	uint32_t takeovers() const { return takeoverCount; }
	// Goes up with every change to the registers of this inverter, which are then unknown until they are read again
	uint32_t guestChanges() const { return changeCount; }
	// Whether one of these registers was among the changes since then. Also true when that is too long ago to know.
	bool changedByGuest(uint32_t since, uint16_t start, uint16_t count) const;

	// Everything on the line goes to this one, too. nullptr for nobody
	void tell(MessageListener* listener) { client.tell(listener); }

	// One write at a time, and before any read. False when it cannot be sent now: no inverter that takes it, or one waiting.
	bool requestWrite(const ControlWrite& write, Origin by = Origin::Logger);
	WriteState writeState() const { return writing; }
	// The Modbus exception of the last write that was refused, 0 before the first
	uint8_t writeRefusal() const { return refusedWith; }
	bool refusedAsBusy() const;
	void forgetWrite();
	// Takes back a write that has not been sent yet. False when it is too late.
	bool cancelWrite();
	uint32_t writes() const { return writeCount; }	// sent since the start

	static constexpr Millis SearchPause = 10000;
	// After a guest's write without an answer. A late refusal does not say which write it is for, and could pass for one of ours.
	static constexpr Millis LateAnswerPause = 1000;

private:
	static constexpr size_t SpeedCount = 6;
	static constexpr size_t SpeedsOnceKnown = 2;	// in one search: the one that worked, and another in turn
	static const BaudRate Speeds[SpeedCount];

	void search(Millis now, Millis pause);
	void searchAtSpeed();
	void searchFinished(Millis now);
	void ask(Millis now);
	void openAt(BaudRate baud);
	void askForGuest(Millis now);
	void guestDone(Outcome outcome);
	void noteGuestWrite(Millis now);
	void guestWriteDone(WriteState result, Millis now);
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
	size_t workingSpeed = 0;	// index of the last one with valid answers
	size_t otherSpeed = 0;	// how far after it the last other one was
	bool speedKnown = false;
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
	GuestAccess access;
	UnitAddress guestUnit = {};
	IpAddress guestFrom = 0;
	GuestState guestState = GuestState::Empty;
	bool guestWentLast = false;
	uint8_t guestRefusalCode = 0;
	uint8_t guestPdu[LongestPdu] = {};	// the request, and then its answer
	size_t guestLength = 0;
	uint32_t guestCount = 0;
	bool guestWriteIsOut = false;	// on the wire, also when its guest has left
	GuestWrite guestWrite = {};
	WriteBudget guestBudget;
	uint32_t takeoverCount = 0;
	static constexpr size_t KeptChanges = 8;
	WrittenRange changes[KeptChanges] = {};	// the last ones, by their number
	uint32_t changeCount = 0;
	ControlWrite wantedWrite;
	Origin writer = Origin::Logger;
	WriteState writing = WriteState::Idle;
	uint8_t refusedWith = 0;
	uint32_t writeCount = 0;
};

}
