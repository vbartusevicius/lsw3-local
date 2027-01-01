#pragma once

#include "text.h"
#include "types.h"

namespace inverter {

// A setting that is one register of the inverter, or some bits of one. Each profile lists those its owner may change, and nothing
// else can be written that way. So a new one is a line in the profile's table, and a cell of a section that names it.
struct Setting
{
	enum class Kind : uint8_t
	{
		Choice,	// one of the names in `options`, the first for `lowest`
		Number,
		Time,	// hour × 100 + minute, in steps of 5 minutes. As text HH:MM
		Days,	// bits from Monday. As text the numbers of the days, such as 12345
	};

	static constexpr size_t LongestValue = 23;	// as text

	const char* key;		// for commands, up to 23 characters
	const char* name;
	Kind kind;
	uint16_t address;
	uint8_t shift;
	uint8_t bits;
	uint16_t lowest;
	uint16_t highest;
	const char* unit;				// only of a number
	const char* const* options;		// only of a choice

	// The register with the new value, and with its other bits as they were. False for anything that is not exactly right.
	bool change(const char* text, uint16_t before, uint16_t& after) const;
	// Turns something on or off
	bool isSwitch() const { return kind == Kind::Choice && highest - lowest == 1; }
	uint16_t valueIn(uint16_t content) const { return static_cast<uint16_t>(content >> shift & mask()); }
	// The value as change() takes it. Nothing for one that is out of range.
	void writeValue(uint16_t content, Text& out) const;

private:
	uint16_t mask() const { return static_cast<uint16_t>((1u << bits) - 1); }
	bool parse(const char* text, uint16_t& value) const;
};

// The owner changes this one where the page shows the inverter's mode
constexpr const char* ModeSetting = "inverter_mode";

const Setting* findSetting(Span<Setting> settings, const char* key);

class Monitor;
// For the page: how one can be changed, and its present value. Nothing when that is not known.
bool writeSetting(const Monitor& monitor, size_t index, const char* separator, Text& out);

}
