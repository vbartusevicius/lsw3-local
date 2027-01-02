#include "setting.h"

#include "monitor.h"

#include <string.h>

namespace inverter {

namespace {

constexpr int32_t MinuteStep = 5;

bool isTime(int32_t value) { return value / 100 < 24 && value % 100 < 60; }

}

bool Setting::load(const RegisterStore& store, uint32_t& content) const
{
	uint16_t parts[MostRegisters] = {};
	for(uint8_t i = 0; i < registers(); i++)
		if(!store.get(holding(static_cast<uint16_t>(address + i)), parts[i]))
			return false;
	content = join(parts);
	return true;
}

uint32_t Setting::join(const uint16_t (&parts)[MostRegisters]) const
{
	uint32_t content = 0;
	for(uint8_t i = 0; i < registers(); i++)
		content |= static_cast<uint32_t>(parts[i]) << shiftOf(i);
	return content;
}

int32_t Setting::value(uint32_t content) const
{
	const uint32_t raw = content >> shift & mask();
	const bool isNegative = lowest < 0 && raw >> (bits - 1);
	return static_cast<int32_t>(isNegative ? raw | ~mask() : raw);
}

bool Setting::parse(const char* text, int32_t& value) const
{
	const size_t length = strlen(text);
	switch(kind)
	{
		case Kind::Choice:
			for(value = lowest; value <= highest; value++)
				if(!strcmp(text, options[value - lowest]))
					return true;
			return false;
		case Kind::Number:
			return parseWhole(text, value) && value >= lowest && value <= highest;
		case Kind::Time:
			if(length != 5 || text[2] != ':' || strspn(text, "0123456789") != 2 || strspn(text + 3, "0123456789") != 2)
				return false;
			value = (text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[3] - '0') * 10 + text[4] - '0';
			return isTime(value) && value % MinuteStep == 0;
		case Kind::Days:
			value = 0;
			for(const char* day = text; *day; day++)
			{
				if(*day < '1' || *day > '7' || (day != text && *day <= day[-1]))
					return false;
				value |= 1 << (*day - '1');
			}
			return value != 0;
	}
	return false;
}

bool Setting::change(const char* text, uint32_t before, uint32_t& after) const
{
	int32_t value;
	if(!parse(text, value))
		return false;
	after = (before & ~(mask() << shift)) | (static_cast<uint32_t>(value) & mask()) << shift;
	return true;
}

void Setting::writeNumber(int32_t value, Text& out) const
{
	switch(kind)
	{
		case Kind::Choice:
			if(value >= lowest && value <= highest)
				out.add(options[value - lowest]);
			break;
		case Kind::Number:	// also one out of range: it is what the inverter has
			if(lowest < 0)
				out.addFormat("%ld", static_cast<long>(value));
			else
				out.addFormat("%lu", static_cast<unsigned long>(static_cast<uint32_t>(value)));
			break;
		case Kind::Time:
			if(isTime(value))
				out.addFormat("%02ld:%02ld", static_cast<long>(value / 100), static_cast<long>(value % 100));
			break;
		case Kind::Days:
			for(unsigned day = 0; day < 7; day++)
				if(value >> day & 1)
					out.addFormat("%u", day + 1);
			break;
	}
}

const Setting* findSetting(Span<Setting> settings, const char* key)
{
	for(const Setting& setting : settings)
		if(!strcmp(setting.key, key))
			return &setting;
	return nullptr;
}

static size_t optionsOf(const Setting& setting) { return static_cast<size_t>(setting.highest - setting.lowest + 1); }

static void writeList(const char* name, const char* const* list, size_t count, Text& out)
{
	out.addFormat(",\"%s\":[", name);
	for(size_t i = 0; i < count; i++)
		out.addFormat("%s\"%s\"", i ? "," : "", list[i]);
	out.add("]");
}

bool writeSetting(const Monitor& monitor, size_t index, const char* separator, Text& out)
{
	static const char* const Kinds[] = { "choice", "number", "time", "days" };
	const Setting& setting = monitor.profile()->settings()[index];
	uint32_t content;
	if(!setting.load(monitor.registers(), content))
		return false;
	out.addFormat("%s{\"key\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"value\":\"", separator, setting.key, setting.name,
		Kinds[static_cast<size_t>(setting.kind)]);
	setting.writeValue(content, out);
	out.add("\"");
	if(setting.kind == Setting::Kind::Number)
		out.addFormat(",\"lowest\":%ld,\"highest\":%ld,\"unit\":\"%s\"", static_cast<long>(setting.lowest), static_cast<long>(setting.highest), setting.unit);
	if(setting.kind == Setting::Kind::Choice)
		writeList("options", setting.options, optionsOf(setting), out);
	if(setting.about)
		writeList("about", setting.about, optionsOf(setting), out);
	out.add("}");
	return true;
}

bool writeSettingValue(const Monitor& monitor, const Setting& setting, Text& out)
{
	const size_t before = out.length();
	uint32_t content;
	if(setting.load(monitor.registers(), content))
		setting.writeValue(content, out);
	return out.length() > before;
}

void writeSettingValues(const Monitor& monitor, Text& out)
{
	const char* separator = "";
	out.add("{");
	for(const Setting& setting : monitor.profile() ? monitor.profile()->settings() : Span<Setting>())
	{
		char buffer[Setting::LongestValue + 1];
		Text value(buffer, sizeof(buffer));
		if(!writeSettingValue(monitor, setting, value))
			continue;
		const char* const quote = setting.kind == Setting::Kind::Number ? "" : "\"";
		out.addFormat("%s\"%s\":%s%s%s", separator, setting.key, quote, buffer, quote);
		separator = ",";
	}
	out.add("}");
}

}
