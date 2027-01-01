#pragma once

#include "../setting.h"
#include "schedule.h"

namespace inverter {

enum class StorageMode : uint8_t
{
	// Off-grid (5) and generator (6) are left out on purpose: they can disconnect the house from the grid
	SelfUse = 0, TimeOfUse = 1, Timing = 2, Passive = 3, PeakShaving = 4, ExportFirst = 7,
};

enum class TimeoutAction : uint8_t { Standby = 0, PreviousMode = 1 };

// Something this firmware may write to an inverter. There is no way to make one for any other register, or outside these
// limits: the constructor is private, and each kind has its own function. All are for Sofar G3, except setting().
class ControlWrite
{
public:
	static constexpr int32_t MostWatts = 20000;
	static constexpr uint16_t ShortestTimeout = 300, LongestTimeout = 21600;	// seconds
	static constexpr int32_t ExportLimitStep = 100;	// W
	static constexpr size_t MaxRegisters = 16;

	// Each returns false, and changes nothing, when a value is out of range.

	// The battery power to stay within, positive while charging. Only works in passive mode.
	static bool passiveWindow(int32_t lowest, int32_t highest, ControlWrite& write);
	static bool storageMode(StorageMode mode, ControlWrite& write);
	// What happens to a passive window when nobody renews it. 0 seconds: it stays forever.
	static bool passiveTimeout(uint16_t seconds, TimeoutAction action, ControlWrite& write);
	static bool exportLimit(bool enabled, int32_t watts, ControlWrite& write);

	// Limits and rules for the inverter's own modes. A rule goes to the slot it names.
	static bool peakShaving(const PeakShaving& limits, ControlWrite& write);
	static bool timingRule(const TimingRule& rule, ControlWrite& write);
	static bool timeOfUseRule(const TimeOfUseRule& rule, ControlWrite& write);
	// Which of its rules the inverter shows in its registers
	static bool timingSlot(uint8_t slot, ControlWrite& write);
	static bool timeOfUseSlot(uint8_t slot, ControlWrite& write);

	// One of the settings that a profile lists. The monitor takes it only for an inverter with that profile.
	static bool setting(const Setting& setting, const char* text, uint32_t before, ControlWrite& write);

	ControlWrite() = default;	// empty, and refused everywhere

	// nullptr for the kinds of Sofar G3
	const Setting* ofSetting() const { return source; }
	bool isEmpty() const { return !count; }
	uint16_t start() const { return first; }
	uint8_t size() const { return count; }
	// The registers that then hold what was written. A rule has one more, which starts saving and then tells how that went.
	uint8_t kept() const { return static_cast<uint8_t>(count - saves); }
	bool hasResult() const { return saves; }
	uint16_t value(size_t index) const { return values[index]; }
	// A rule, or which one is shown. Other registers than the written ones change with it.
	bool isAboutRules() const;
	// Only which rule is shown. Repeating that changes nothing else.
	bool isRuleChoice() const { return isAboutRules() && count == 1; }
	bool operator==(const ControlWrite& other) const;

private:
	ControlWrite(uint16_t first, uint8_t count) : first(first), count(count) {}
	void put32(size_t index, int32_t value);
	void save();

	uint16_t first = 0;
	uint8_t count = 0;
	bool saves = false;
	const Setting* source = nullptr;
	uint16_t values[MaxRegisters] = {};
};

}
