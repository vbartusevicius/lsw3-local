#include "control_entities.h"

#include "control_commands.h"

namespace inverter {

namespace {

enum : size_t { BatteryModeEntity, StorageModeEntity, TextEntity, StrategyEntity, TimeoutEntity, ExportSwitch, ExportLimit, FirstNumber };

bool isSensor(size_t index) { return index == TextEntity || index == StrategyEntity || index == TimeoutEntity; }

const char* nameOf(size_t index)
{
	switch(index)
	{
		case BatteryModeEntity: return "Battery mode";
		case StorageModeEntity: return "Change storage mode";
		case TextEntity: return "Battery control";
		case StrategyEntity: return "Battery saver strategy";
		case TimeoutEntity: return "Passive timeout";
		case ExportSwitch: return "Limit grid export";
		case ExportLimit: return "Grid export limit";
		default: return numberSettings()[index - FirstNumber].name;
	}
}

// What the entity is called in the report
const char* memberOf(size_t index)
{
	switch(index)
	{
		case BatteryModeEntity: return "mode";
		case TextEntity: return "text";
		default: return controlEntityKey(index);
	}
}

}

size_t controlEntityCount() { return FirstNumber + numberSettings().size(); }

const char* controlEntityComponent(size_t index)
{
	if(index == ExportSwitch)
		return "switch";
	return isSensor(index) ? "sensor" : index < ExportLimit ? "select" : "number";
}

const char* controlEntityKey(size_t index)
{
	switch(index)
	{
		case BatteryModeEntity: return "battery_mode";
		case StorageModeEntity: return "storage_mode";
		case TextEntity: return "control";
		case StrategyEntity: return "strategy";
		case TimeoutEntity: return "passive_timeout_s";
		case ExportSwitch: return "export_limit_on";
		case ExportLimit: return "export_limit";
		default: return numberSettings()[index - FirstNumber].key;
	}
}

void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out)
{
	const char* const key = controlEntityKey(index);
	const NumberSetting* const number = index < FirstNumber ? nullptr : &numberSettings()[index - FirstNumber];
	const char* const member = memberOf(index);
	out.addFormat("{\"name\":\"%s\",\"uniq_id\":\"%s_control_%s\",\"~\":\"", nameOf(index), device.id, key);
	out.addSafe(device.baseTopic);
	out.add("\",\"stat_t\":\"~/inverter/control\"");
	if(index != ExportSwitch && index != ExportLimit)
		out.addFormat(",\"val_tpl\":\"{{value_json.%s}}\"", member);
	if(!isSensor(index))
		out.addFormat(",\"cmd_t\":\"~/inverter/set/%s\"", key);
	if(index == BatteryModeEntity || index == StorageModeEntity)
		out.add(",\"ops\":[");
	if(index == BatteryModeEntity)
		for(uint8_t i = 0; i <= static_cast<uint8_t>(BatteryMode::Standby); i++)
			out.addFormat("%s\"%s\"", i ? "," : "", modeName(static_cast<BatteryMode>(i)));
	if(index == StorageModeEntity)
		for(const StorageModeName& mode : storageModeNames())
			out.addFormat("%s\"%s\"", &mode == storageModeNames().begin() ? "" : ",", mode.name);
	if(index == BatteryModeEntity || index == StorageModeEntity)
		out.add("]");
	if(index == TimeoutEntity)
		out.add(",\"unit_of_meas\":\"s\"");
	if(index == ExportSwitch)
		out.add(",\"val_tpl\":\"{{('on' if value_json.export_limit_on else 'off') if value_json.export_limit_on is defined else None}}\",\"pl_on\":\"on\",\"pl_off\":\"off\"");
	if(index == ExportLimit)
		out.addFormat(",\"val_tpl\":\"{{value_json.export_limit|default(None)}}\",\"min\":0,\"max\":%ld,\"step\":%ld,\"mode\":\"box\",\"unit_of_meas\":\"W\"", static_cast<long>(ControlWrite::MostWatts),
			static_cast<long>(ControlWrite::ExportLimitStep));
	if(number)
		out.addFormat(",\"min\":%ld,\"max\":%ld,\"step\":%ld,\"mode\":\"box\",\"unit_of_meas\":\"%s\"", static_cast<long>(number->lowest),
			static_cast<long>(number->highest), static_cast<long>(number->step), number->unit);
	out.add(",\"avty_mode\":\"all\",\"avty\":[{\"t\":\"~/connected\"},{\"t\":\"~/inverter/control\",\"val_tpl\":\"{{'online' if ");
	out.addFormat("value_json.enabled and value_json.%s is defined else 'offline'}}\"}]", member);
	// The mode is what people look for. The rest belongs to the settings and the diagnostics of the device.
	if(index != BatteryModeEntity)
		out.add(isSensor(index) ? ",\"ent_cat\":\"diagnostic\"" : ",\"ent_cat\":\"config\"");
	writeDevice(monitor, device, out);
	out.add("}");
}

}
