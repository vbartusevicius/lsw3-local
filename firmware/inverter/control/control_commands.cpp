#include "control_commands.h"

#include <string.h>

namespace inverter {

namespace {

constexpr int32_t Most = ControlWrite::MostWatts;

#define NUMBER_SETTING(member, type) \
	[](const ControlSettings& settings) -> int32_t { return settings.member; }, \
	[](ControlSettings& settings, int32_t value) { settings.member = static_cast<type>(value); }

const NumberSetting Numbers[] = {
	{ "charge_power", "Charge power", "W", -Most, Most, 100, NUMBER_SETTING(chargePower, int32_t) },
	{ "auto_limit", "Automatic limit", "W", ControlSettings::LeastAutoLimit, Most, 100, NUMBER_SETTING(autoLimit, int32_t) },
	{ "saver_max_power", "Battery saver maximum", "W", 0, Most, 100, NUMBER_SETTING(saverMaxPower, int32_t) },
	{ "charge_floor", "Top up from", "%", 0, ControlSettings::HighestFloor, 1, NUMBER_SETTING(chargeFloor, uint8_t) },
	{ "charge_target", "Top up to", "%", ControlSettings::LeastTopUp, 100, 1, NUMBER_SETTING(chargeTarget, uint8_t) },
	{ "top_up_power", "Top-up power", "W", 0, Most, 100, NUMBER_SETTING(topUpPower, int32_t) },
};

#undef NUMBER_SETTING

const StorageModeName StorageModes[] = {
	{ StorageMode::SelfUse, "self_use" }, { StorageMode::TimeOfUse, "time_of_use" }, { StorageMode::Timing, "timing" },
	{ StorageMode::Passive, "passive" }, { StorageMode::PeakShaving, "peak_shaving" }, { StorageMode::ExportFirst, "export_first" },
};

constexpr int StorageVersion = 1;

bool applyNumber(const char* key, const char* value, ControlSettings& settings)
{
	for(const NumberSetting& number : Numbers)
	{
		int32_t wanted;
		if(strcmp(key, number.key))
			continue;
		if(!parseWhole(value, wanted) || wanted < number.lowest || wanted > number.highest)
			return false;
		number.set(settings, wanted);
		return true;
	}
	return false;
}

const char* conditionName(ControlReport::Condition condition)
{
	switch(condition)
	{
		case ControlReport::Condition::Off: break;
		case ControlReport::Condition::Monitoring: return "monitoring";
		case ControlReport::Condition::WaitingForInverter: return "waiting";
		case ControlReport::Condition::NotSupported: return "not_supported";
		case ControlReport::Condition::NotRecognised: return "not_recognised";
		case ControlReport::Condition::NotPassive: return "not_passive";
		case ControlReport::Condition::Active: return "active";
		case ControlReport::Condition::Stopped: return "stopped";
	}
	return "off";
}

const char* reasonName(ControlReport::Reason reason)
{
	switch(reason)
	{
		case ControlReport::Reason::None: break;
		case ControlReport::Reason::Refused: return "refused";
		case ControlReport::Reason::NoAnswer: return "no_answer";
		case ControlReport::Reason::TooManyWrites: return "too_many_writes";
	}
	return nullptr;
}

const char* storageModeName(const Monitor& monitor)
{
	uint16_t value;
	if(!monitor.takesWrites() || !monitor.registers().get(holding(0x1110), value))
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
	if(!monitor.takesWrites() || !monitor.registers().get(holding(0x1184), seconds))
		return;
	out.addFormat(",\"passive_timeout_s\":%u", static_cast<unsigned>(seconds));
	if(seconds && monitor.registers().get(holding(0x1185), action) && action <= 1)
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

// Reads one word up to the next space. Returns what follows it, or nullptr when it is too long or missing.
const char* nextWord(const char* text, char* word, size_t capacity)
{
	const size_t length = strcspn(text, " \n");
	if(!length || length >= capacity || !text[length])
		return nullptr;
	memcpy(word, text, length);
	word[length] = 0;
	return text + length + 1;
}

}

Span<NumberSetting> numberSettings() { return Numbers; }
Span<StorageModeName> storageModeNames() { return StorageModes; }

bool applyCommand(const char* key, const char* value, ControlSettings& settings)
{
	if(!key || !value)
		return false;
	ControlSettings changed = settings;
	if(!strcmp(key, "control"))
	{
		changed.enabled = !strcmp(value, "on");
		if(!changed.enabled && strcmp(value, "off"))
			return false;
	}
	else if(!strcmp(key, "battery_mode"))
	{
		if(!parseMode(value, changed.mode))
			return false;
	}
	else if(!applyNumber(key, value, changed))
		return false;
	if(!changed.isValid())
		return false;
	settings = changed;
	return true;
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

void writeSettings(const ControlSettings& settings, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %d %s", StorageVersion, settings.enabled, modeName(settings.mode));
	for(const NumberSetting& number : Numbers)
		out.addFormat(" %ld", static_cast<long>(number.get(settings)));
	endLine(out, start);
}

// The words are only read loosely. Writing the result again and comparing is what makes it strict.
bool parseSettings(const char* text, ControlSettings& settings)
{
	settings = ControlSettings();
	if(!text)
		return false;
	ControlSettings found;
	char word[24];
	const char* rest = nextWord(text, word, sizeof(word));
	rest = rest ? nextWord(rest, word, sizeof(word)) : nullptr;
	found.enabled = rest && !strcmp(word, "1");
	rest = rest ? nextWord(rest, word, sizeof(word)) : nullptr;
	if(!rest || !parseMode(word, found.mode))
		return false;
	for(const NumberSetting& number : Numbers)
	{
		rest = nextWord(rest, word, sizeof(word));
		if(!rest || !applyNumber(number.key, word, found))
			return false;
	}
	char buffer[LongestLine];
	Text again(buffer, sizeof(buffer));
	writeSettings(found, again);
	if(!again.fits() || strcmp(buffer, text) || !found.isValid())
		return false;
	settings = found;
	return true;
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

void writeControl(const BatteryControl& battery, const StorageModeControl& storage, const ExportLimitControl& exportLimit,
	const ScheduleControl& schedule, const InverterSettingControl& setting, const Monitor& monitor, Text& out)
{
	const ControlSettings& settings = battery.settings();
	const ControlReport report = battery.report();
	const auto addName = [&out](const char* key, const char* value)
	{
		if(value)
			out.addFormat(",\"%s\":\"%s\"", key, value);
	};
	out.addFormat("{\"enabled\":%s,\"mode\":\"%s\"", settings.enabled ? "true" : "false", modeName(settings.mode));
	for(const NumberSetting& number : Numbers)
		out.addFormat(",\"%s\":%ld", number.key, static_cast<long>(number.get(settings)));
	out.addFormat(",\"%s\":%u", ReadingIntervalKey, monitor.readingPace().seconds);
	addName("condition", conditionName(report.condition));
	const bool hasReason = report.reason != ControlReport::Reason::None;
	out.addFormat(",\"text\":\"%s%s%s\"", describe(report.condition), hasReason ? ". " : "", describe(report.reason));
	addName("reason", reasonName(report.reason));
	if(report.takenOver)
		out.add(",\"taken_over\":true");
	addName("strategy", report.strategy == SaverStrategy::None ? nullptr : strategyName(report.strategy));
	if(report.hasWindow)
		out.addFormat(",\"lowest\":%ld,\"highest\":%ld", static_cast<long>(report.window.lowest), static_cast<long>(report.window.highest));
	out.addFormat(",\"writes_hour\":%lu,\"writes\":%lu", static_cast<unsigned long>(report.writesLastHour),
		static_cast<unsigned long>(report.writesSinceStart));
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
	if(monitor.writeRefusal())
		out.addFormat(",\"refusal\":%u", static_cast<unsigned>(monitor.writeRefusal()));
	addName("setting", setting.lastKey());
	addName("setting_request", resultName(setting.result()));
	out.add("}");
}

}
