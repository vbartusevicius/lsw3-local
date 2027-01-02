#pragma once

#include "battery_saver.h"
#include "write_policy.h"
#include "write_turn.h"

namespace inverter {

struct ControlReport
{
	enum class Condition : uint8_t
	{
		Off,
		Monitoring,
		WaitingForInverter,	// asleep, not all needed values read yet, or a write not confirmed yet
		NotSupported,
		NotRecognised,		// the owner chose the model, but the inverter does not look like it
		NotPassive,
		Active,
		BringingBack,		// battery saver was turned off, and the inverter gets its settings back
		Stopped,			// needs the owner, see `reason`
	};
	enum class Reason : uint8_t
	{
		None, Refused, NoAnswer, TooManyWrites,
		// Of the inverters with BatteryStates
		SettingRefused, SettingNotSeen, CannotBringBack, LimitsDoNotFit, RecordUnusable, NotStored, StillChanged, ChangedMeanwhile,
	};

	enum class Experiment : uint8_t
	{
		None,		// there is none, or it cannot work here now
		Offered,
		On,
	};

	Condition condition;
	Reason reason;
	SaverStrategy strategy;
	Experiment experiment;		// battery saver, where nobody has reported yet that it works
	bool withoutWindow;			// battery saver changes settings of the inverter instead
	bool hasRecord;				// of what the owner had before battery saver
	bool takenOver;				// another program did the last change, so this one only watches until the owner chooses again
	bool hasWindow;				// whether `window` says what is wanted now
	BatteryWindow window;
	bool hasConfirmed;			// whether `confirmed` is a window that this logger wrote since it started
	BatteryWindow confirmed;	// stays in force in the inverter, also after control is turned off
	WriteState lastWrite;		// Idle before the first one
	uint32_t writesLastHour;
	uint32_t writesSinceStart;
};
const char* describe(ControlReport::Condition condition);
// What the battery is left with, where nothing keeps it to a window now. Empty otherwise
const char* describeRest(const ControlReport& report);
const char* describe(ControlReport::Reason reason);

// Keeps the battery within the window the owner's mode asks for, with as few writes as possible.
// Never writes unless it was enabled, and never changes the inverter's storage mode.
class BatteryControl
{
public:
	explicit BatteryControl(Monitor& monitor) : monitor(monitor), turn(monitor) {}

	// Settings that are out of range are refused, and the ones before stay. Turning control off always works.
	// Also starts again after Stopped. The writes already counted keep counting.
	void apply(const ControlSettings& settings);
	const ControlSettings& settings() const { return wanted; }

	// Call about once a second, from the thread that runs the monitor or while it cannot run
	void tick(Millis now);
	ControlReport report() const;
	// Somebody else gave a later order: only watches until the owner chooses again
	void yield();
	BatterySample sample() const;
	// For the other things that may be written
	WriteTurn& writeTurn() { return turn; }

	static constexpr Millis CompareWait = 60000;

private:
	using Condition = ControlReport::Condition;
	using Reason = ControlReport::Reason;

	void change(const ControlSettings& settings);
	void adopt(const ControlSettings& settings);
	void noticeOthers();
	void takeResult(Millis now);
	void refused(Millis now);
	void stop(Reason why) { reason = why; }
	Condition judge() const;
	void decide(Millis now);
	bool chooseWindow(Millis now);
	bool compareFirst(const BatteryWindow& target, Millis now);
	void writeIfNeeded(const BatteryWindow& target, Millis now);
	bool isPending() const { return turn.isOf(WriteTurn::Writer::Battery); }
	Millis renewal() const;

	Monitor& monitor;
	WriteTurn turn;	// ours exactly while a write of ours is not finished
	ControlSettings wanted;
	BatterySaver saver;
	WritePolicy policy;
	Condition condition = Condition::Off;
	Reason reason = Reason::None;
	bool hasWindow = false;
	BatteryWindow window = {};
	bool hasConfirmed = false;
	BatteryWindow confirmed = {};
	WriteState lastWrite = WriteState::Idle;
	Stopwatch comparing;
	uint32_t seenTakeovers = 0;
	bool overwritten = false;	// the policy does not know yet
	bool takenOver = false;
	Origin orderedFrom = Origin::Logger;
	bool ordered = false;	// by the owner, and not written since
};

}
