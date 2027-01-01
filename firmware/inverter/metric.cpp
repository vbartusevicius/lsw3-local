#include "metric.h"

namespace inverter {

namespace {

constexpr MetricInfo power(const char* key, const char* name) { return { key, name, "W", "power", "measurement" }; }
constexpr MetricInfo energy(const char* key, const char* name) { return { key, name, "kWh", "energy", "total_increasing" }; }
constexpr MetricInfo voltage(const char* key, const char* name) { return { key, name, "V", "voltage", "measurement" }; }
constexpr MetricInfo current(const char* key, const char* name) { return { key, name, "A", "current", "measurement" }; }
constexpr MetricInfo charge(const char* key, const char* name) { return { key, name, "%", "battery", "measurement" }; }
constexpr MetricInfo celsius(const char* key, const char* name)
{
	return { key, name, "\xC2\xB0" "C", "temperature", "measurement" };
}

constexpr MetricInfo Infos[] = {
	power("pv_power", "Solar power"),
	power("load_power", "Home power"),
	power("grid_power", "Grid power"),
	power("battery_power", "Battery power"),
	charge("battery_soc", "Battery charge"),
	power("inverter_power", "Inverter power"),
	energy("solar_today", "Solar today"),
	energy("solar_total", "Solar total"),
	energy("load_today", "Home today"),
	energy("load_total", "Home total"),
	energy("import_today", "Grid import today"),
	energy("import_total", "Grid import total"),
	energy("export_today", "Grid export today"),
	energy("export_total", "Grid export total"),
	energy("charge_today", "Battery charge today"),
	energy("charge_total", "Battery charge total"),
	energy("discharge_today", "Battery discharge today"),
	energy("discharge_total", "Battery discharge total"),
	voltage("pv1_voltage", "PV1 voltage"),
	current("pv1_current", "PV1 current"),
	power("pv1_power", "PV1 power"),
	voltage("pv2_voltage", "PV2 voltage"),
	current("pv2_current", "PV2 current"),
	power("pv2_power", "PV2 power"),
	{ "grid_frequency", "Grid frequency", "Hz", "frequency", "measurement" },
	voltage("l1_voltage", "L1 voltage"),
	current("l1_current", "L1 inverter current"),
	power("l1_power", "L1 grid power"),
	voltage("l2_voltage", "L2 voltage"),
	current("l2_current", "L2 inverter current"),
	power("l2_power", "L2 grid power"),
	voltage("l3_voltage", "L3 voltage"),
	current("l3_current", "L3 inverter current"),
	power("l3_power", "L3 grid power"),
	voltage("battery_voltage", "Battery voltage"),
	current("battery_current", "Battery current"),
	celsius("battery_temperature", "Battery temperature"),
	{ "battery_soh", "Battery health", "%", nullptr, "measurement" },
	{ "battery_cycles", "Battery cycles", nullptr, nullptr, "total_increasing" },
	current("battery_charge_limit", "Battery charge limit"),
	current("battery_discharge_limit", "Battery discharge limit"),
	power("battery2_power", "Battery 2 power"),
	charge("battery2_soc", "Battery 2 charge"),
	celsius("inverter_temperature", "Inverter temperature"),
	celsius("heatsink_temperature", "Heatsink temperature"),
	{ "pv_insulation", "PV insulation", "k\xCE\xA9", nullptr, "measurement" },
	{ "self_sufficiency", "Self-sufficiency today", "%", nullptr, "measurement" },
	{ "self_consumption", "Self-consumption today", "%", nullptr, "measurement" },
	power("grid_import_power", "Grid import power"),
	power("grid_export_power", "Grid export power"),
	power("battery_charge_power", "Battery charge power"),
	power("battery_discharge_power", "Battery discharge power"),
	power("inverter_loss", "Inverter loss"),
	{ "battery_capacity", "Battery capacity", "kWh", "energy_storage", "measurement" },
	{ "battery_reserve", "Battery reserve", "%", nullptr, "measurement" },
	{ "battery_minutes", "Battery time left", "min", "duration", "measurement" },
	{ "backup_minutes", "Backup time", "min", "duration", "measurement" },
	power("phase_imbalance", "Phase imbalance"),
};
static_assert(sizeof(Infos) / sizeof(Infos[0]) == static_cast<size_t>(Metric::Count), "one entry for each metric");

}

const MetricInfo& describe(Metric metric)
{
	return Infos[static_cast<size_t>(metric)];
}

}
