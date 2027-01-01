#pragma once

#include "../stored_line.h"
#include "setting_control.h"

namespace inverter {

// A setting that is a whole number, as commands, reports and Home Assistant call it
struct NumberSetting
{
	const char* key;
	const char* name;
	const char* unit;
	int32_t lowest;
	int32_t highest;
	int32_t step;	// only a hint for buttons; every whole number is fine
	int32_t (*get)(const ControlSettings& settings);
	void (*set)(ControlSettings& settings, int32_t value);
};
Span<NumberSetting> numberSettings();

// Changes one setting: "control" (on, off), "battery_mode" (a name), or a number. False, and nothing changed, for anything
// that is not exactly right or does not fit the other settings.
bool applyCommand(const char* key, const char* value, ControlSettings& settings);

struct StorageModeName
{
	StorageMode mode;
	const char* name;
};
Span<StorageModeName> storageModeNames();
// "export_limit" with whole watts, "export_limit_on" with on or off. False when it was refused, or is another key.
bool commandExportLimit(const char* key, const char* value, ExportLimitControl& limit);
// "peak_shaving", "timing" and "time_of_use" with what schedule.h describes, "peak_shaving_buy" and "peak_shaving_sell" with watts, and "timing_slot" and "time_of_use_slot" with a
// number. False when it was refused, or is another key.
bool commandSchedule(const char* key, const char* value, ScheduleControl& schedule);
bool parseStorageMode(const char* name, StorageMode& mode);

// One line for storing, with a checksum. Anything that is not exactly what writeSettings() makes gives the defaults, which
// means off, and false.
void writeSettings(const ControlSettings& settings, Text& out);
bool parseSettings(const char* text, ControlSettings& settings);

// All rules that the inverter has shown, as one JSON object with a list for each kind. null for one that was not seen.
constexpr size_t LongestRules = 1024;
void writeRules(const ScheduleControl& schedule, Text& out);

// How often the power values are read, in seconds
constexpr const char* ReadingIntervalKey = "reading_interval";

// Everything about control as one JSON object. Unknown members are left out.
void writeControl(const BatteryControl& battery, const StorageModeControl& storage, const ExportLimitControl& exportLimit,
	const ScheduleControl& schedule, const InverterSettingControl& setting, const Monitor& monitor, Text& out);

}
