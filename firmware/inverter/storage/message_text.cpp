#include "message_text.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint8_t ReadHolding = 3, ReadInput = 4, WriteRegister = 6, WriteRegisters = 16, ReadWrite = 23;
constexpr size_t NamesAtMost = 3;

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }

struct Exchange
{
	uint8_t function;
	bool hasRange;
	uint16_t start, count;
	const uint8_t* values;	// of those registers, nullptr while unknown
};

Exchange exchangeOf(const MessageHead& head, const uint8_t* sent, const uint8_t* got)
{
	Exchange it = {};
	if(head.sent < 6)
		return it;
	it.function = sent[1];
	it.hasRange = true;
	it.start = be16(sent + 2);
	it.count = it.function == WriteRegister || it.function == 5 || it.function == 22 ? 1 : be16(sent + 4);
	const size_t bytes = 2u * it.count;
	if(it.function == WriteRegister)
		it.values = sent + 4;
	if(it.function == WriteRegisters && head.sent >= 7 + bytes)
		it.values = sent + 7;
	if((it.function == ReadHolding || it.function == ReadInput) && head.outcome == Outcome::Answered && head.received >= 3 + bytes)
		it.values = got + 3;
	return it;
}

void writeNames(const Profile* profile, const Exchange& it, Text& out)
{
	const bool isHolding = it.function == ReadHolding || it.function == WriteRegister || it.function == WriteRegisters;
	char nameText[160], valueText[96];
	Text name(nameText, sizeof(nameText)), value(valueText, sizeof(valueText));
	size_t found = 0;
	const Span<Setting> settings = profile && isHolding ? profile->settings() : Span<Setting>();
	for(const Setting& setting : settings)
	{
		if(setting.address < it.start || setting.address + setting.registers() > it.start + it.count)
			continue;
		if(++found > NamesAtMost)
			break;
		name.addFormat("%s%s", found > 1 ? ", " : "", setting.name);
		if(!it.values)
			continue;
		uint16_t parts[Setting::MostRegisters] = {};
		for(uint8_t i = 0; i < setting.registers(); i++)
			parts[i] = be16(it.values + 2 * (setting.address - it.start + i));
		value.add(found > 1 ? ", " : "");
		setting.writeValue(setting.join(parts), value);
		if(setting.kind == Setting::Kind::Number)
			value.addFormat("%s%s", setting.unit[0] ? " " : "", setting.unit);
	}
	const char* const own = profile && isHolding && !found ? profile->registerName(it.start, it.count) : nullptr;
	if(own)
		name.add(own);
	if(!found && it.values && it.count == 1)
	{
		const char* const meaning = profile && isHolding ? profile->valueName(it.start, be16(it.values)) : nullptr;
		value.addFormat("%u", be16(it.values));
		if(meaning)
			value.addFormat(" (%s)", meaning);
	}
	if(found > NamesAtMost || !name.fits())	// a whole block: no name says what it is
		return;
	if(name.length())
		out.add(",\"name\":\"").addSafe(nameText).add("\"");
	if(value.length() && value.fits())
		out.add(",\"value\":\"").addSafe(valueText).add("\"");
}

// `age` before the record, in milliseconds
void writeMoment(const char* name, uint32_t seconds, uint32_t age, Text& out)
{
	const uint32_t back = age / 1000 + (age % 1000 ? 1 : 0), part = (1000 - age % 1000) % 1000;
	out.addFormat(",\"%s\":%lu.%03lu", name, static_cast<unsigned long>(seconds > back ? seconds - back : 0), static_cast<unsigned long>(part));
}

void writeBytes(const char* name, const uint8_t* data, size_t length, bool hasChecksum, Text& out)
{
	out.addFormat(",\"%s\":\"", name);
	for(size_t i = 0; i < length; i++)
		out.addFormat("%02X", data[i]);
	const uint16_t check = modbusCrc(data, length);
	if(length && hasChecksum)
		out.addFormat("%02X%02X", check & 0xFF, check >> 8);
	out.add("\"");
}

const char* wordFor(const MessageHead& head)
{
	switch(head.kind)
	{
		case MessageHead::Kind::Started: return "started";
		case MessageHead::Kind::Found: return "found";
		case MessageHead::Kind::Lost: return "lost";
		case MessageHead::Kind::Missed: return "missed";
		default: break;
	}
	switch(head.outcome)
	{
		case Outcome::Answered: return "ok";
		case Outcome::Refused: return "refused";
		case Outcome::Garbled: return "damaged";
		default: return "no_answer";
	}
}

void writeOrigin(const MessageHead& head, Text& out)
{
	static const char* const Names[] = { "logger", "web-page", "mqtt", "console", "program" };
	const size_t index = static_cast<size_t>(head.by);
	if(head.from)
		writeAddress(head.from, out);
	else
		out.add(index < sizeof(Names) / sizeof(Names[0]) ? Names[index] : "unknown");
}

}

bool writeMessage(const Record& record, const uint8_t* body, size_t& offset, const char* separator, Text& out)
{
	if(offset < sizeof(RecordStart))
		offset = sizeof(RecordStart);
	if(record.length < offset)
		return false;
	RecordStart start;
	memcpy(&start, body, sizeof(start));
	MessageHead head;
	const size_t length = unpackHead(body + offset, record.length - offset, head);
	if(!length)
		return false;
	const uint8_t* const sent = body + offset + length;
	const uint8_t* const got = sent + head.sent;
	offset += length + head.sent + head.received;

	out.addFormat("%s{\"b\":%lu", separator, static_cast<unsigned long>(record.boot));
	writeMoment("u", record.uptime, start.clock - head.at, out);
	if(record.time)
		writeMoment("t", record.time, start.clock - head.at, out);
	out.add(",\"by\":\"");
	writeOrigin(head, out);
	out.addFormat("\",\"is\":\"%s\"", wordFor(head));
	if(head.kind != MessageHead::Kind::Exchange)
	{
		char text[256];
		memcpy(text, sent, head.sent);
		text[head.sent] = 0;
		out.add(",\"text\":\"").addSafe(text).add("\"}");
		return true;
	}
	const Profile* const profile = profileOfMark(start.profile);
	const Exchange it = exchangeOf(head, sent, got);
	const bool writes = changesInverter(it.function);
	out.addFormat(",\"do\":\"%s\",\"function\":%u", !writes ? "read" : it.function == ReadWrite ? "function" : "write", it.function);
	if(it.hasRange)
		out.addFormat(",\"at\":%u,\"n\":%u", it.start, it.count);
	writeNames(profile, it, out);
	if(head.outcome == Outcome::Refused && head.received > 2)
		out.addFormat(",\"error\":%u", got[2]);
	if(head.times)
	{
		out.addFormat(",\"times\":%lu", static_cast<unsigned long>(head.times));
		writeMoment("until", record.time ? record.time : record.uptime, start.clock - head.until, out);
	}
	else
		out.addFormat(",\"ms\":%u", head.took);

	writeBytes("sent", sent, head.sent, true, out);
	writeBytes("got", got, head.received, head.outcome == Outcome::Answered || head.outcome == Outcome::Refused, out);
	out.add("}");
	return true;
}

}
