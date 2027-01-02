#pragma once

#include "../setting.h"

namespace inverter {

// Something this firmware may write to an inverter. The constructor is protected: one is made from a setting that a profile lists, or by the
// write class of a family, which has one function for each kind. Monitor::takes() then asks the profile whether it is one of its own.
class ControlWrite
{
public:
	static constexpr size_t MaxRegisters = 16;

	// One of the settings that a profile lists. The monitor takes it only for an inverter with that profile. False, and nothing changed, when
	// the value is out of range.
	static bool setting(const Setting& setting, const char* text, uint32_t before, ControlWrite& write);

	ControlWrite() = default;	// empty, and refused everywhere

	// nullptr for what the write class of a family made
	const Setting* ofSetting() const { return source; }
	bool isEmpty() const { return !count; }
	uint16_t start() const { return first; }
	uint8_t size() const { return count; }
	// The registers that then hold what was written. A rule has one more, which starts saving and then tells how that went.
	uint8_t kept() const { return static_cast<uint8_t>(count - saves); }
	bool hasResult() const { return saves; }
	uint16_t value(size_t index) const { return values[index]; }
	// A rule, or which one is shown. Other registers than the written ones change with it.
	bool isAboutRules() const { return rules; }
	// Only which rule is shown. Repeating that changes nothing else.
	bool isRuleChoice() const { return isAboutRules() && count == 1; }
	bool operator==(const ControlWrite& other) const;

protected:
	enum class About : uint8_t { Itself, Rules };
	ControlWrite(uint16_t first, uint8_t count, About about = About::Itself) : first(first), count(count), rules(about == About::Rules) {}
	void put(size_t index, uint16_t value) { values[index] = value; }
	void put32(size_t index, int32_t value);
	void save();

private:
	uint16_t first = 0;
	uint8_t count = 0;
	bool saves = false;
	bool rules = false;
	const Setting* source = nullptr;
	uint16_t values[MaxRegisters] = {};
};

}
