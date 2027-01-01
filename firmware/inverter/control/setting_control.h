#pragma once

#include "battery_control.h"

namespace inverter {

enum class ChangeResult : uint8_t { None, Waiting, Done, Refused, NoAnswer, Cancelled, NotShown };
const char* resultName(ChangeResult result);	// nullptr for None

// Changes a setting that the inverter keeps, once, when the owner asks for it. Nothing here does it by itself, and nothing is
// repeated: the registers tell whether it is there.
class SettingControl
{
public:
	// Control was turned off. A write that is on the wire still finishes.
	void cancel();
	// Call before BatteryControl::tick(), and as often
	void tick(Millis now);

	ChangeResult result() const { return last; }
	bool isIdle() const { return phase == Phase::Idle; }

	// Every register is read again within 30 seconds, and forgotten after three lost answers. What is still known after
	// this time was therefore read after the write.
	static constexpr Millis ReadAgain = 100000;
	static constexpr Millis GiveUp = 600000;
	// A real Sofar refuses to show the next rule now and then, and does it when asked again
	static constexpr Millis RefusalPause = 3000;
	static constexpr uint8_t MostRefusals = 3;

protected:
	SettingControl(BatteryControl& battery, Monitor& monitor, WriteTurn::Writer who)
		: monitor(monitor), battery(battery), turn(battery.writeTurn()), us(who) {}

	// False when it is not possible now: control is off, no inverter that takes it, the present setting is not known, or a
	// change is under way. True without a write when the inverter has it already.
	bool request(const ControlWrite& order);
	// The registers that `like` would write, as they are
	bool current(const ControlWrite& like, uint16_t (&values)[ControlWrite::MaxRegisters]) const;
	// The same, but what was just confirmed goes before registers that were not read since
	bool latest(const ControlWrite& like, uint16_t (&values)[ControlWrite::MaxRegisters]) const;
	bool isOn() const { return battery.settings().enabled; }
	// For what happens before there is an order
	void tell(ChangeResult result) { last = result; }

	Monitor& monitor;

private:
	enum class Phase : uint8_t
	{
		Idle,
		Queued,		// until it is our turn
		Sent,
		Settling,	// done, but the registers still show what was there, or how saving went
		Checking,	// no answer: the registers have to tell
		Refused,	// for now: asked again after a pause
	};

	bool isAllowed() const;
	// Done only once the registers show it
	bool hasToShow() const { return us == WriteTurn::Writer::Schedule || us == WriteTurn::Writer::Setting; }
	bool isOvertaken() const;	// another program wrote there after the order
	bool isThere() const;		// what is wanted
	bool isUnchanged() const;	// what was there before
	void queued(Millis now);
	void sent(Millis now);
	void settling(Millis now);
	void checking(Millis now);
	bool mayAskAgain() const;	// after a refusal
	bool saved(ChangeResult& result) const;	// false while that is not known
	void finish(ChangeResult result);

	BatteryControl& battery;
	WriteTurn& turn;
	const WriteTurn::Writer us;
	Phase phase = Phase::Idle;
	ControlWrite wanted;
	uint16_t before[ControlWrite::MaxRegisters] = {};
	ChangeResult last = ChangeResult::None;
	bool repeated = false;	// the same order as the last one: something may send it all the time
	bool retried = false;
	uint8_t refusals = 0;
	bool unsure = false;	// a write had no answer, and the registers may be older than it
	bool wasOffline = false;
	uint32_t seenChanges = 0;	// of other programs, when the order came
	Stopwatch since;
};

class StorageModeControl : public SettingControl
{
public:
	StorageModeControl(BatteryControl& battery, Monitor& monitor) : SettingControl(battery, monitor, WriteTurn::Writer::StorageMode) {}
	// Not peak shaving without limits: then nothing may be bought or sold, or everything
	bool request(StorageMode mode);
};

// The most that may be fed into the grid. The battery does not have to wait for it.
class ExportLimitControl : public SettingControl
{
public:
	ExportLimitControl(BatteryControl& battery, Monitor& monitor) : SettingControl(battery, monitor, WriteTurn::Writer::ExportLimit) {}

	// What the inverter holds, also right after a change. False when that was not read, or is a kind of limit that this firmware does not know: then it
	// is not changed either.
	bool stored(bool& enabled, int32_t& watts) const;
	// Limits to so many watts, in steps of 100
	bool limit(int32_t watts);
	// Keeps the watts. Turning on needs some: 0 would silently stop all export.
	bool turn(bool on);
};

// The settings that the profile of an inverter lists
class InverterSettingControl : public SettingControl
{
public:
	InverterSettingControl(BatteryControl& battery, Monitor& monitor) : SettingControl(battery, monitor, WriteTurn::Writer::Setting) {}

	// False for anything that the profile does not list or that is out of range, and while an earlier change is under way
	bool change(const char* key, const char* value);
	void cancel();
	void tick(Millis now);
	bool isIdle() const { return !next && SettingControl::isIdle(); }
	// Which one the result is about. nullptr before the first
	const char* lastKey() const { return latestKey; }

private:
	static constexpr Millis LongestRead = 30000;

	void order();

	const char* latestKey = nullptr;
	// Waits for a fresh look at the register: it may have been changed on the inverter since, and its other bits are written back
	const Setting* next = nullptr;
	char nextValue[Setting::LongestValue + 1] = {};
	Stopwatch asked;
};

// The rules of one kind that the inverter has shown. It shows one at a time, and asking for another is a write.
template <typename Rule>
class RuleMemory
{
public:
	void remember(const Rule& rule)
	{
		rules[rule.slot] = rule;
		known |= 1u << rule.slot;
	}
	void forget() { known = 0; }
	const Rule* rule(uint8_t slot) const { return known >> slot & 1 ? &rules[slot] : nullptr; }

private:
	Rule rules[Rule::Slots] = {};
	uint32_t known = 0;
};

// Limits and rules for the inverter's own modes. It shows one rule of each kind at a time; only that one can be changed.
class ScheduleControl : public SettingControl
{
public:
	ScheduleControl(BatteryControl& battery, Monitor& monitor) : SettingControl(battery, monitor, WriteTurn::Writer::Schedule) {}

	// What the inverter shows. It may be a rule that nobody filled in, which is not valid. False when it was not read, or
	// is something that this firmware does not know: then it is not changed either.
	bool stored(PeakShaving& limits) const;
	bool stored(TimingRule& rule) const;
	bool stored(TimeOfUseRule& rule) const;

	// All false while an earlier change is still under way
	bool change(const PeakShaving& limits);
	bool change(const TimingRule& rule);
	bool change(const TimeOfUseRule& rule);
	bool showTiming(uint8_t slot);
	bool showTimeOfUse(uint8_t slot);

	// As it was last seen, also while another one is shown. nullptr before that.
	const TimingRule* timingRule(uint8_t slot) const { return timings.rule(slot); }
	const TimeOfUseRule* timeOfUseRule(uint8_t slot) const { return timesOfUse.rule(slot); }
	void tick(Millis now);

private:
	bool ask(bool isValid, const ControlWrite& order) { return isValid && isIdle() && request(order); }
	template <typename Rule>
	void look(const ControlWrite& like, RuleMemory<Rule>& memory);

	RuleMemory<TimingRule> timings;
	RuleMemory<TimeOfUseRule> timesOfUse;
	Identity owner = {};		// the inverter that has them
	uint32_t seenGuests = 0;	// changes by other programs
};

}
