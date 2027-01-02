#pragma once

#include "../stored_line.h"
#include "battery_states.h"
#include "setting_control.h"

namespace inverter {

// Battery saver for inverters with BatteryStates: changes their settings only when the state changes, and brings back what the owner had
// when it is turned off. What was there is stored before the first change. A setting that somebody else changed since stays as it is.
class StateSaver
{
public:
	StateSaver(BatteryControl& battery, Monitor& monitor) : battery(battery), monitor(monitor), setting(battery, monitor, WriteTurn::Writer::Saver) {}

	// The owner changed something about battery control, or wants it to go on after a stop. wantsAllBack: they chose monitor, which is also
	// the answer when they were asked what to do with settings that were changed meanwhile
	void ordered(bool wantsAllBack);
	void cancel() { setting.cancel(); }
	// Call as often as BatteryControl::tick(). ownersTurn: a setting is being changed for the owner
	void tick(Millis now, bool ownersTurn);
	// Puts in how it is going, for an inverter that is controlled this way
	void amend(ControlReport& report) const;

	// Whether this inverter has everything that an experiment with it needs: a battery whose charge is known, and settings that can all be read
	bool canBeTried() const { return isPossible && states() && !states()->isTried(); }
	// For the page: one of the settings that battery saver changes, what it is now, what it will be, and what the owner had. False when there are no more
	bool writePlan(size_t index, const char* separator, Text& out) const;

	// What the owner had, as one line for storing. Empty when nothing has to be brought back
	void writeKept(Text& out) const;
	// False when the line is damaged
	bool readKept(const char* line);
	bool isDamaged() const { return damaged; }
	// The owner gives up a record that cannot be used, or keeps what was changed meanwhile, and only that. False when nobody asked
	bool forget();
	// Whether the last line of writeKept() is stored. Nothing is changed before
	void setStored(bool isIt) { stored = isIt; }

	static constexpr Millis Pause = 60000;	// after a change that did not get its turn, or was refused while bringing back
	static constexpr Millis Doubt = 60000;	// a value that nobody is known to have set has to stay as long. One reading can be wrong
	static constexpr Millis LowFor = 60000;	// the charge, before a top-up
	static constexpr uint8_t MostTries = 3;	// of bringing one back

private:
	using Condition = ControlReport::Condition;
	using Reason = ControlReport::Reason;
	using State = BatteryStates::State;

	struct Kept
	{
		uint16_t mark;	// of everything that gives the numbers their meaning
		uint8_t count;	// 0: nothing is kept
		SaverLimits limits;	// that the inverter was last set for
		SaverLimits next;	// and those it is being set for
		int32_t before[BatteryStates::Most];
	};

	const BatteryStates* states() const;
	const Setting* settingAt(size_t index) const;
	// Of the inverter, the keys, and what the states mean for the numbers in it
	uint16_t markOf(const Kept& record) const;
	bool isUsable() const;
	bool load(int32_t (&present)[BatteryStates::Most]) const;
	void judge(Millis now);

	void takeResult(Millis now);
	Condition proceed(Millis now, bool ownersTurn);
	Condition save(const int32_t (&present)[BatteryStates::Most], Millis now);
	Condition bringBack(const int32_t (&present)[BatteryStates::Most], Millis now);
	// Those that are not as expected and not already known to be somebody else's. It takes that long again when they are others than before
	uint16_t doubts(const int32_t (&present)[BatteryStates::Most]);
	// True once separate readings showed the same for that long. Those in `moving` may change meanwhile: something may set them all the time
	bool isCertain(const int32_t (&present)[BatteryStates::Most], uint16_t moving, Millis now);
	// One bit for each that is not as expected
	uint16_t unexpected(const int32_t (&present)[BatteryStates::Most]) const;
	// The one to change next, so that halfway does no harm. kept.count when there is none
	size_t nextOf(const int32_t (&present)[BatteryStates::Most], const int32_t (&wanted)[BatteryStates::Most], uint16_t skipped, uint16_t stuck) const;
	// Whether it can be stored
	static bool fits(Kept record);
	static void writeLine(const Kept& record, Text& out);
	bool keep(const int32_t (&present)[BatteryStates::Most]);
	bool decide(State& state, Millis now);
	bool hasRoomToTopUp() const;
	bool limitsFit() const;
	// This logger has set it to that
	void claim(size_t index, int32_t value);
	// And the inverter certainly shows it: anything else is from somebody else then
	void confirm(size_t index, int32_t value);
	void change(size_t index, int32_t from, int32_t to, WriteTurn::Cause cause, bool bringsBack);
	bool isOurs(size_t index, int32_t value, const SaverLimits& limits) const;
	// Nobody but this logger and, before it, the owner has set it to that
	bool isExpected(size_t index, int32_t value) const;
	// Battery saver stops, and what was changed is brought back
	void fail(Reason why);
	void notBroughtBack(Reason why);

	BatteryControl& battery;
	Monitor& monitor;
	InverterSettingControl setting;
	Kept kept = {};
	bool stored = false;
	bool damaged = false;
	bool isPossible = false;
	Stopwatch unknown;	// since it cannot be judged
	bool isUntouched = false;	// nothing was changed since the record was made
	bool isNew = false;		// the owner's order: what is there now is theirs
	bool isFresh = false;	// the settings were read again since
	bool isUnwatched = false;	// since the record was read or control was off, somebody else may have set some of them
	bool takesAll = false;	// the owner wants all back, also what was changed meanwhile
	bool toppingUp = false;
	bool hasDecided = false;
	Stopwatch low;			// the charge
	uint8_t endings = 0;	// writes that may still go past the limit to end this top-up
	bool chargeSeen = false;
	int32_t written[BatteryStates::Most] = {};
	uint16_t wasWritten = 0;	// one bit for each
	uint16_t wasSeen = 0;		// that the inverter shows it
	bool isChanging = false;
	uint8_t latest = 0;			// the one that was changed last
	int32_t attempted = 0;
	int32_t replaced = 0;		// what was there before that
	bool hasAttempted = false;
	bool isBringingBack = false;	// that change does
	uint16_t theirs = 0;	// one bit for each that somebody else has set: not brought back
	uint16_t failed = 0;	// and for each that could not be brought back this time
	uint8_t tries = 0;
	uint16_t limited = 0;	// and for each that has failed often: something may order it again all the time
	uint16_t doubted = 0;	// what was not as expected the last time
	int32_t seen[BatteryStates::Most] = {};	// while it is not certain
	Stopwatch looked;
	bool isLastLook = false;
	bool isAdjusted = false;	// it has to be looked at what the inverter made of that
	bool wasConfirmed = false;	// the inverter had taken that
	bool linkWasLost = false;	// during it
	uint32_t seenChanges = 0;	// of other programs, when it began
	Stopwatch paused;
	Condition condition = Condition::Off;
	Reason reason = Reason::None;
	Reason failure = Reason::None;	// of bringing back
	bool givesUp = false;	// until the owner does something
};

}
