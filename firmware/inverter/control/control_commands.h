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
// What ControlSettings::experimentFor has to be to allow one for this family. Never 0
uint16_t experimentOf(const Profile& profile);
// Battery saver without a window. Where nobody has tried it, only if the owner has turned that on
bool offersStates(const Profile& profile, const ControlSettings& settings);
bool hasBatteryControl(const Profile& profile, const ControlSettings& settings);
// Whether this kind of inverter has the mode at all. Without a window there is only battery saver
bool hasMode(const Profile& profile, BatteryMode mode);
// And whether the owner may choose it now
bool offersMode(const Profile& profile, const ControlSettings& settings, BatteryMode mode);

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
