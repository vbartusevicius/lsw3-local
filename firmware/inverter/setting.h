#pragma once

#include "register_store.h"
#include "text.h"
#include "types.h"

namespace inverter {

// A setting that is one register of the inverter, some bits of one, or a number over two. Each profile lists those its owner may change, and nothing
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

	enum class Layout : uint8_t
	{
		OneRegister,
		HighFirst,	// two registers, the one with the high bits comes first
		LowFirst,
	};

	static constexpr size_t LongestValue = 23;	// as text
	static constexpr size_t MostRegisters = 2;

	const char* key;		// for commands, up to 23 characters
	const char* name;
	Kind kind;
	uint16_t address;
	uint8_t shift;
	uint8_t bits;
	int32_t lowest;		// below 0: the inverter keeps it with a sign
	int32_t highest;
	const char* unit;				// only of a number
	const char* const* options;		// only of a choice
	const char* const* about = nullptr;	// what each option does, when the names do not tell
	bool isOneOfMany = false;			// like those of each time slot: Home Assistant does not show it until it is enabled there
	Layout layout = Layout::OneRegister;

	uint8_t registers() const { return layout == Layout::OneRegister ? 1 : 2; }
	// What its registers hold together. False while that is not known.
	bool load(const RegisterStore& store, uint32_t& content) const;
	// The same from the registers themselves, in their order
	uint32_t join(const uint16_t (&parts)[MostRegisters]) const;
	// The part of it for one of them
	uint16_t part(uint32_t content, size_t index) const { return static_cast<uint16_t>(content >> shiftOf(index)); }
	// The content with the new value, and with its other bits as they were. False for anything that is not exactly right.
	bool change(const char* text, uint32_t before, uint32_t& after) const;
	// The value as change() takes it. Nothing for what is no time, no day or none of the options.
	void writeValue(uint32_t content, Text& out) const { writeNumber(value(content), out); }
	void writeNumber(int32_t value, Text& out) const;
	int32_t value(uint32_t content) const;

private:
	unsigned shiftOf(size_t index) const { return layout != Layout::OneRegister && (layout == Layout::HighFirst) == (index == 0) ? 16 : 0; }
	uint32_t mask() const { return UINT32_MAX >> (32 - bits); }
	bool parse(const char* text, int32_t& value) const;
};

// The owner changes this one where the page shows the inverter's mode
constexpr const char* ModeSetting = "inverter_mode";

const Setting* findSetting(Span<Setting> settings, const char* key);

class Monitor;
constexpr size_t LongestSetting = 640;	// as writeSetting() writes it
// For the page: how one can be changed, and its present value. Nothing when that is not known.
bool writeSetting(const Monitor& monitor, size_t index, const char* separator, Text& out);
// As change() takes it. False while it is not known or out of range.
bool writeSettingValue(const Monitor& monitor, const Setting& setting, Text& out);
// The values of all that are known, as one JSON object. Empty while there is no inverter
void writeSettingValues(const Monitor& monitor, Text& out);

}
