#include "publish.h"

namespace inverter {

namespace {

struct TextEntity
{
	const char* key;
	const char* name;
	const char* (*read)(const Status& status);	// nullptr or empty while unknown
};

const TextEntity TextEntities[] = {
	{ "state", "State", [](const Status& status) { return status.state; } },
	{ "mode", "Storage mode", [](const Status& status) { return status.mode; } },
	{ "faults", "Faults", [](const Status& status) -> const char* { return status.faults; } },
};
constexpr size_t MaxDetailText = 128;
constexpr size_t TextEntityCount = sizeof(TextEntities) / sizeof(TextEntities[0]);

const char* knownText(const TextEntity& entity, const Status& status)
{
	const char* text = entity.read(status);
	return text && text[0] ? text : nullptr;
}

Span<Sensor> sensorsOf(const Monitor& monitor)
{
	return monitor.profile() ? monitor.profile()->sensors() : Span<Sensor>();
}

void addOptional(Text& out, const char* key, const char* value)
{
	if(value)
		out.addFormat(",\"%s\":\"%s\"", key, value);
}

}

void writeNumber(Text& out, int32_t value, uint8_t decimals)
{
	const uint32_t size = value < 0 ? 0u - static_cast<uint32_t>(value) : static_cast<uint32_t>(value);
	uint32_t divider = 1;
	for(uint8_t i = 0; i < decimals; i++)
		divider *= 10;
	out.addFormat("%s%lu", value < 0 ? "-" : "", static_cast<unsigned long>(size / divider));
	if(decimals)
		out.addFormat(".%0*lu", decimals, static_cast<unsigned long>(size % divider));
}

void writeState(const Monitor& monitor, Text& out)
{
	out.addFormat("{\"online\":%s", monitor.link() == Link::Online ? "true" : "false");
	if(monitor.profile())
		addOptional(out, "profile", monitor.profile()->id());
	const Status status = monitor.status();
	for(const TextEntity& entity : TextEntities)
		addOptional(out, entity.key, knownText(entity, status));
	for(const Sensor& sensor : sensorsOf(monitor))
	{
		int32_t value;
		if(!readSensor(sensor, monitor.registers(), value))
			continue;
		out.addFormat(",\"%s\":", describe(sensor.metric).key);
		writeNumber(out, value, sensor.decimals);
	}
	out.add("}");
}

size_t detailMessages(const Monitor& monitor)
{
	return (monitor.details().count() + DetailsPerMessage - 1) / DetailsPerMessage;
}

size_t writeDetails(const Monitor& monitor, size_t message, Text& out)
{
	const Details& details = monitor.details();
	size_t written = 0;
	out.add("{");
	for(size_t i = message * DetailsPerMessage; i < details.count() && i < (message + 1) * DetailsPerMessage; i++)
	{
		char buffer[MaxDetailText];
		Text value(buffer, sizeof(buffer));
		if(!details.writeValue(i, monitor.registers(), value))
			continue;
		out.add(written++ ? ",\"" : "\"");
		writeKey(details.field(i).name, out);
		out.addFormat(isNumber(details.field(i)) ? "\":%s" : "\":\"%s\"", buffer);
	}
	out.add("}");
	return written;
}

namespace {

// Everything Home Assistant needs to know about one entity
struct Entity
{
	const char* name;
	const char* unit;
	const char* deviceClass;
	const char* stateClass;
	size_t detail;		// index among the details, or NoDetail
};
constexpr size_t NoDetail = static_cast<size_t>(-1);

const char* nameOf(StateClass stateClass)
{
	switch(stateClass)
	{
		case StateClass::Measurement: return "measurement";
		case StateClass::Increasing: return "total_increasing";
		case StateClass::Total: return "total";
		default: return nullptr;
	}
}

Entity entityAt(const Monitor& monitor, size_t index)
{
	const Span<Sensor> sensors = sensorsOf(monitor);
	if(index < sensors.size())
	{
		const MetricInfo& info = describe(sensors[index].metric);
		return { info.name, info.unit, info.deviceClass, info.stateClass, NoDetail };
	}
	index -= sensors.size();
	if(index < TextEntityCount)
		return { TextEntities[index].name, nullptr, nullptr, nullptr, NoDetail };
	index -= TextEntityCount;
	const Field& field = monitor.details().field(index);
	return { field.name, unitOf(field), deviceClassOf(field), nameOf(field.stateClass), index };
}

}

size_t entityCount(const Monitor& monitor)
{
	return monitor.profile() ? sensorsOf(monitor).size() + TextEntityCount + monitor.details().count() : 0;
}

// Details get a prefix: some have the same name as a common value
void writeEntityKey(const Monitor& monitor, size_t index, Text& out)
{
	const Span<Sensor> sensors = sensorsOf(monitor);
	if(index < sensors.size())
		out.add(describe(sensors[index].metric).key);
	else if(index < sensors.size() + TextEntityCount)
		out.add(TextEntities[index - sensors.size()].key);
	else
		writeKey(entityAt(monitor, index).name, out.add("detail_"));
}

bool entityHasValue(const Monitor& monitor, size_t index)
{
	const Span<Sensor> sensors = sensorsOf(monitor);
	int32_t value;
	if(index < sensors.size())
		return readSensor(sensors[index], monitor.registers(), value);
	if(index < sensors.size() + TextEntityCount)
		return knownText(TextEntities[index - sensors.size()], monitor.status()) != nullptr;
	char buffer[MaxDetailText];
	Text text(buffer, sizeof(buffer));
	return monitor.details().writeValue(entityAt(monitor, index).detail, monitor.registers(), text);
}

void writeDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out)
{
	const Entity entity = entityAt(monitor, index);
	const bool isDetail = entity.detail != NoDetail;
	char keyBuffer[96], topicBuffer[24];
	Text key(keyBuffer, sizeof(keyBuffer)), topic(topicBuffer, sizeof(topicBuffer));
	if(isDetail)
		writeKey(entity.name, key);
	else
		writeEntityKey(monitor, index, key);
	topic.add("~/inverter");
	if(isDetail)
		topic.addFormat("/%u", static_cast<unsigned>(entity.detail / DetailsPerMessage));
	out.addFormat("{\"name\":\"%s\",\"uniq_id\":\"%s_", entity.name, device.id);
	writeEntityKey(monitor, index, out);
	out.add("\",\"~\":\"").addSafe(device.baseTopic);
	out.addFormat("\",\"stat_t\":\"%s\",\"val_tpl\":\"{{value_json.%s}}\"", topicBuffer, keyBuffer);
	out.add(",\"avty_mode\":\"all\",\"avty\":[{\"t\":\"~/connected\"},{\"t\":\"~/inverter\","
		"\"val_tpl\":\"{{'online' if value_json.online else 'offline'}}\"},");
	out.addFormat("{\"t\":\"%s\",\"val_tpl\":\"{{'online' if value_json.%s is defined else 'offline'}}\"}]", topicBuffer, keyBuffer);
	addOptional(out, "unit_of_meas", entity.unit);
	addOptional(out, "dev_cla", entity.deviceClass);
	addOptional(out, "stat_cla", entity.stateClass);
	if(isDetail)
		out.add(",\"ent_cat\":\"diagnostic\"");
	out.addFormat(",\"dev\":{\"ids\":[\"%s\"],\"name\":\"", device.id);
	out.addSafe(device.name);
	out.add("\"}}");
}

}
