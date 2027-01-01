#include "schedule.h"

#include <string.h>

namespace inverter {

namespace {

int32_t read32(const uint16_t* values) { return static_cast<int32_t>(static_cast<uint32_t>(values[0]) << 16 | values[1]); }
ClockTime timeOf(uint16_t value) { return { static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 0xFF) }; }
DayOfYear dayOf(uint16_t value) { return { static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 0xFF) }; }

bool areZero(const uint16_t* values, size_t count)
{
	bool zero = true;
	for(size_t i = 0; i < count; i++)
		zero = zero && !values[i];
	return zero;
}

bool isWithin(int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; }

// Takes a line apart. After the first thing that does not fit, everything else fails too.
class Reader
{
public:
	explicit Reader(const char* text) : rest(text) {}

	int32_t number()
	{
		int32_t value = 0;
		size_t digits = 0;
		for(; good && digits < 6 && *rest >= '0' && *rest <= '9'; digits++)
			value = value * 10 + (*rest++ - '0');
		good = good && digits;
		return value;
	}
	uint8_t small()
	{
		const int32_t value = number();
		good = good && value <= UINT8_MAX;
		return static_cast<uint8_t>(value);
	}
	void expect(char c)
	{
		good = good && *rest == c;
		rest += good;
	}
	bool onOrOff()
	{
		const bool on = good && !strncmp(rest, "on ", 3);
		good = good && (on || !strncmp(rest, "off ", 4));
		rest += !good ? 0 : on ? 2 : 3;
		return on;
	}
	ClockTime time()
	{
		ClockTime time;
		time.hour = small();
		expect(':');
		time.minute = small();
		return time;
	}
	DayOfYear day()
	{
		DayOfYear day;
		day.month = small();
		expect('-');
		day.day = small();
		return day;
	}
	uint8_t weekdays()
	{
		uint8_t days = 0;
		for(; good && *rest >= '1' && *rest <= '7'; rest++)
			days = static_cast<uint8_t>(days | 1u << (*rest - '1'));
		return days;
	}
	bool isGood() const { return good; }

private:
	const char* rest;
	bool good = true;
};

void writePart(const TimingRule::Part& part, Text& out)
{
	out.addFormat(" %s %02u:%02u-%02u:%02u %ld", part.on ? "on" : "off", part.from.hour, part.from.minute, part.to.hour, part.to.minute,
		static_cast<long>(part.watts));
}

TimingRule::Part readPart(Reader& in)
{
	TimingRule::Part part;
	in.expect(' ');
	part.on = in.onOrOff();
	in.expect(' ');
	part.from = in.time();
	in.expect('-');
	part.to = in.time();
	in.expect(' ');
	part.watts = in.number();
	return part;
}

// Writing it again and comparing is what makes reading strict
template <typename Rule>
bool accept(const char* text, const Reader& in, const Rule& found, Rule& rule)
{
	char buffer[80];
	Text again(buffer, sizeof(buffer));
	writeRule(found, again);
	if(!in.isGood() || !again.fits() || strcmp(buffer, text) || !found.isValid())
		return false;
	rule = found;
	return true;
}

}

bool DayOfYear::isValid() const
{
	static const uint8_t days[] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	return month >= 1 && month <= 12 && day >= 1 && day <= days[month - 1];
}

bool TimingRule::Part::isValid() const
{
	return from.isValid() && to.isValid() && isWithin(watts, on ? LeastWatts : 0, MostWatts) && !(on && from == to);
}

bool TimeOfUseRule::isValid() const
{
	return slot < Slots && from.isValid() && to.isValid() && !(on && from == to) && isWithin(target, LeastTarget, 100)
		&& isWithin(watts, TimingRule::LeastWatts, TimingRule::MostWatts) && first.isValid() && last.isValid()
		&& weekdays && weekdays <= EveryDay;
}

bool decodeRule(const uint16_t* values, PeakShaving& limits)
{
	limits = { read32(values), read32(values + 2) };
	return limits.buy >= 0 && limits.sell >= 0;
}

bool decodeRule(const uint16_t* values, TimingRule& rule)
{
	if(values[0] >= TimingRule::Slots || values[1] > 3 || !areZero(values + 10, 4))
		return false;
	rule.slot = static_cast<uint8_t>(values[0]);
	rule.charge = { (values[1] & 1) != 0, timeOf(values[2]), timeOf(values[3]), read32(values + 6) };
	rule.discharge = { (values[1] & 2) != 0, timeOf(values[4]), timeOf(values[5]), read32(values + 8) };
	return true;
}

bool decodeRule(const uint16_t* values, TimeOfUseRule& rule)
{
	if(values[0] >= TimeOfUseRule::Slots || values[1] > 1 || values[4] > 100 || values[9] > TimeOfUseRule::EveryDay || !areZero(values + 10, 5))
		return false;
	rule.slot = static_cast<uint8_t>(values[0]);
	rule.on = values[1] != 0;
	rule.from = timeOf(values[2]);
	rule.to = timeOf(values[3]);
	rule.target = static_cast<uint8_t>(values[4]);
	rule.watts = read32(values + 5);
	rule.first = dayOf(values[7]);
	rule.last = dayOf(values[8]);
	rule.weekdays = static_cast<uint8_t>(values[9]);
	return true;
}

void writeRule(const PeakShaving& limits, Text& out)
{
	out.addFormat("%ld %ld", static_cast<long>(limits.buy), static_cast<long>(limits.sell));
}

void writeRule(const TimingRule& rule, Text& out)
{
	out.addFormat("%u", rule.slot);
	writePart(rule.charge, out);
	writePart(rule.discharge, out);
}

void writeRule(const TimeOfUseRule& rule, Text& out)
{
	char days[8] = "";
	size_t count = 0;
	for(unsigned day = 0; day < 7; day++)
		if(rule.weekdays >> day & 1)
			days[count++] = static_cast<char>('1' + day);
	days[count] = 0;
	out.addFormat("%u %s %02u:%02u-%02u:%02u %u %ld %02u-%02u %02u-%02u %s", rule.slot, rule.on ? "on" : "off", rule.from.hour, rule.from.minute,
		rule.to.hour, rule.to.minute, rule.target, static_cast<long>(rule.watts), rule.first.month, rule.first.day, rule.last.month, rule.last.day,
		count ? days : "0");
}

bool parseRule(const char* text, PeakShaving& limits)
{
	Reader in(text);
	PeakShaving found;
	found.buy = in.number();
	in.expect(' ');
	found.sell = in.number();
	return accept(text, in, found, limits);
}

bool parseRule(const char* text, TimingRule& rule)
{
	Reader in(text);
	TimingRule found;
	found.slot = in.small();
	found.charge = readPart(in);
	found.discharge = readPart(in);
	return accept(text, in, found, rule);
}

bool parseRule(const char* text, TimeOfUseRule& rule)
{
	Reader in(text);
	TimeOfUseRule found;
	found.slot = in.small();
	in.expect(' ');
	found.on = in.onOrOff();
	in.expect(' ');
	found.from = in.time();
	in.expect('-');
	found.to = in.time();
	in.expect(' ');
	found.target = in.small();
	in.expect(' ');
	found.watts = in.number();
	in.expect(' ');
	found.first = in.day();
	in.expect(' ');
	found.last = in.day();
	in.expect(' ');
	found.weekdays = in.weekdays();
	return accept(text, in, found, rule);
}

}
