#pragma once

#include "control/battery_control.h"
#include "control/setting_control.h"
#include "control/state_saver.h"
#include "profiles/sofar_g3/control.h"

namespace inverter {

constexpr size_t LongestRules = 1024;	// as writeRules() writes them

// Everything that can be changed, by the names that commands have. A family whose profile is not enough for that, because its control needs
// a state, is added here.
class Controls
{
public:
	explicit Controls(Monitor& monitor) : battery(monitor), setting(battery, monitor), states(battery, monitor), sofar(battery, monitor), monitor(monitor) {}

	// False when it was refused, or there is no such key. `by` is only for the record
	bool execute(const char* key, const char* value, Origin by = Origin::Logger);
	// The inverter is still busy with an earlier one
	bool isChanging() const;
	// What changes the inverter's setting with this key. nullptr for a setting of the logger
	const SettingControl* of(const char* key) const;
	// Call about once a second, from the thread that runs the monitor or while it cannot run
	void tick(Millis now);

	// How battery control is going, whichever way this inverter has
	ControlReport report() const;
	// Everything about control as one JSON object. Unknown members are left out.
	void writeReport(Text& out) const;
	void writeRules(Text& out) const { inverter::writeRules(sofar.schedule, out); }

	BatteryControl battery;
	InverterSettingControl setting;
	StateSaver states;
	SofarG3Control sofar;

private:
	const Setting* settingOf(const char* key) const;
	bool tryOut(const char* value);

	Monitor& monitor;
};

}
