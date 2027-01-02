#pragma once

#include "../stored_line.h"
#include "battery_control.h"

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
// Those that this inverter goes by. All, until battery control knows better
Span<NumberSetting> numberSettings(const Profile& profile);
bool hasBatteryControl(const Profile& profile);
// Inverters without a window have only battery saver
bool offersMode(const Profile& profile, BatteryMode mode);

// Changes one setting: "control" (on, off), "battery_mode" (a name), or a number. False, and nothing changed, for anything
// that is not exactly right or does not fit the other settings.
bool applyCommand(const char* key, const char* value, ControlSettings& settings);

// One line for storing, with a checksum. Anything that is not exactly what writeSettings() makes gives the defaults, which
// means off, and false.
void writeSettings(const ControlSettings& settings, Text& out);
bool parseSettings(const char* text, ControlSettings& settings);

// How often the power values are read, in seconds
constexpr const char* ReadingIntervalKey = "reading_interval";

// The members about the battery and the logger's own settings, without the brace at the end. With battery control also the
// modes and numbers that this inverter offers, for the web page
void writeBatteryControl(const ControlSettings& settings, const ControlReport& report, const Monitor& monitor, Text& out);

}
