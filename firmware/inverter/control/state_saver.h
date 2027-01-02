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

	// The owner changed something about battery control, or wants it to go on after a stop
	void ordered();
	void cancel() { setting.cancel(); }
	// Call as often as BatteryControl::tick(). ownersTurn: a setting is being changed for the owner
	void tick(Millis now, bool ownersTurn);
	// Puts in how it is going, for an inverter that is controlled this way
	void amend(ControlReport& report) const;

	// What the owner had, as one line for storing. Empty when nothing has to be brought back
	void writeKept(Text& out) const;
	// False when the line is damaged
	bool readKept(const char* line);
	bool isDamaged() const { return damaged; }
	// The owner gives up a record that cannot be used. False when it can
	bool forget();
	// Whether the last line of writeKept() is stored. Nothing is changed before
	void setStored(bool isIt) { stored = isIt; }

	static constexpr Millis Pause = 60000;	// after a change that did not get its turn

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

	void takeResult(Millis now);
	Condition proceed(Millis now, bool ownersTurn);
	Condition save(const int32_t (&present)[BatteryStates::Most]);
	Condition bringBack(const int32_t (&present)[BatteryStates::Most]);
	bool keep(const int32_t (&present)[BatteryStates::Most]);
	bool decide(State& state);
	bool hasRoomToTopUp() const;
	bool limitsFit() const;
	void note(size_t index, int32_t value);
	void change(size_t index, int32_t from, int32_t to, WriteTurn::Cause cause);
	bool isOurs(size_t index, int32_t value, const SaverLimits& limits) const;
	// Nobody but this logger and, before it, the owner has set it to that
	bool isExpected(size_t index, int32_t value) const;
	// What was changed is brought back, and then it stays stopped
	void fail(Reason why);

	BatteryControl& battery;
	Monitor& monitor;
	InverterSettingControl setting;
	Kept kept = {};
	bool stored = false;
	bool damaged = false;
	bool isNew = false;		// the owner's order: what is there now is theirs
	bool isFresh = false;	// the settings were read again since
	bool toppingUp = false;
	bool chargeSeen = false;
	int32_t written[BatteryStates::Most] = {};
	uint16_t wasWritten = 0;	// one bit for each
	uint16_t wasSeen = 0;		// that the inverter shows it
	bool isChanging = false;
	uint8_t latest = 0;			// the one that was changed last
	int32_t attempted = 0;
	bool hasAttempted = false;
	bool isAdjusted = false;	// it has to be looked at what the inverter made of that
	bool linkWasLost = false;	// during it
	uint32_t seenChanges = 0;	// of other programs, when it began
	Stopwatch paused;
	Condition condition = Condition::Off;
	Reason reason = Reason::None;
	bool givesUp = false;	// bringing back failed, too
};

}
