#include "publish.h"

#include <string.h>

#include "derived.h"

namespace inverter {

namespace {

struct TextEntity
{
	const char* key;
	const char* name;
	const char* (*read)(const Status& status);	// nullptr or empty while unknown
};

const char* stateOf(const Status& status) { return status.state; }
const char* modeOf(const Status& status) { return status.mode; }
const char* faultsOf(const Status& status) { return status.faults; }

constexpr TextEntity TextEntities[] = {
	{ "state", "State", stateOf },
	{ "mode", "Storage mode", modeOf },
	{ "faults", "Faults", faultsOf },
};
constexpr size_t MaxDetailText = 128;

struct BinaryEntity
{
	const char* key;
	const char* name;
	const char* deviceClass;
	bool whileOnline;	// or always known
};

const BinaryEntity BinaryEntities[] = {
	{ "online", "Inverter answers", "connectivity", false },
	{ "fault", "Fault", "problem", true },
};
constexpr MetricInfo LoggerEntities[] = {
	{ "signal", "Logger Wi-Fi signal", "dBm", "signal_strength", "measurement" },
	{ "uptime", "Logger running for", "s", "duration", nullptr },
	{ "free_memory", "Logger free memory", "B", "data_size", "measurement" },
	{ "restart", "Logger last restart", nullptr, nullptr, nullptr },
};
constexpr size_t BinaryEntityCount = sizeof(BinaryEntities) / sizeof(BinaryEntities[0]);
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

void writeCommon(const Profile* profile, const RegisterStore& registers, const char* separator, Text& out)
{
	if(!profile)
		return;
	const auto add = [&](Metric metric, int32_t value, uint8_t decimals)
	{
		out.addFormat("%s\"%s\":", separator, describe(metric).key);
		writeNumber(out, value, decimals);
		separator = ",";
	};
	int32_t value;
	for(const Sensor& sensor : profile->sensors())
		if(readSensor(sensor, registers, value))
			add(sensor.metric, value, sensor.decimals);
	const Readings readings(*profile, registers);
	for(const DerivedSensor& sensor : derivedSensors())
		if(readDerived(sensor, readings, value))
			add(sensor.metric, value, sensor.decimals);
}

void writeRest(const Profile* profile, const RegisterStore& registers, const Status& status, Text& out)
{
	if(profile)
		addOptional(out, "profile", profile->id());
	for(const TextEntity& entity : TextEntities)
		addOptional(out, entity.key, knownText(entity, status));
	if(status.state)
		out.add(status.fault ? ",\"fault\":true" : ",\"fault\":false");
	writeCommon(profile, registers, ",", out);
	out.add("}");
}

size_t messagesOf(const Details& details)
{
	return (details.count() + DetailsPerMessage - 1) / DetailsPerMessage;
}

size_t writeRows(const Details& details, const RegisterStore& registers, size_t message, const char* separator, Text& out)
{
	size_t written = 0;
	for(size_t i = message * DetailsPerMessage; i < details.count() && i < (message + 1) * DetailsPerMessage; i++)
	{
		char buffer[MaxDetailText];
		Text value(buffer, sizeof(buffer));
		if(!details.writeValue(i, registers, value))
			continue;
		out.addFormat("%s\"", written++ ? "," : separator);
		writeKey(details.field(i).name, out);
		out.addFormat(isNumber(details.field(i)) ? "\":%s" : "\":\"%s\"", buffer);
	}
	return written;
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
	writeRest(monitor.profile(), monitor.registers(), monitor.status(), out);
}

void writeValues(const Monitor& monitor, Text& out)
{
	writeCommon(monitor.profile(), monitor.registers(), "", out);
}

bool writeDetailNamed(const Monitor& monitor, const char* part, Text& out)
{
	const Details& details = monitor.details();
	for(size_t i = 0; i < details.count(); i++)
		if(strstr(details.field(i).name, part) && details.writeValue(i, monitor.registers(), out))
			return true;
	return false;
}

void writeLogger(const LoggerFacts& logger, Text& out)
{
	constexpr int NoSignal = -128;	// what the SDK gives when it does not know
	out.addFormat("{\"uptime\":%lu,\"free_memory\":%u", static_cast<unsigned long>(logger.uptimeSeconds), logger.freeMemory);
	if(logger.signal > NoSignal && logger.signal < 0)
		out.addFormat(",\"signal\":%d", logger.signal);
	addOptional(out, "restart", logger.restart);
	out.add("}");
}

size_t detailMessages(const Monitor& monitor)
{
	return messagesOf(monitor.details());
}

size_t writeDetails(const Monitor& monitor, size_t message, Text& out)
{
	out.add("{");
	const size_t written = writeRows(monitor.details(), monitor.registers(), message, "", out);
	out.add("}");
	return written;
}

size_t pastMessages(const PastState& past)
{
	return 1 + messagesOf(*past.details);
}

bool writePast(const PastState& past, size_t message, Text& out)
{
	out.add("{");
	if(past.time)
		out.addFormat("\"timestamp\":%lu,", static_cast<unsigned long>(past.time));
	if(past.ageKnown)
		out.addFormat("\"age_s\":%lu,", static_cast<unsigned long>(past.age));
	if(message)
	{
		out.addFormat("\"profile\":\"%s\"", past.profile->id());
		const size_t written = writeRows(*past.details, *past.registers, message - 1, ",", out);
		out.add("}");
		return written > 0;
	}
	Status status = {};
	past.profile->readStatus(*past.registers, status);
	out.add("\"online\":true");
	writeRest(past.profile, *past.registers, status, out);
	return true;
}

namespace {

enum class Kind : uint8_t { Value, Derived, Text, Binary, Logger, Detail };

struct Entity
{
	Kind kind;
	size_t index;	// among those of its kind
};

size_t countOf(const Monitor& monitor, Kind kind)
{
	const bool hasCommonValues = sensorsOf(monitor).size() > 0;
	switch(kind)
	{
		case Kind::Value: return sensorsOf(monitor).size();
		case Kind::Derived: return hasCommonValues ? derivedSensors().size() : 0;
		case Kind::Text: return TextEntityCount;
		case Kind::Binary: return BinaryEntityCount;
		case Kind::Logger: return sizeof(LoggerEntities) / sizeof(LoggerEntities[0]);
		default: return monitor.details().count();
	}
}

constexpr Kind Kinds[] = { Kind::Value, Kind::Derived, Kind::Text, Kind::Binary, Kind::Logger, Kind::Detail };

Entity entityAt(const Monitor& monitor, size_t index)
{
	for(const Kind kind : Kinds)
	{
		const size_t count = countOf(monitor, kind);
		if(index < count)
			return { kind, index };
		index -= count;
	}
	return { Kind::Detail, index };
}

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

MetricInfo infoOf(const Monitor& monitor, const Entity& entity)
{
	switch(entity.kind)
	{
		case Kind::Value: return describe(sensorsOf(monitor)[entity.index].metric);
		case Kind::Derived: return describe(derivedSensors()[entity.index].metric);
		case Kind::Text: return { TextEntities[entity.index].key, TextEntities[entity.index].name, nullptr, nullptr, nullptr };
		case Kind::Binary:
		{
			const BinaryEntity& binary = BinaryEntities[entity.index];
			return { binary.key, binary.name, nullptr, binary.deviceClass, nullptr };
		}
		case Kind::Logger: return LoggerEntities[entity.index];
		default: break;
	}
	const Field& field = monitor.details().field(entity.index);
	return { nullptr, field.name, unitOf(field), deviceClassOf(field), nameOf(kindOf(field).stateClass) };
}

// As it is called in the state messages
void writeMember(const MetricInfo& info, Text& out)
{
	if(info.key)
		out.add(info.key);
	else
		writeKey(info.name, out);
}

// Home Assistant calls this maker
void writeMaker(const Profile& profile, Text& out)
{
	for(const char* c = profile.name(); *c && *c != ' '; c++)
		out.addFormat("%c", *c);
}

}

void writeDevice(const Monitor& monitor, const Device& device, Text& out)
{
	char software[32];
	Text version(software, sizeof(software));
	out.addFormat(",\"dev\":{\"ids\":[\"%s\"],\"name\":\"", device.id);
	out.addSafe(device.name).add("\",\"mf\":\"");
	writeMaker(*monitor.profile(), out);
	out.add("\",\"mdl\":\"").addSafe(monitor.profile()->name());
	if(writeDetailNamed(monitor, "Software Version", version) || writeDetailNamed(monitor, "Firmware Version", version))
		out.add("\",\"hw\":\"").addSafe(software);
	if(monitor.identity().serial[0])
		out.add("\",\"sn\":\"").addSafe(monitor.identity().serial);
	out.add("\",\"sw\":\"").addSafe(device.version);
	out.add("\",\"cu\":\"").addSafe(device.url).add("\"}");
}

size_t entityCount(const Monitor& monitor)
{
	size_t count = 0;
	if(monitor.profile())
		for(const Kind kind : Kinds)
			count += countOf(monitor, kind);
	return count;
}

const char* entityComponent(const Monitor& monitor, size_t index)
{
	return entityAt(monitor, index).kind == Kind::Binary ? "binary_sensor" : "sensor";
}

// Details get a prefix: some have the same name as a common value
void writeEntityKey(const Monitor& monitor, size_t index, Text& out)
{
	const Entity entity = entityAt(monitor, index);
	out.add(entity.kind == Kind::Detail ? "detail_" : entity.kind == Kind::Logger ? "logger_" : "");
	writeMember(infoOf(monitor, entity), out);
}

bool entityHasValue(const Monitor& monitor, size_t index)
{
	const Entity entity = entityAt(monitor, index);
	int32_t value;
	switch(entity.kind)
	{
		case Kind::Value: return readSensor(sensorsOf(monitor)[entity.index], monitor.registers(), value);
		case Kind::Derived: return readDerived(derivedSensors()[entity.index], Readings(*monitor.profile(), monitor.registers()), value);
		case Kind::Text: return knownText(TextEntities[entity.index], monitor.status()) != nullptr;
		case Kind::Binary: return !BinaryEntities[entity.index].whileOnline || monitor.status().state;
		case Kind::Logger: return true;
		default: break;
	}
	char buffer[MaxDetailText];
	Text text(buffer, sizeof(buffer));
	return monitor.details().writeValue(entity.index, monitor.registers(), text);
}

void writeDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out)
{
	const Entity entity = entityAt(monitor, index);
	const MetricInfo info = infoOf(monitor, entity);
	const bool isDetail = entity.kind == Kind::Detail, isBinary = entity.kind == Kind::Binary, isLogger = entity.kind == Kind::Logger;
	char keyBuffer[96], topicBuffer[24];
	Text key(keyBuffer, sizeof(keyBuffer)), topic(topicBuffer, sizeof(topicBuffer));
	writeMember(info, key);
	topic.add("~/inverter");
	if(isDetail)
		topic.addFormat("/%u", static_cast<unsigned>(entity.index / DetailsPerMessage));
	if(isLogger)
		topic.add("/logger");
	out.addFormat("{\"name\":\"%s\",\"uniq_id\":\"%s_", info.name, device.id);
	writeEntityKey(monitor, index, out);
	out.add("\",\"~\":\"").addSafe(device.baseTopic);
	// Without a default, Home Assistant logs a warning for each value that a silent inverter does not have
	out.addFormat(isBinary ? "\",\"stat_t\":\"%s\",\"val_tpl\":\"{{'ON' if value_json.%s|default(false) else 'OFF'}}\""
		: "\",\"stat_t\":\"%s\",\"val_tpl\":\"{{value_json.%s|default(None)}}\"", topicBuffer, keyBuffer);
	out.add(",\"avty_mode\":\"all\",\"avty\":[{\"t\":\"~/connected\"}");
	if(!isBinary || BinaryEntities[entity.index].whileOnline)
	{
		if(!isLogger)
			out.add(",{\"t\":\"~/inverter\",\"val_tpl\":\"{{'online' if value_json.online else 'offline'}}\"}");
		out.addFormat(",{\"t\":\"%s\",\"val_tpl\":\"{{'online' if value_json.%s is defined else 'offline'}}\"}", topicBuffer, keyBuffer);
	}
	out.add("]");
	addOptional(out, "unit_of_meas", info.unit);
	addOptional(out, "dev_cla", info.deviceClass);
	addOptional(out, "stat_cla", info.stateClass);
	if(isDetail || isBinary || isLogger)
		out.add(",\"ent_cat\":\"diagnostic\"");
	writeDevice(monitor, device, out);
	out.add("}");
}

}
