#pragma once

#include "profile.h"

namespace inverter {

// The common values of one inverter as plain numbers
class Readings
{
public:
	Readings(const Profile& profile, const RegisterStore& registers) : profile(profile), registers(registers) {}

	// False while unknown
	bool get(Metric metric, double& value) const;
	bool battery(BatteryFacts& facts) const { return profile.readBattery(registers, facts); }

private:
	const Profile& profile;
	const RegisterStore& registers;
};

// Values no inverter reports, calculated from those it does. Once here, so that the web page and Home Assistant agree.
struct DerivedSensor
{
	Metric metric;
	bool (*calculate)(const Readings& readings, double& value);
	uint8_t decimals;
};

Span<DerivedSensor> derivedSensors();
bool readDerived(const DerivedSensor& sensor, const Readings& readings, int32_t& value);

}
