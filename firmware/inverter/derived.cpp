#include "derived.h"

#include <math.h>

namespace inverter {

namespace {

constexpr double LeastEnergy = 0.1;		// kWh; shares of less say nothing
constexpr double LeastPower = 50;		// W; time estimates from less are noise
constexpr double LongestTime = 5999;	// minutes, 99:59
constexpr double LeastVolts = 40;

double limit(double value, double low, double high)
{
	return value < low ? low : value > high ? high : value;
}

// The share of `whole` that is not `part`, in %
bool shareWithout(const Readings& readings, Metric whole, Metric part, double& value)
{
	double all, other;
	if(!readings.get(whole, all) || !readings.get(part, other) || all < LeastEnergy)
		return false;
	value = limit((all - other) / all * 100, 0, 100);
	return true;
}

bool selfSufficiency(const Readings& readings, double& value)
{
	return shareWithout(readings, Metric::LoadToday, Metric::ImportToday, value);
}

bool selfConsumption(const Readings& readings, double& value)
{
	return shareWithout(readings, Metric::SolarToday, Metric::ExportToday, value);
}

// Both batteries together, where there are two
bool batteryPower(const Readings& readings, double& power)
{
	double second;
	if(!readings.get(Metric::BatteryPower, power))
		return false;
	if(readings.get(Metric::Battery2Power, second))
		power += second;
	return true;
}

bool batteryCharge(const Readings& readings, double& charge)
{
	double second;
	if(!readings.get(Metric::BatteryCharge, charge))
		return false;
	if(readings.get(Metric::Battery2Charge, second))
		charge = (charge + second) / 2;
	return true;
}

// One direction of a power that has two
template <bool (*Power)(const Readings&, double&), int Sign>
bool oneWay(const Readings& readings, double& value)
{
	if(!Power(readings, value))
		return false;
	value = value * Sign > 0 ? value * Sign : 0;
	return true;
}

bool gridPower(const Readings& readings, double& power)
{
	return readings.get(Metric::GridPower, power);
}

bool inverterLoss(const Readings& readings, double& value)
{
	double solar, battery, output;
	if(!readings.get(Metric::PvPower, solar) || !batteryPower(readings, battery) || !readings.get(Metric::InverterPower, output))
		return false;
	value = limit(solar - battery - output, 0, solar + fabs(battery) + fabs(output));
	return true;
}

// kWh from empty to full, as the battery is today
bool capacity(const Readings& readings, double& value)
{
	BatteryFacts facts;
	double volts, health;
	if(!readings.battery(facts) || !readings.get(Metric::BatteryVoltage, volts) || !readings.get(Metric::BatteryHealth, health))
		return false;
	if(facts.ratedVolts > 0)
		volts = facts.ratedVolts;
	if(facts.ampereHours <= 0 || volts < LeastVolts || health <= 0 || health > 100)
		return false;
	value = facts.ampereHours * volts * health / 100 / 1000;
	return true;
}

bool reserve(const Readings& readings, double& value)
{
	BatteryFacts facts;
	if(!readings.battery(facts))
		return false;
	value = facts.reserve;
	return true;
}

// Minutes to move the charge between two levels
double timeFor(double percent, double kilowattHours, double watts)
{
	return limit(percent / 100 * kilowattHours * 1000 / watts * 60, 0, LongestTime);
}

// To full while charging, to the reserve while discharging
bool batteryMinutes(const Readings& readings, double& value)
{
	double power, charge, energy, lowest;
	if(!batteryPower(readings, power) || !batteryCharge(readings, charge) || !capacity(readings, energy) || !reserve(readings, lowest))
		return false;
	if(fabs(power) < LeastPower)
		return false;
	value = power > 0 ? timeFor(100 - charge, energy, power) : timeFor(charge - lowest, energy, -power);
	return true;
}

// How long the battery would carry the present use without the grid
bool backupMinutes(const Readings& readings, double& value)
{
	BatteryFacts facts;
	double home, charge, energy;
	if(!readings.battery(facts) || !readings.get(Metric::LoadPower, home) || !batteryCharge(readings, charge) || !capacity(readings, energy))
		return false;
	if(home < LeastPower)
		return false;
	value = timeFor(charge - facts.backupReserve, energy, home);
	return true;
}

bool phaseImbalance(const Readings& readings, double& value)
{
	double first, second, third;
	if(!readings.get(Metric::L1Power, first) || !readings.get(Metric::L2Power, second) || !readings.get(Metric::L3Power, third))
		return false;
	value = fmax(first, fmax(second, third)) - fmin(first, fmin(second, third));
	return true;
}

constexpr DerivedSensor Sensors[] = {
	{ Metric::SelfSufficiency, selfSufficiency, 0 },
	{ Metric::SelfConsumption, selfConsumption, 0 },
	{ Metric::GridImportPower, oneWay<gridPower, -1>, 0 },
	{ Metric::GridExportPower, oneWay<gridPower, 1>, 0 },
	{ Metric::BatteryChargePower, oneWay<batteryPower, 1>, 0 },
	{ Metric::BatteryDischargePower, oneWay<batteryPower, -1>, 0 },
	{ Metric::InverterLoss, inverterLoss, 0 },
	{ Metric::BatteryCapacity, capacity, 1 },
	{ Metric::BatteryReserve, reserve, 0 },
	{ Metric::BatteryMinutes, batteryMinutes, 0 },
	{ Metric::BackupMinutes, backupMinutes, 0 },
	{ Metric::PhaseImbalance, phaseImbalance, 0 },
};

}

bool Readings::get(Metric metric, double& value) const
{
	for(const Sensor& sensor : profile.sensors())
	{
		int32_t raw;
		if(sensor.metric != metric)
			continue;
		if(!readSensor(sensor, registers, raw))
			return false;
		value = raw;
		for(uint8_t i = 0; i < sensor.decimals; i++)
			value /= 10;
		return true;
	}
	return false;
}

Span<DerivedSensor> derivedSensors() { return Sensors; }

bool readDerived(const DerivedSensor& sensor, const Readings& readings, int32_t& value)
{
	double exact;
	if(!sensor.calculate(readings, exact))
		return false;
	for(uint8_t i = 0; i < sensor.decimals; i++)
		exact *= 10;
	value = static_cast<int32_t>(floor(exact + 0.5));
	return true;
}

}
