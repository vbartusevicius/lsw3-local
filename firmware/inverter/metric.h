#pragma once

#include "types.h"

namespace inverter {

// Everything we can publish, the same for every inverter. Keys end up in Home Assistant: never rename one.
// Signs: battery power is positive while charging, grid power is positive while exporting.
enum class Metric : uint8_t
{
	PvPower, LoadPower, GridPower, BatteryPower, BatteryCharge, InverterPower,
	SolarToday, SolarTotal, LoadToday, LoadTotal, ImportToday, ImportTotal, ExportToday, ExportTotal,
	ChargeToday, ChargeTotal, DischargeToday, DischargeTotal,
	Pv1Voltage, Pv1Current, Pv1Power, Pv2Voltage, Pv2Current, Pv2Power,
	GridFrequency, L1Voltage, L1Current, L1Power, L2Voltage, L2Current, L2Power, L3Voltage, L3Current, L3Power,
	BatteryVoltage, BatteryCurrent, BatteryTemperature, BatteryHealth, BatteryCycles, BatteryChargeLimit, BatteryDischargeLimit,
	Battery2Power, Battery2Charge,
	InverterTemperature, HeatsinkTemperature, PvInsulation,
	// Calculated here, see derived.cpp
	SelfSufficiency, SelfConsumption, GridImportPower, GridExportPower, BatteryChargePower, BatteryDischargePower,
	InverterLoss, BatteryCapacity, BatteryReserve, BatteryMinutes, BackupMinutes, PhaseImbalance,
	Count
};

struct MetricInfo
{
	const char* key;
	const char* name;
	const char* unit;
	const char* deviceClass;
	const char* stateClass;
};

const MetricInfo& describe(Metric metric);

}
