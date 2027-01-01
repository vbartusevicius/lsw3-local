#include "setting.h"

#include "monitor.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint16_t MinuteStep = 5;

bool isTime(uint16_t value) { return value / 100 < 24 && value % 100 < 60; }

}

bool Setting::parse(const char* text, uint16_t& value) const
{
	const size_t length = strlen(text);
	int32_t number;
	switch(kind)
	{
		case Kind::Choice:
			for(value = lowest; value <= highest; value++)
				if(!strcmp(text, options[value - lowest]))
					return true;
			return false;
		case Kind::Number:
			if(!parseWhole(text, number) || number < lowest || number > highest)
				return false;
			value = static_cast<uint16_t>(number);
			return true;
		case Kind::Time:
			if(length != 5 || text[2] != ':' || strspn(text, "0123456789") != 2 || strspn(text + 3, "0123456789") != 2)
				return false;
			value = static_cast<uint16_t>((text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[3] - '0') * 10 + text[4] - '0');
			return isTime(value) && value % MinuteStep == 0;
		case Kind::Days:
			value = 0;
			for(const char* day = text; *day; day++)
			{
				if(*day < '1' || *day > '7' || (day != text && *day <= day[-1]))
					return false;
				value = static_cast<uint16_t>(value | 1u << (*day - '1'));
			}
			return value != 0;
	}
	return false;
}

bool Setting::change(const char* text, uint16_t before, uint16_t& after) const
{
	uint16_t value;
	if(!parse(text, value))
		return false;
	after = static_cast<uint16_t>((before & ~(mask() << shift)) | value << shift);
	return true;
}

void Setting::writeValue(uint16_t content, Text& out) const
{
	const uint16_t value = valueIn(content);
	switch(kind)
	{
		case Kind::Choice:
			if(value >= lowest && value <= highest)
				out.add(options[value - lowest]);
			break;
		case Kind::Number: out.addFormat("%u", value); break;
		case Kind::Time:
			if(isTime(value))
				out.addFormat("%02u:%02u", value / 100, value % 100);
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

bool writeSetting(const Monitor& monitor, size_t index, const char* separator, Text& out)
{
	static const char* const Kinds[] = { "choice", "number", "time", "days" };
	const Setting& setting = monitor.profile()->settings()[index];
	uint16_t content;
	if(!monitor.registers().get(holding(setting.address), content))
		return false;
	out.addFormat("%s{\"key\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",\"value\":\"", separator, setting.key, setting.name,
		Kinds[static_cast<size_t>(setting.kind)]);
	setting.writeValue(content, out);
	out.add("\"");
	if(setting.kind == Setting::Kind::Number)
		out.addFormat(",\"lowest\":%u,\"highest\":%u,\"unit\":\"%s\"", setting.lowest, setting.highest, setting.unit);
	if(setting.kind == Setting::Kind::Choice)
		for(unsigned value = setting.lowest; value <= setting.highest; value++)
			out.addFormat("%s\"%s\"%s", value == setting.lowest ? ",\"options\":[" : ",", setting.options[value - setting.lowest], value == setting.highest ? "]" : "");
	out.add("}");
	return true;
}

}
