#include "control_settings.h"

#include <string.h>

namespace inverter {

namespace {

const char* const Names[] = { "monitor", "auto", "battery_saver", "charge", "standby" };
constexpr uint8_t ModeCount = sizeof(Names) / sizeof(Names[0]);

bool isWithin(int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; }

}

const char* modeName(BatteryMode mode)
{
	const uint8_t index = static_cast<uint8_t>(mode);
	return index < ModeCount ? Names[index] : Names[0];
}

bool parseMode(const char* name, BatteryMode& mode)
{
	for(uint8_t i = 0; name && i < ModeCount; i++)
	{
		if(strcmp(name, Names[i]))
			continue;
		mode = static_cast<BatteryMode>(i);
		return true;
	}
	return false;
}

bool ControlSettings::isValid() const
{
	const int32_t most = MostWatts;
	return static_cast<uint8_t>(mode) < ModeCount
		&& isWithin(chargePower, -most, most)
		&& isWithin(autoLimit, LeastAutoLimit, most)
		&& isWithin(saverMaxPower, 0, most)
		&& isWithin(topUpPower, 0, saverMaxPower)
		&& chargeFloor <= HighestFloor
		&& isWithin(chargeTarget, chargeFloor + LeastTopUp, 100);
}

bool ControlSettings::operator==(const ControlSettings& other) const
{
	return enabled == other.enabled && mode == other.mode && chargePower == other.chargePower && autoLimit == other.autoLimit
		&& saverMaxPower == other.saverMaxPower && chargeFloor == other.chargeFloor && chargeTarget == other.chargeTarget
		&& topUpPower == other.topUpPower && experimentFor == other.experimentFor;
}

bool fixedWindow(const ControlSettings& settings, BatteryWindow& window)
{
	switch(settings.mode)
	{
		case BatteryMode::Auto:
			window = { -settings.autoLimit, settings.autoLimit };
			return true;
		case BatteryMode::Charge:
			window = { settings.chargePower, settings.chargePower };
			return true;
		case BatteryMode::Standby:
			window = { 0, 0 };
			return true;
		case BatteryMode::Monitor:
		case BatteryMode::BatterySaver:
			break;
	}
	return false;
}

}
