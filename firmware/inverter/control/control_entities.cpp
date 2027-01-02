#include "control_entities.h"

#include "control_commands.h"

#include <string.h>

namespace inverter {

namespace {

constexpr ControlEntity BatteryEntities[] = {
	{ "select", "battery_mode", "Battery mode", "mode", nullptr },
	{ "sensor", "control", "Battery control", "text", nullptr },
	{ "sensor", "strategy", "Battery saver strategy", "strategy", nullptr },
};
constexpr size_t BatteryCount = sizeof(BatteryEntities) / sizeof(BatteryEntities[0]);
constexpr ControlEntity ReadingEntity = { "select", ReadingIntervalKey, "Reading interval in seconds", ReadingIntervalKey, nullptr, ",\"ops\":[\"1\",\"2\",\"5\",\"10\"]" };
constexpr ControlEntity ResultEntity = { "sensor", "setting_request", "Last setting change", "setting_request", nullptr };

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

const Setting* settingAt(const Profile& profile, size_t index)
{
	return index < profile.settings().size() ? &profile.settings()[index] : nullptr;
}

const NumberSetting* findNumber(const char* key)
{
	for(const NumberSetting& number : numberSettings())
		if(!strcmp(key, number.key))
			return &number;
	return nullptr;
}

bool mayHaveBatteryControl(const Profile& profile) { return profile.battery() || profile.batteryStates(); }

// The settings of a profile come first, then how the last change went, battery control, and what only this family has. What every inverter has is the last.
ControlEntity entityOf(const Profile& profile, size_t index)
{
	if(const Setting* setting = settingAt(profile, index))
		return { componentOf(*setting), setting->key, setting->name, setting->key, nullptr, "", setting->isOneOfMany, "settings" };
	index -= profile.settings().size();
	if(profile.settings().size() && !index--)
		return ResultEntity;
	if(mayHaveBatteryControl(profile))
	{
		if(index < BatteryCount)
			return BatteryEntities[index];
		index -= BatteryCount;
		if(index < numberSettings(profile).size())
		{
			const NumberSetting& number = numberSettings(profile)[index];
			return { "number", number.key, number.name, number.key, nullptr };
		}
		index -= numberSettings(profile).size();
	}
	return index < profile.controlEntities().size() ? profile.controlEntities()[index] : ReadingEntity;
}

template <typename Name>
void addOptions(size_t count, const Name& name, Text& out)
{
	out.add(",\"ops\":[");
	for(size_t i = 0; i < count; i++)
		out.addFormat("%s\"%s\"", i ? "," : "", name(i));
	out.add("]");
}

void addModes(const Profile& profile, Text& out)
{
	BatteryMode offered[static_cast<size_t>(BatteryMode::Standby) + 1];
	size_t count = 0;
	for(size_t i = 0; i <= static_cast<size_t>(BatteryMode::Standby); i++)
		if(hasMode(profile, static_cast<BatteryMode>(i)))
			offered[count++] = static_cast<BatteryMode>(i);
	addOptions(count, [&offered](size_t i) { return modeName(offered[i]); }, out);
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
	const size_t settings = profile.settings().size();
	return (settings ? settings + 1 : 0) + (mayHaveBatteryControl(profile) ? BatteryCount + numberSettings(profile).size() : 0) + profile.controlEntities().size() + 1;
}

bool controlEntityIsOffered(const Profile& profile, const ControlSettings& settings, size_t index)
{
	const size_t first = profile.settings().size() + (profile.settings().size() ? 1 : 0);
	const bool isOfBattery = mayHaveBatteryControl(profile) && index >= first && index < first + BatteryCount + numberSettings(profile).size();
	return !isOfBattery || hasBatteryControl(profile, settings);
}

bool hasRules(const Profile& profile)
{
	for(const ControlEntity& entity : profile.controlEntities())
		if(!strcmp(entity.topic, RulesTopic))
			return true;
	return false;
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
	const ControlEntity entity = entityOf(profile, index);
	const Setting* const setting = settingAt(profile, index);
	const NumberSetting* const number = setting ? nullptr : findNumber(entity.key);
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
		addModes(profile, out);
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
