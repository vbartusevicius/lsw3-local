#include "controls.h"

#include "control/control_commands.h"

#include <string.h>

namespace inverter {

const Setting* Controls::settingOf(const char* key) const
{
	return monitor.profile() ? findSetting(monitor.profile()->settings(), key) : nullptr;
}

const SettingControl* Controls::of(const char* key) const { return settingOf(key) ? &setting : sofar.of(key); }

bool Controls::execute(const char* key, const char* value)
{
	if(settingOf(key))
		return setting.change(key, value);
	if(sofar.of(key))
		return sofar.execute(key, value);
	if(!strcmp(key, ReadingIntervalKey))
	{
		ReadingPace pace;
		if(!parsePace(value, pace))
			return false;
		monitor.setPace(pace);	// drv_inverter.cpp stores it
		return true;
	}
	ControlSettings settings = battery.settings();
	if(!applyCommand(key, value, settings))
		return false;
	battery.apply(settings);
	if(!settings.enabled)
	{
		sofar.cancel();
		setting.cancel();
	}
	return true;
}

bool Controls::isChanging() const { return !setting.isIdle() || sofar.isChanging(); }

void Controls::tick(Millis now)
{
	sofar.tick(now);
	setting.tick(now);
	battery.tick(now);
}

void Controls::writeReport(Text& out) const
{
	writeBatteryControl(battery, monitor, out);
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
