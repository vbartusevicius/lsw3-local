#include "web.h"

#include <string.h>

#include "publish.h"

namespace inverter {

namespace {

const char* nameOf(Link link)
{
	switch(link)
	{
		case Link::Online: return "online";
		case Link::Unknown: return "unknown";
		default: return "silent";
	}
}

void add(Text& out, const char* key, const char* value)
{
	if(value && value[0])
		out.addFormat(",\"%s\":\"", key).addSafe(value).add("\"");
}

const char* nameOf(WriteState result)
{
	switch(result)
	{
		case WriteState::Idle: break;
		case WriteState::Waiting: return "waiting";
		case WriteState::Confirmed: return "confirmed";
		case WriteState::Refused: return "refused";
		case WriteState::Unconfirmed: return "unconfirmed";
	}
	return "";
}

// What other programs may do, and what they last wrote
void addGuests(const Monitor& monitor, Millis now, Text& out)
{
	writeAccess(monitor.guestAccess(), out.add(",\"access\":\""));
	out.add("\"");
	const WriteBudget& writes = monitor.guestWrites();
	if(!writes.total())
		return;
	const GuestWrite& last = monitor.lastGuestWrite();
	out.addFormat(",\"outside\":{\"writes\":%lu,\"writes_hour\":%u,\"age_s\":%lu,\"function\":%u,\"start\":%u,\"count\":%u",
		static_cast<unsigned long>(writes.total()), static_cast<unsigned>(writes.lastHour()),
		static_cast<unsigned long>((now - last.at) / 1000), static_cast<unsigned>(last.function),
		static_cast<unsigned>(last.range.start), static_cast<unsigned>(last.range.count));
	writeAddress(last.from, out.add(",\"from\":\""));
	out.add("\"");
	add(out, "result", nameOf(last.result));
	out.add("}");
}

bool isSameOrigin(const char* origin, const char* host)
{
	const char* address = strstr(origin, "://");
	return host && host[0] && address && !strcmp(address + 3, host);
}

}

void writeOverview(const Monitor& monitor, const LoggerFacts& logger, Millis now, Text& out)
{
	const Status status = monitor.status();
	char buffer[128];
	out.addFormat("{\"inverter\":{\"link\":\"%s\"", nameOf(monitor.link()));
	if(monitor.profile())
	{
		add(out, "model", monitor.profile()->name());
		add(out, "serial", monitor.identity().serial);
		Text software(buffer, sizeof(buffer));
		if(writeDetailNamed(monitor, "Software Version", software))
			add(out, "software", buffer);
	}
	BatteryFacts battery;
	if(monitor.profile() && monitor.profile()->readBattery(monitor.registers(), battery) && battery.ratedCycles)
		out.addFormat(",\"battery_rated_cycles\":%u", static_cast<unsigned>(battery.ratedCycles));
	add(out, "state", status.state);
	add(out, "mode", status.mode);
	if(status.state)
		out.add(status.fault ? ",\"fault\":true" : ",\"fault\":false");
	if(status.namesFaults)
		out.add(",\"faults\":[\"").addSafe(status.faults).add("\"]");
	else if(status.fault)
	{
		Text names(buffer, sizeof(buffer));
		const bool named = writeDetailNamed(monitor, "Device Fault", names);
		out.add(",\"faults\":[\"").addSafe(named ? buffer : status.faults).add("\"]");
	}
	if(monitor.link() == Link::Silent)
		out.addFormat(",\"silent_s\":%lu", static_cast<unsigned long>(monitor.silence(now) / 1000));
	out.add("},\"values\":{");
	writeValues(monitor, out);
	out.addFormat("},\"logger\":{\"uptime_s\":%lu,\"rssi\":%d,\"clients\":%u,\"client_reads\":%u,\"answers\":%lu,\"failed\":%lu,"
		"\"baud\":%lu,\"power_interval\":%u,\"free_memory\":%u", static_cast<unsigned long>(logger.uptimeSeconds), logger.signal, logger.clients,
		logger.clientReads, static_cast<unsigned long>(monitor.answers()), static_cast<unsigned long>(monitor.failures()),
		static_cast<unsigned long>(monitor.speed().value), static_cast<unsigned>(monitor.readingPace().seconds), logger.freeMemory);
	add(out, "name", logger.name);
	add(out, "version", logger.version);
	add(out, "mqtt", logger.mqtt);
	add(out, "storage", logger.storage);
	out.add(logger.behind ? ",\"behind\":true" : ",\"behind\":false");
	if(logger.time)
		out.addFormat(",\"time\":%lu", static_cast<unsigned long>(logger.time));
	add(out, "restart", logger.restart);
	addGuests(monitor, now, out);
	out.add("}}");
}

size_t writeDetailRows(const Monitor& monitor, size_t index, Text& out)
{
	constexpr size_t LongestRow = 300;
	const Details& details = monitor.details();
	const char* separator = "";
	for(; index < details.count(); index++)
	{
		if(out.room() < LongestRow)
			return index;
		char value[128];
		Text text(value, sizeof(value));
		if(!details.writeValue(index, monitor.registers(), text))
			continue;
		const char* unit = unitOf(details.field(index));
		out.addFormat("%s[\"%s\",\"", separator, details.field(index).name);
		out.addSafe(value).addFormat("\",\"%s\"]", unit ? unit : "");
		separator = ",";
	}
	return 0;
}

void writeModel(const Profile& profile, Text& out)
{
	out.addFormat("[\"%s\",\"", profile.id()).addSafe(profile.name()).add(profile.fingerprint().size() ? "\",true]" : "\",false]");
}

bool isOwnRequest(const char* requestedWith, const char* origin, const char* host)
{
	return requestedWith && !strcmp(requestedWith, "solar") && (!origin || isSameOrigin(origin, host));
}

}
