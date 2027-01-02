#include "control_commands.h"

#include "../modbus_client.h"
#include "battery_states.h"

#include <string.h>

namespace inverter {

namespace {

constexpr int32_t Most = ControlSettings::MostWatts;

// Not lambdas: in C++14 those would put the table into the small fixed memory
template <typename T, T ControlSettings::*Member>
int32_t numberOf(const ControlSettings& settings) { return settings.*Member; }
template <typename T, T ControlSettings::*Member>
void setNumber(ControlSettings& settings, int32_t value) { settings.*Member = static_cast<T>(value); }

constexpr NumberSetting Numbers[] = {
	{ "charge_power", "Charge power", "W", -Most, Most, 100, numberOf<int32_t, &ControlSettings::chargePower>, setNumber<int32_t, &ControlSettings::chargePower> },
	{ "auto_limit", "Automatic limit", "W", ControlSettings::LeastAutoLimit, Most, 100, numberOf<int32_t, &ControlSettings::autoLimit>, setNumber<int32_t, &ControlSettings::autoLimit> },
	{ "saver_max_power", "Battery saver maximum", "W", 0, Most, 100, numberOf<int32_t, &ControlSettings::saverMaxPower>, setNumber<int32_t, &ControlSettings::saverMaxPower> },
	{ "charge_floor", "Top up from", "%", 0, ControlSettings::HighestFloor, 1, numberOf<uint8_t, &ControlSettings::chargeFloor>, setNumber<uint8_t, &ControlSettings::chargeFloor> },
	{ "charge_target", "Top up to", "%", ControlSettings::LeastTopUp, 100, 1, numberOf<uint8_t, &ControlSettings::chargeTarget>, setNumber<uint8_t, &ControlSettings::chargeTarget> },
	{ "top_up_power", "Top-up power", "W", 0, Most, 100, numberOf<int32_t, &ControlSettings::topUpPower>, setNumber<int32_t, &ControlSettings::topUpPower> },
};

constexpr size_t OnlyOfWindows = 3;	// so many come first, and the power from the grid is the last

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
		case ControlReport::Condition::BringingBack: return "bringing_back";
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
		case ControlReport::Reason::SettingRefused: return "setting_refused";
		case ControlReport::Reason::SettingNotSeen: return "setting_not_seen";
		case ControlReport::Reason::CannotBringBack: return "cannot_bring_back";
		case ControlReport::Reason::LimitsDoNotFit: return "limits_do_not_fit";
		case ControlReport::Reason::RecordUnusable: return "record_unusable";
		case ControlReport::Reason::NotStored: return "not_stored";
		case ControlReport::Reason::StillChanged: return "still_changed";
		case ControlReport::Reason::ChangedMeanwhile: return "changed_meanwhile";
	}
	return nullptr;
}

void addOffered(const Profile& profile, const ControlSettings& settings, Text& out)
{
	const char* separator = "";
	out.add(",\"modes\":[");
	for(size_t i = 0; i <= static_cast<size_t>(BatteryMode::Standby); i++)
		if(offersMode(profile, settings, static_cast<BatteryMode>(i)))
		{
			out.addFormat("%s\"%s\"", separator, modeName(static_cast<BatteryMode>(i)));
			separator = ",";
		}
	separator = "";
	out.add("],\"fields\":[");
	for(const NumberSetting& number : numberSettings(profile))
	{
		out.addFormat("%s\"%s\"", separator, number.key);
		separator = ",";
	}
	out.add("]");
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

Span<NumberSetting> numberSettings(const Profile& profile)
{
	const Span<NumberSetting> all = Numbers;
	const BatteryStates* const states = profile.batteryStates();
	return profile.battery() || !states ? all : Span<NumberSetting>(all.begin() + OnlyOfWindows, all.size() - OnlyOfWindows - !states->limitsPower());
}

uint16_t experimentOf(const Profile& profile)
{
	const uint16_t mark = modbusCrc(reinterpret_cast<const uint8_t*>(profile.id()), strlen(profile.id()));
	return mark ? mark : 1;
}

bool offersStates(const Profile& profile, const ControlSettings& settings)
{
	return profile.batteryStates() && (profile.batteryStates()->isTried() || settings.experimentFor == experimentOf(profile));
}

bool hasBatteryControl(const Profile& profile, const ControlSettings& settings) { return profile.battery() || offersStates(profile, settings); }

bool hasMode(const Profile& profile, BatteryMode mode)
{
	return profile.battery() || !profile.batteryStates() || mode == BatteryMode::Monitor || mode == BatteryMode::BatterySaver;
}

bool offersMode(const Profile& profile, const ControlSettings& settings, BatteryMode mode)
{
	return hasMode(profile, mode) && (mode == BatteryMode::Monitor || !profile.batteryStates() || hasBatteryControl(profile, settings));
}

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

void writeSettings(const ControlSettings& settings, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %ld %s", StorageVersion, static_cast<long>(settings.enabled + 2L * settings.experimentFor), modeName(settings.mode));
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
	int32_t allowed = 0;
	if(!rest || !parseWhole(word, allowed))
		return false;
	found.enabled = allowed & 1;
	found.experimentFor = static_cast<uint16_t>(allowed >> 1);
	rest = nextWord(rest, word, sizeof(word));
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

void writeBatteryControl(const ControlSettings& settings, const ControlReport& report, const Monitor& monitor, Text& out)
{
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
	out.addFormat(",\"text\":\"%s%s%s%s\"", describe(report.condition), describeRest(report), hasReason ? ". " : "", describe(report.reason));
	addName("reason", reasonName(report.reason));
	if(report.takenOver)
		out.add(",\"taken_over\":true");
	addName("strategy", report.strategy == SaverStrategy::None ? nullptr : strategyName(report.strategy));
	if(report.hasWindow)
		out.addFormat(",\"lowest\":%ld,\"highest\":%ld", static_cast<long>(report.window.lowest), static_cast<long>(report.window.highest));
	out.addFormat(",\"writes_hour\":%lu,\"writes\":%lu", static_cast<unsigned long>(report.writesLastHour),
		static_cast<unsigned long>(report.writesSinceStart));
	if(report.experiment != ControlReport::Experiment::None)
		out.addFormat(",\"experimental\":\"%s\"", report.experiment == ControlReport::Experiment::On ? "on" : "off");
	if(monitor.profile() && (hasBatteryControl(*monitor.profile(), settings) || report.hasRecord))
		addOffered(*monitor.profile(), settings, out);
}

}
