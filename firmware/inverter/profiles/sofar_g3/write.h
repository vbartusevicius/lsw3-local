#pragma once

#include "../../control/control_write.h"
#include "schedule.h"

namespace inverter {

enum class StorageMode : uint8_t
{
	// Off-grid (5) and generator (6) are left out on purpose: they can disconnect the house from the grid
	SelfUse = 0, TimeOfUse = 1, Timing = 2, Passive = 3, PeakShaving = 4, ExportFirst = 7,
};

enum class TimeoutAction : uint8_t { Standby = 0, PreviousMode = 1 };

// What may be written to a Sofar G3, and nothing else
class SofarG3Write : public ControlWrite
{
public:
	static constexpr int32_t MostWatts = 20000;
	static constexpr uint16_t ShortestTimeout = 300, LongestTimeout = 21600;	// seconds
	static constexpr int32_t ExportLimitStep = 100;	// W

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

	// Whether it has the registers of one of these
	static bool isOneOf(const ControlWrite& write);

private:
	using ControlWrite::ControlWrite;
};

}
