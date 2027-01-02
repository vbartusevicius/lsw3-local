#include "control.h"
#include "profile.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint16_t StorageModeRegister = 0x1110, PassiveTimeoutRegister = 0x1184, TimeoutActionRegister = 0x1185;

const StorageModeName StorageModes[] = {
	{ StorageMode::SelfUse, "self_use" }, { StorageMode::TimeOfUse, "time_of_use" }, { StorageMode::Timing, "timing" },
	{ StorageMode::Passive, "passive" }, { StorageMode::PeakShaving, "peak_shaving" }, { StorageMode::ExportFirst, "export_first" },
};

// Registers of another family can hold anything
bool isOurs(const Monitor& monitor)
{
	ControlWrite like;
	return SofarG3Write::storageMode(StorageMode::SelfUse, like) && monitor.takes(like);
}

const char* storageModeName(const Monitor& monitor)
{
	uint16_t value;
	if(!isOurs(monitor) || !monitor.registers().get(holding(StorageModeRegister), value))
		return nullptr;
	for(const StorageModeName& known : StorageModes)
		if(static_cast<uint16_t>(known.mode) == value)
			return known.name;
	return nullptr;
}

// How long the inverter keeps a window that is not repeated, and what it does then. 0 = for good, the factory setting.
void addPassiveTimeout(const Monitor& monitor, Text& out)
{
	uint16_t seconds, action;
	if(!isOurs(monitor) || !monitor.registers().get(holding(PassiveTimeoutRegister), seconds))
		return;
	out.addFormat(",\"passive_timeout_s\":%u", static_cast<unsigned>(seconds));
	if(seconds && monitor.registers().get(holding(TimeoutActionRegister), action) && action <= 1)
		out.addFormat(",\"timeout_action\":\"%s\"", action ? "previous" : "standby");
}

template <typename Rule>
void addRule(const char* key, const ScheduleControl& schedule, Text& out)
{
	Rule rule;
	if(!schedule.stored(rule))
		return;
	out.addFormat(",\"%s\":\"", key);
	writeRule(rule, out);
	out.add("\"");
}

template <typename Rule>
bool changeRule(const char* value, ScheduleControl& schedule)
{
	Rule rule;
	return parseRule(value, rule) && schedule.change(rule);
}

}

Span<StorageModeName> storageModeNames() { return StorageModes; }

const char* SofarG3::valueName(uint16_t address, uint16_t value) const
{
	for(const StorageModeName& known : StorageModes)
		if(address == StorageModeRegister && static_cast<uint16_t>(known.mode) == value)
			return known.name;
	return nullptr;
}

bool parseStorageMode(const char* name, StorageMode& mode)
{
	for(const StorageModeName& known : StorageModes)
	{
		if(!name || strcmp(name, known.name))
			continue;
		mode = known.mode;
		return true;
	}
	return false;
}

bool commandExportLimit(const char* key, const char* value, ExportLimitControl& limit)
{
	int32_t watts;
	if(!strcmp(key, "export_limit"))
		return parseWhole(value, watts) && limit.limit(watts);
	const bool on = !strcmp(value, "on");
	return !strcmp(key, "export_limit_on") && (on || !strcmp(value, "off")) && limit.turn(on);
}

bool commandSchedule(const char* key, const char* value, ScheduleControl& schedule)
{
	if(!strcmp(key, "peak_shaving"))
		return changeRule<PeakShaving>(value, schedule);
	if(!strcmp(key, "peak_shaving_buy") || !strcmp(key, "peak_shaving_sell"))	// one of them, the other stays
	{
		PeakShaving limits;
		return schedule.stored(limits) && parseWhole(value, strcmp(key, "peak_shaving_buy") ? limits.sell : limits.buy) && schedule.change(limits);
	}
	if(!strcmp(key, "timing"))
		return changeRule<TimingRule>(value, schedule);
	if(!strcmp(key, "time_of_use"))
		return changeRule<TimeOfUseRule>(value, schedule);
	if(value[0] < '0' || value[0] > '9' || value[1])
		return false;
	const uint8_t slot = static_cast<uint8_t>(value[0] - '0');
	return (!strcmp(key, "timing_slot") && schedule.showTiming(slot)) || (!strcmp(key, "time_of_use_slot") && schedule.showTimeOfUse(slot));
}

bool StorageModeControl::request(StorageMode mode)
{
	ControlWrite order, like;
	if(mode == StorageMode::PeakShaving)
	{
		PeakShaving limits = { PeakShaving::LeastWatts, PeakShaving::LeastWatts };
		uint16_t values[ControlWrite::MaxRegisters];
		if(!SofarG3Write::peakShaving(limits, like) || !current(like, values))
			return false;
		if(!decodeRule(values, limits) || !limits.isValid())
			return false;
	}
	return SofarG3Write::storageMode(mode, order) && SettingControl::request(order);
}

bool ScheduleControl::stored(PeakShaving& limits) const
{
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	return isOurs(monitor) && SofarG3Write::peakShaving({ PeakShaving::LeastWatts, PeakShaving::LeastWatts }, like) && current(like, values)
		&& decodeRule(values, limits);
}

namespace {

// Only to know which registers a rule has
ControlWrite anyTimingRule()
{
	const TimingRule::Part any = { false, { 0, 0 }, { 0, 0 }, 0 };
	ControlWrite like;
	SofarG3Write::timingRule({ 0, any, any }, like);
	return like;
}

ControlWrite anyTimeOfUseRule()
{
	ControlWrite like;
	SofarG3Write::timeOfUseRule({ 0, false, { 0, 0 }, { 0, 0 }, 100, TimingRule::LeastWatts, { 1, 1 }, { 1, 1 }, 1 }, like);
	return like;
}

}

bool ScheduleControl::stored(TimingRule& rule) const
{
	uint16_t values[ControlWrite::MaxRegisters];
	return isOurs(monitor) && current(anyTimingRule(), values) && decodeRule(values, rule);
}

bool ScheduleControl::stored(TimeOfUseRule& rule) const
{
	uint16_t values[ControlWrite::MaxRegisters];
	return isOurs(monitor) && current(anyTimeOfUseRule(), values) && decodeRule(values, rule);
}

template <typename Rule>
void ScheduleControl::look(const ControlWrite& like, RuleMemory<Rule>& memory)
{
	constexpr uint16_t Saved = 0;
	uint16_t values[ControlWrite::MaxRegisters];
	Rule rule;
	// Another program may have changed one that is not shown
	if(monitor.changedByGuest(seenGuests, like.start(), like.size()))
		memory.forget();
	// The registers can also show a rule that the inverter could not save
	if(stored(rule) && rule.slot < Rule::Slots && current(like, values) && values[like.kept()] == Saved)
		memory.remember(rule);
}

void ScheduleControl::tick(Millis now)
{
	if(monitor.isRecognised() && strcmp(owner.serial, monitor.identity().serial))
	{
		owner = monitor.identity();
		timings.forget();
		timesOfUse.forget();
	}
	look(anyTimingRule(), timings);
	look(anyTimeOfUseRule(), timesOfUse);
	seenGuests = monitor.guestChanges();
	SettingControl::tick(now);
}

bool ScheduleControl::change(const PeakShaving& limits)
{
	ControlWrite order;
	PeakShaving before;
	return stored(before) && ask(SofarG3Write::peakShaving(limits, order), order);
}

bool ScheduleControl::change(const TimingRule& rule)
{
	ControlWrite order;
	TimingRule before;
	return stored(before) && before.slot == rule.slot && ask(SofarG3Write::timingRule(rule, order), order);
}

bool ScheduleControl::change(const TimeOfUseRule& rule)
{
	ControlWrite order;
	TimeOfUseRule before;
	return stored(before) && before.slot == rule.slot && ask(SofarG3Write::timeOfUseRule(rule, order), order);
}

bool ScheduleControl::showTiming(uint8_t slot)
{
	ControlWrite order;
	return ask(SofarG3Write::timingSlot(slot, order), order);
}

bool ScheduleControl::showTimeOfUse(uint8_t slot)
{
	ControlWrite order;
	return ask(SofarG3Write::timeOfUseSlot(slot, order), order);
}

bool ExportLimitControl::stored(bool& enabled, int32_t& watts) const
{
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!isOurs(monitor) || !SofarG3Write::exportLimit(true, 0, like) || !latest(like, values) || values[0] > 1)
		return false;
	enabled = values[0] != 0;
	watts = values[1] * SofarG3Write::ExportLimitStep;
	return true;
}

bool ExportLimitControl::limit(int32_t watts)
{
	ControlWrite order;
	bool enabled;
	int32_t before;
	return stored(enabled, before) && SofarG3Write::exportLimit(true, watts, order) && request(order);
}

bool ExportLimitControl::turn(bool on)
{
	ControlWrite order;
	bool enabled;
	int32_t watts;
	return stored(enabled, watts) && (!on || enabled || watts) && SofarG3Write::exportLimit(on, watts, order) && request(order);
}

void writeRules(const ScheduleControl& schedule, Text& out)
{
	const auto add = [&out](uint8_t slot, const auto* rule)
	{
		out.add(slot ? "," : "").add(rule ? "\"" : "null");
		if(rule)
			writeRule(*rule, out);
		out.add(rule ? "\"" : "");
	};
	out.add("{\"timing\":[");
	for(uint8_t slot = 0; slot < TimingRule::Slots; slot++)
		add(slot, schedule.timingRule(slot));
	out.add("],\"time_of_use\":[");
	for(uint8_t slot = 0; slot < TimeOfUseRule::Slots; slot++)
		add(slot, schedule.timeOfUseRule(slot));
	out.add("]}");
}

const SettingControl* SofarG3Control::of(const char* key) const
{
	if(!strcmp(key, "storage_mode"))
		return &storage;
	if(!strncmp(key, "export_limit", 12))
		return &exportLimit;
	return !strncmp(key, "peak_shaving", 12) || !strncmp(key, "timing", 6) || !strncmp(key, "time_of_use", 11) ? &schedule : nullptr;
}

bool SofarG3Control::execute(const char* key, const char* value)
{
	StorageMode mode;
	const SettingControl* const target = of(key);
	if(target == &storage)
		return parseStorageMode(value, mode) && storage.request(mode);
	if(target == &exportLimit)
		return commandExportLimit(key, value, exportLimit);
	return target && commandSchedule(key, value, schedule);
}

bool SofarG3Control::isChanging() const
{
	return !schedule.isIdle() || storage.result() == ChangeResult::Waiting || exportLimit.result() == ChangeResult::Waiting;
}

void SofarG3Control::cancel()
{
	storage.cancel();
	exportLimit.cancel();
	schedule.cancel();
}

void SofarG3Control::tick(Millis now)
{
	storage.tick(now);
	exportLimit.tick(now);
	schedule.tick(now);
}

void SofarG3Control::writeReport(Text& out) const
{
	const auto addName = [&out](const char* key, const char* value)
	{
		if(value)
			out.addFormat(",\"%s\":\"%s\"", key, value);
	};
	if(isOurs(monitor))
	{
		out.add(",\"storage_modes\":[");
		for(const StorageModeName& known : StorageModes)
			out.addFormat("%s\"%s\"", &known == StorageModes ? "" : ",", known.name);
		out.add("]");
	}
	addPassiveTimeout(monitor, out);
	addName("storage_mode", storageModeName(monitor));
	addName("storage_request", resultName(storage.result()));
	bool limited;
	int32_t watts;
	if(exportLimit.stored(limited, watts))
		out.addFormat(",\"export_limit_on\":%s,\"export_limit\":%ld", limited ? "true" : "false", static_cast<long>(watts));
	addName("export_request", resultName(exportLimit.result()));
	addRule<PeakShaving>("peak_shaving", schedule, out);
	addRule<TimingRule>("timing", schedule, out);
	addRule<TimeOfUseRule>("time_of_use", schedule, out);
	addName("schedule_request", resultName(schedule.result()));
}

}
