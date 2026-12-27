#include "control_entities.h"

#include "control_commands.h"

namespace inverter {

namespace {

enum : size_t { BatteryModeEntity, StorageModeEntity, TextEntity, FirstNumber };

}

size_t controlEntityCount() { return FirstNumber + numberSettings().size(); }

const char* controlEntityComponent(size_t index)
{
	return index == TextEntity ? "sensor" : index < FirstNumber ? "select" : "number";
}

const char* controlEntityKey(size_t index)
{
	switch(index)
	{
		case BatteryModeEntity: return "battery_mode";
		case StorageModeEntity: return "storage_mode";
		case TextEntity: return "control";
		default: return numberSettings()[index - FirstNumber].key;
	}
}

void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out)
{
	const char* const key = controlEntityKey(index);
	const NumberSetting* const number = index < FirstNumber ? nullptr : &numberSettings()[index - FirstNumber];
	const char* const name = number ? number->name : index == BatteryModeEntity ? "Battery mode"
		: index == StorageModeEntity ? "Change storage mode" : "Battery control";
	const char* const member = index == BatteryModeEntity ? "mode" : index == TextEntity ? "text" : key;
	out.addFormat("{\"name\":\"%s\",\"uniq_id\":\"%s_control_%s\",\"~\":\"", name, device.id, key);
	out.addSafe(device.baseTopic);
	out.addFormat("\",\"stat_t\":\"~/inverter/control\",\"val_tpl\":\"{{value_json.%s}}\"", member);
	if(index != TextEntity)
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
	if(number)
		out.addFormat(",\"min\":%ld,\"max\":%ld,\"step\":%ld,\"mode\":\"box\",\"unit_of_meas\":\"%s\"", static_cast<long>(number->lowest),
			static_cast<long>(number->highest), static_cast<long>(number->step), number->unit);
	out.add(",\"avty_mode\":\"all\",\"avty\":[{\"t\":\"~/connected\"},{\"t\":\"~/inverter/control\",\"val_tpl\":\"{{'online' if ");
	out.addFormat("value_json.enabled and value_json.%s is defined else 'offline'}}\"}]", member);
	// The mode is what people look for. The rest belongs to the settings and the diagnostics of the device.
	if(index != BatteryModeEntity)
		out.add(index == TextEntity ? ",\"ent_cat\":\"diagnostic\"" : ",\"ent_cat\":\"config\"");
	writeDevice(monitor, device, out);
	out.add("}");
}

}
