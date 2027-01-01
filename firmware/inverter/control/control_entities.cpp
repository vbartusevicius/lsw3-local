#include "control_entities.h"

#include "control_commands.h"

#include <string.h>

namespace inverter {

namespace {

struct Entity
{
	const char* component;
	const char* key;
	const char* name;
	const char* member;		// in the report
	const char* value;		// a template for it, or nullptr for the member itself
	const char* more = "";	// further parts of the announcement
	bool hidden = false;	// Home Assistant adds it, but the user has to enable it there
	const char* topic = "control";
};

#define WATTS ",\"mode\":\"box\",\"unit_of_meas\":\"W\""
#define WORD(member, number) "{{value_json." member ".split(' ')[" number "] if value_json." member " is defined else None}}"
#define RULE(kind, name, slot, number) { "sensor", kind "_rule_" number, name ", rule " number, kind, "{{value_json." kind "[" slot "]}}", "", true, "rules" }
#define SLOTS(list) ",\"ops\":[" list "]"

constexpr Entity BatteryModeEntity = { "select", "battery_mode", "Battery mode", "mode", nullptr };
constexpr Entity ReadingEntity = { "select", ReadingIntervalKey, "Reading interval in seconds", ReadingIntervalKey, nullptr, SLOTS("\"1\",\"2\",\"5\",\"10\"") };
constexpr Entity ResultEntity = { "sensor", "setting_request", "Last setting change", "setting_request", nullptr };

const Entity SofarEntities[] = {
	BatteryModeEntity,
	{ "select", "storage_mode", "Change storage mode", "storage_mode", nullptr },
	{ "sensor", "control", "Battery control", "text", nullptr },
	{ "sensor", "strategy", "Battery saver strategy", "strategy", nullptr },
	{ "sensor", "passive_timeout_s", "Passive timeout", "passive_timeout_s", nullptr, ",\"unit_of_meas\":\"s\"" },
	{ "switch", "export_limit_on", "Limit grid export", "export_limit_on",
		"{{('on' if value_json.export_limit_on else 'off') if value_json.export_limit_on is defined else None}}", ",\"pl_on\":\"on\",\"pl_off\":\"off\"" },
	{ "number", "export_limit", "Grid export limit", "export_limit", "{{value_json.export_limit|default(None)}}", ",\"min\":0,\"max\":20000,\"step\":100" WATTS },
	{ "number", "peak_shaving_buy", "Most bought (peak shaving)", "peak_shaving", WORD("peak_shaving", "0"), ",\"min\":100,\"max\":50000,\"step\":1" WATTS },
	{ "number", "peak_shaving_sell", "Most sold (peak shaving)", "peak_shaving", WORD("peak_shaving", "1"), ",\"min\":100,\"max\":50000,\"step\":1" WATTS },
	{ "select", "timing_slot", "Timing, rule shown", "timing", WORD("timing", "0"), SLOTS("\"0\",\"1\",\"2\",\"3\""), true },
	{ "text", "timing", "Timing, rule", "timing", nullptr, "", true },
	{ "select", "time_of_use_slot", "Time of use, rule shown", "time_of_use", WORD("time_of_use", "0"), SLOTS("\"0\",\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\""), true },
	{ "text", "time_of_use", "Time of use, rule", "time_of_use", nullptr, "", true },
	RULE("timing", "Timing", "0", "1"), RULE("timing", "Timing", "1", "2"), RULE("timing", "Timing", "2", "3"), RULE("timing", "Timing", "3", "4"),
	RULE("time_of_use", "Time of use", "0", "1"), RULE("time_of_use", "Time of use", "1", "2"), RULE("time_of_use", "Time of use", "2", "3"),
	RULE("time_of_use", "Time of use", "3", "4"), RULE("time_of_use", "Time of use", "4", "5"), RULE("time_of_use", "Time of use", "5", "6"),
	RULE("time_of_use", "Time of use", "6", "7"), RULE("time_of_use", "Time of use", "7", "8"),
};
constexpr size_t SofarCount = sizeof(SofarEntities) / sizeof(SofarEntities[0]);
static_assert(ControlWrite::MostWatts == 20000 && ControlWrite::ExportLimitStep == 100 && PeakShaving::LeastWatts == 100 && PeakShaving::MostWatts == 50000
	&& TimingRule::Slots == 4 && TimeOfUseRule::Slots == 8, "the announcements have these as text");

#undef WATTS
#undef WORD
#undef SLOTS
#undef RULE

bool isSwitch(const Setting& setting) { return setting.kind == Setting::Kind::Choice && setting.highest == setting.lowest + 1; }

const char* componentOf(const Setting& setting)
{
	switch(setting.kind)
	{
		case Setting::Kind::Choice: return isSwitch(setting) ? "switch" : "select";
		case Setting::Kind::Number: return "number";
		default: return "text";
	}
}

// The settings of a profile come first, then how the last change went. What every inverter has is the last.
const Setting* settingAt(const Profile& profile, size_t index)
{
	return !profile.takesControl() && index < profile.settings().size() ? &profile.settings()[index] : nullptr;
}

const NumberSetting* numberAt(const Profile& profile, size_t index)
{
	return profile.takesControl() && index >= SofarCount && index - SofarCount < numberSettings().size() ? &numberSettings()[index - SofarCount] : nullptr;
}

Entity entityOf(const Profile& profile, size_t index)
{
	if(index + 1 == controlEntityCount(profile))
		return ReadingEntity;
	if(const Setting* setting = settingAt(profile, index))
		return { componentOf(*setting), setting->key, setting->name, setting->key, nullptr, "", setting->isOneOfMany, "settings" };
	if(const NumberSetting* number = numberAt(profile, index))
		return { "number", number->key, number->name, number->key, nullptr };
	return profile.takesControl() ? SofarEntities[index] : ResultEntity;
}

template <typename Name>
void addOptions(size_t count, const Name& name, Text& out)
{
	out.add(",\"ops\":[");
	for(size_t i = 0; i < count; i++)
		out.addFormat("%s\"%s\"", i ? "," : "", name(i));
	out.add("]");
}

void addRange(const Setting& setting, Text& out)
{
	switch(setting.kind)
	{
		case Setting::Kind::Choice:
			if(isSwitch(setting))
				out.addFormat(",\"pl_on\":\"%s\",\"pl_off\":\"%s\"", setting.options[1], setting.options[0]);
			else
				addOptions(static_cast<size_t>(setting.highest - setting.lowest + 1), [&setting](size_t i) { return setting.options[i]; }, out);
			break;
		case Setting::Kind::Number:
			out.addFormat(",\"min\":%ld,\"max\":%ld,\"step\":1,\"mode\":\"box\",\"unit_of_meas\":\"%s\"", static_cast<long>(setting.lowest),
				static_cast<long>(setting.highest), setting.unit);
			break;
		case Setting::Kind::Time: out.add(",\"ptrn\":\"^([01][0-9]|2[0-3]):[0-5][0-9]$\""); break;
		case Setting::Kind::Days: out.add(",\"ptrn\":\"^[1-7]{1,7}$\""); break;
	}
}

}

size_t controlEntityCount(const Profile& profile)
{
	constexpr size_t Common = 1;
	if(profile.takesControl())
		return SofarCount + numberSettings().size() + Common;
	return (profile.settings().size() ? profile.settings().size() + 1 : 0) + Common;
}

const char* controlEntityComponent(const Profile& profile, size_t index) { return entityOf(profile, index).component; }
const char* controlEntityKey(const Profile& profile, size_t index) { return entityOf(profile, index).key; }

bool controlEntityIsKnown(const Monitor& monitor, size_t index)
{
	const Setting* const setting = settingAt(*monitor.profile(), index);
	char value[Setting::LongestValue + 1];
	Text text(value, sizeof(value));
	return !setting || writeSettingValue(monitor, *setting, text);
}

void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out)
{
	const Profile& profile = *monitor.profile();
	const Entity entity = entityOf(profile, index);
	const Setting* const setting = settingAt(profile, index);
	const NumberSetting* const number = numberAt(profile, index);
	const bool isSensor = !strcmp(entity.component, "sensor");
	out.addFormat("{\"name\":\"%s\",\"uniq_id\":\"%s_control_%s\",\"~\":\"", entity.name, device.id, entity.key);
	out.addSafe(device.baseTopic);
	out.addFormat("\",\"stat_t\":\"~/inverter/%s\",\"val_tpl\":\"", entity.topic);
	if(entity.value)
		out.add(entity.value);
	else
		out.addFormat("{{value_json.%s|default(None)}}", entity.member);
	out.add("\"");
	if(!isSensor)
		out.addFormat(",\"cmd_t\":\"~/inverter/set/%s\"", entity.key);
	if(!strcmp(entity.key, "battery_mode"))
		addOptions(static_cast<size_t>(BatteryMode::Standby) + 1, [](size_t i) { return modeName(static_cast<BatteryMode>(i)); }, out);
	if(!strcmp(entity.key, "storage_mode"))
		addOptions(storageModeNames().size(), [](size_t i) { return storageModeNames()[i].name; }, out);
	if(setting)
		addRange(*setting, out);
	if(number)
		out.addFormat(",\"min\":%ld,\"max\":%ld,\"step\":%ld,\"mode\":\"box\",\"unit_of_meas\":\"%s\"", static_cast<long>(number->lowest),
			static_cast<long>(number->highest), static_cast<long>(number->step), number->unit);
	out.add(entity.more);
	if(entity.hidden)
		out.add(",\"en\":false");
	out.add(",\"avty_mode\":\"all\",\"avty\":[{\"t\":\"~/connected\"},{\"t\":\"~/inverter/control\",\"val_tpl\":\"{{'online' if value_json.enabled");
	if(strcmp(entity.topic, "control"))
		out.addFormat(" else 'offline'}}\"},{\"t\":\"~/inverter/%s\",\"val_tpl\":\"{{'online' if", entity.topic);
	else
		out.add(" and");
	out.addFormat(" value_json.%s is defined else 'offline'}}\"}]", entity.member);
	// The mode is what people look for. The rest belongs to the settings and the diagnostics of the device.
	if(strcmp(entity.key, "battery_mode") && strcmp(entity.key, ModeSetting))
		out.add(isSensor ? ",\"ent_cat\":\"diagnostic\"" : ",\"ent_cat\":\"config\"");
	writeDevice(monitor, device, out);
	out.add("}");
}

}
