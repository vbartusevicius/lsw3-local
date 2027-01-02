#pragma once

#include "../../control/setting_control.h"
#include "write.h"

namespace inverter {

// The modes of a Sofar G3, and the limits and rules they go by

struct StorageModeName
{
	StorageMode mode;
	const char* name;
};
Span<StorageModeName> storageModeNames();
bool parseStorageMode(const char* name, StorageMode& mode);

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

// "export_limit" with whole watts, "export_limit_on" with on or off. False when it was refused, or is another key.
bool commandExportLimit(const char* key, const char* value, ExportLimitControl& limit);
// "peak_shaving", "timing" and "time_of_use" with what schedule.h describes, "peak_shaving_buy" and "peak_shaving_sell" with watts, and "timing_slot" and
// "time_of_use_slot" with a number. False when it was refused, or is another key.
bool commandSchedule(const char* key, const char* value, ScheduleControl& schedule);

// All rules that the inverter has shown, as one JSON object with a list for each kind. null for one that was not seen.
void writeRules(const ScheduleControl& schedule, Text& out);

// All of it together
class SofarG3Control
{
public:
	SofarG3Control(BatteryControl& battery, Monitor& monitor)
		: storage(battery, monitor), exportLimit(battery, monitor), schedule(battery, monitor), monitor(monitor) {}

	// The one that a key belongs to. nullptr for a key of somebody else
	const SettingControl* of(const char* key) const;
	// False when it was refused, or is another key
	bool execute(const char* key, const char* value);
	bool isChanging() const;
	void cancel();
	// Call before BatteryControl::tick(), and as often
	void tick(Millis now);
	// Its members for the report about control, each after a comma
	void writeReport(Text& out) const;

	StorageModeControl storage;
	ExportLimitControl exportLimit;
	ScheduleControl schedule;

private:
	const Monitor& monitor;
};

}
