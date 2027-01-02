#include "controls.h"

#include "control/control_commands.h"

#include <string.h>

namespace inverter {

const Setting* Controls::settingOf(const char* key) const
{
	return monitor.profile() ? findSetting(monitor.profile()->settings(), key) : nullptr;
}

const SettingControl* Controls::of(const char* key) const { return settingOf(key) ? &setting : sofar.of(key); }

bool Controls::execute(const char* key, const char* value, Origin by)
{
	battery.writeTurn().setOrigin(by);
	if(settingOf(key))
	{
		if(!setting.change(key, value))
			return false;
		states.cancel();	// the owner's is the later order
		return true;
	}
	if(sofar.of(key))
		return sofar.execute(key, value);
	if(!strcmp(key, "forget_before"))
		return !strcmp(value, "yes") && states.forget();
	if(!strcmp(key, ReadingIntervalKey))
	{
		ReadingPace pace;
		if(!parsePace(value, pace))
			return false;
		monitor.setPace(pace);	// drv_inverter.cpp stores it
		return true;
	}
	if(!strcmp(key, "experimental"))
		return tryOut(value);
	const ControlSettings before = battery.settings();
	ControlSettings settings = before;
	if(!applyCommand(key, value, settings) || (monitor.profile() && settings.mode != before.mode && !offersMode(*monitor.profile(), settings, settings.mode)))
		return false;
	const bool isRepeated = settings == before && report().condition != ControlReport::Condition::Stopped;
	battery.apply(settings);
	if(!isRepeated)
		states.ordered(!strcmp(key, "battery_mode") && settings.mode == BatteryMode::Monitor);
	if(!settings.enabled)
	{
		sofar.cancel();
		setting.cancel();
		states.cancel();
	}
	return true;
}

// Either way nothing is saved at first: battery saver ends and brings back what it changed, or waits until the owner chooses it
bool Controls::tryOut(const char* value)
{
	ControlSettings settings = battery.settings();
	const bool wanted = !strcmp(value, "on");
	if((!wanted && strcmp(value, "off")) || (wanted && (!settings.enabled || !states.canBeTried())))
		return false;
	settings.experimentFor = wanted ? experimentOf(*monitor.profile()) : 0;
	if(settings == battery.settings())
		return true;
	settings.mode = BatteryMode::Monitor;
	battery.apply(settings);
	states.ordered(false);
	return true;
}

bool Controls::isChanging() const { return !setting.isIdle() || sofar.isChanging(); }

void Controls::tick(Millis now)
{
	sofar.tick(now);
	setting.tick(now);
	battery.tick(now);
	states.tick(now, !setting.isIdle());
}

ControlReport Controls::report() const
{
	ControlReport report = battery.report();
	states.amend(report);
	return report;
}

void Controls::writeReport(Text& out) const
{
	writeBatteryControl(battery.settings(), report(), monitor, out);
	sofar.writeReport(out);
	if(monitor.writeRefusal())
		out.addFormat(",\"refusal\":%u", static_cast<unsigned>(monitor.writeRefusal()));
	if(setting.lastKey())
		out.addFormat(",\"setting\":\"%s\"", setting.lastKey());
	if(resultName(setting.result()))
		out.addFormat(",\"setting_request\":\"%s\"", resultName(setting.result()));
	out.add("}");
}

}
