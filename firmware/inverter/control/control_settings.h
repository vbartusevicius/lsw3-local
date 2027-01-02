#pragma once

#include <stdint.h>

namespace inverter {

enum class BatteryMode : uint8_t { Monitor, Auto, BatterySaver, Charge, Standby };

// The names people and Home Assistant use
const char* modeName(BatteryMode mode);
// Exact names only: "chargeX" is refused, not guessed
bool parseMode(const char* name, BatteryMode& mode);

// The battery power to stay within, positive while charging
struct BatteryWindow
{
	int32_t lowest;
	int32_t highest;

	bool operator==(const BatteryWindow& other) const { return lowest == other.lowest && highest == other.highest; }
	bool operator!=(const BatteryWindow& other) const { return !(*this == other); }
};

// Between which charge levels battery saver tops up, and how
struct SaverLimits
{
	uint8_t floor;		// %
	uint8_t target;		// %
	int32_t topUpPower;	// W

	bool operator==(const SaverLimits& other) const { return floor == other.floor && target == other.target && topUpPower == other.topUpPower; }
};

// What the owner wants. Nothing is written with the defaults.
struct ControlSettings
{
	static constexpr int32_t MostWatts = 20000;
	static constexpr int32_t LeastAutoLimit = 100;
	static constexpr uint8_t HighestFloor = 95;
	static constexpr uint8_t LeastTopUp = 5;	// % between floor and target, so that it does not start and stop all the time

	bool enabled = false;
	BatteryMode mode = BatteryMode::Monitor;
	int32_t chargePower = 0;		// negative discharges
	int32_t autoLimit = 16384;
	int32_t saverMaxPower = 20000;
	uint8_t chargeFloor = 60;		// battery saver tops up from this charge in %, 0 = never
	uint8_t chargeTarget = 85;		// and up to this one
	int32_t topUpPower = 2000;		// 0 = from the sun only
	uint16_t experimentFor = 0;		// what the owner wants to try was only for this family, see experimentOf(). 0 = nothing

	bool isValid() const;
	bool writes() const { return enabled && mode != BatteryMode::Monitor; }
	SaverLimits saverLimits() const { return { chargeFloor, chargeTarget, topUpPower }; }
	bool operator==(const ControlSettings& other) const;
};

// False for the modes whose window is not fixed: monitor has none, and battery saver finds its own
bool fixedWindow(const ControlSettings& settings, BatteryWindow& window);

}
