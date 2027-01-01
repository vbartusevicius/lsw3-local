// Connects battery control to OpenBeken: the console, MQTT, Home Assistant, and a file that keeps the settings.
//
// Threads: commands come from the web server's threads and from the quick tick, which handles MQTT messages after it has
// given the driver mutex back. Everything else runs once a second in the main thread, with the mutex.

extern "C" {
#include "../new_common.h"
#include "../new_pins.h"
#include "../new_cfg.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../mqtt/new_mqtt.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
}

#include "drv_inverter.h"
#include "drv_inverter_control.h"
#include "drv_inverter_file.h"
#include "inverter/control/control_commands.h"
#include "inverter/control/control_entities.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

BatteryControl battery(Inverter_Monitor());
StorageModeControl storage(battery, Inverter_Monitor());
ExportLimitControl exportLimit(battery, Inverter_Monitor());
ScheduleControl schedule(battery, Inverter_Monitor());
InverterSettingControl setting(battery, Inverter_Monitor());

// The settings over a restart. Without a file, or with a damaged one, control is off.
class SettingsFile
{
public:
	ControlSettings load()
	{
		ControlSettings settings;
		const char* line = file.load();
		if(line[0] && !parseSettings(line, settings))
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the battery settings are damaged, control stays off");
		char buffer[LongestLine];
		file.standsFor(lineOf(settings, buffer));
		storedOn = settings.writes();
		return settings;
	}

	void everySecond(const ControlSettings& settings)
	{
		char buffer[LongestLine];
		// "Off" must not be forgotten when the power goes a moment later
		if(file.everySecond(lineOf(settings, buffer), storedOn && !settings.writes()))
			storedOn = settings.writes();
	}

private:
	static const char* lineOf(const ControlSettings& settings, char (&buffer)[LongestLine])
	{
		Text text(buffer, sizeof(buffer));
		writeSettings(settings, text);
		return buffer;
	}

	InverterFile file{"/battery.cfg"};
	bool storedOn = false;
};

int receiveCommand(obk_mqtt_request_t* request);

// OpenBeken reconnects to the broker for a new subscription, so there is none before control is on. It then stays until
// the restart: taking it away is not safe while the network thread may be using it.
class CommandTopic
{
public:
	void everySecond(bool on)
	{
		const bool isConnected = Main_HasMQTTConnected();
		const bool justConnected = isConnected && !connected;
		connected = isConnected;
		if(!on)
			return;
		char wanted[sizeof(topic)];
		snprintf(wanted, sizeof(wanted), "%s/inverter/set/", CFG_GetMQTTClientId());
		// OpenBeken drops all subscriptions when the MQTT settings change. Repeating an existing one does nothing.
		if(!strcmp(wanted, topic) && !justConnected)
			return;
		char all[sizeof(topic) + 1];
		snprintf(all, sizeof(all), "%s+", wanted);
		strcpy(topic, wanted);
		MQTT_RegisterCallback(topic, all, CallbackId, receiveCommand);
	}

	const char* keyOf(const char* received) const
	{
		const size_t length = strlen(topic);
		return length && !strncmp(received, topic, length) ? received + length : nullptr;
	}

private:
	static constexpr int CallbackId = 40;	// OpenBeken uses 0 to 8

	char topic[CGF_MQTT_CLIENT_ID_SIZE + 16] = {};
	bool connected = false;
};

// The messages about control, one at a time
class ControlMessages
{
public:
	void announceAgain()
	{
		announced = 0;
		sentState.stop();
	}

	bool sendNext(const char* prefix, const Device& device, char* buffer, size_t size)
	{
		const bool isOn = battery.settings().enabled;
		if(isOn != on)
		{
			on = isOn;
			toRemove = isOn ? 0 : (1u << controlEntityCount()) - 1;
			announceAgain();
			sayOff = !isOn;
		}
		if(on)
			return sendState(buffer, size, false) || announceNext(prefix, device, buffer, size);
		if(sayOff)
		{
			sayOff = !sendState(buffer, size, true);
			return true;
		}
		return removeNext(prefix);
	}

private:
	static constexpr Millis StatePeriod = 60000;

	// On a change, and once a minute
	bool sendState(char* buffer, size_t size, bool always)
	{
		Text text(buffer, size);
		writeControl(battery, storage, exportLimit, schedule, setting, Inverter_Monitor(), text);
		if(!text.fits())
			return false;
		const uint16_t mark = modbusCrc(reinterpret_cast<const uint8_t*>(buffer), text.length());
		if(!always && sentState.isRunning() && mark == sentMark && !sentState.passed(g_timeMs, StatePeriod))
			return false;
		if(MQTT_Publish(CFG_GetMQTTClientId(), "inverter/control", buffer, 0) != OBK_PUBLISH_OK)
			return false;
		sentMark = mark;
		sentState.start(g_timeMs);
		return true;
	}

	static bool sendConfig(const char* prefix, size_t index, const char* config)
	{
		char topic[128];
		snprintf(topic, sizeof(topic), "%s/%s_control_%s/config", controlEntityComponent(index), CFG_GetDeviceName(), controlEntityKey(index));
		return MQTT_Publish(prefix, topic, config, OBK_PUBLISH_FLAG_RETAIN) == OBK_PUBLISH_OK;
	}

	bool announceNext(const char* prefix, const Device& device, char* buffer, size_t size)
	{
		for(size_t i = 0; i < controlEntityCount() && Inverter_Monitor().profile() && Inverter_Monitor().profile()->takesControl(); i++)
		{
			if(announced >> i & 1)
				continue;
			Text text(buffer, size);
			writeControlDiscovery(Inverter_Monitor(), i, device, text);
			if(!text.fits() || sendConfig(prefix, i, buffer))
				announced |= 1u << i;
			return true;
		}
		return false;
	}

	// An empty retained message takes the entity out of Home Assistant
	bool removeNext(const char* prefix)
	{
		for(size_t i = 0; i < controlEntityCount(); i++)
		{
			if(!(toRemove >> i & 1))
				continue;
			if(sendConfig(prefix, i, ""))
				toRemove &= ~(1u << i);
			return true;
		}
		return false;
	}

	bool on = false;
	bool sayOff = false;
	uint32_t announced = 0;	// one bit for each entity
	uint32_t toRemove = 0;
	uint16_t sentMark = 0;
	Stopwatch sentState;
};

SettingsFile file;
CommandTopic commandTopic;
ControlMessages messages;
bool loaded;

// The payload is not terminated
int receiveCommand(obk_mqtt_request_t* request)
{
	constexpr int LongestValue = 64;
	const char* key = commandTopic.keyOf(request->topic);
	if(!key)
		return 0;
	char value[LongestValue + 1];
	if(request->receivedLen <= 0 || request->receivedLen > LongestValue || !InverterControl_IsOn())
		return 1;
	memcpy(value, request->received, static_cast<size_t>(request->receivedLen));
	value[request->receivedLen] = 0;
	InverterControl_Command(key, value);
	return 1;
}

commandResult_t controlCommand(const void*, const char*, const char* args, int)
{
	char key[24];
	const size_t length = args ? strcspn(args, " ") : 0;
	if(!length || length >= sizeof(key) || !args[length])
		return CMD_RES_BAD_ARGUMENT;
	memcpy(key, args, length);
	key[length] = 0;
	return InverterControl_Command(key, args + length + 1) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

bool execute(const char* key, const char* value)
{
	const Profile* profile = Inverter_Monitor().profile();
	if(profile && findSetting(profile->settings(), key))
		return setting.change(key, value);
	if(!strcmp(key, "storage_mode"))
	{
		StorageMode mode;
		return parseStorageMode(value, mode) && storage.request(mode);
	}
	if(!strncmp(key, "export_limit", 12))
		return commandExportLimit(key, value, exportLimit);
	if(!strncmp(key, "peak_shaving", 12) || !strncmp(key, "timing", 6) || !strncmp(key, "time_of_use", 11))
		return commandSchedule(key, value, schedule);
	ControlSettings settings = battery.settings();
	if(!applyCommand(key, value, settings))
		return false;
	battery.apply(settings);
	if(!settings.enabled)
	{
		storage.cancel();
		exportLimit.cancel();
		schedule.cancel();
		setting.cancel();
	}
	return true;
}

}

bool InverterControl_IsOn(void) { return battery.settings().enabled; }

bool InverterControl_Command(const char* key, const char* value)
{
	if(Inverter_GetLink() == INVERTER_LINK_OFF || !DRV_Mutex_Take(500))
		return false;
	const bool good = execute(key, value);
	DRV_Mutex_Free();
	ADDLOG_INFO(LOG_FEATURE_DRV, "Inverter: control command %s %s", key, good ? "accepted" : "refused");
	return good;
}

void InverterControl_WriteState(Text& out)
{
	writeControl(battery, storage, exportLimit, schedule, setting, Inverter_Monitor(), out);
}

bool InverterControl_SendNext(const char* discoveryPrefix, const Device& device, char* buffer, size_t size)
{
	return messages.sendNext(discoveryPrefix, device, buffer, size);
}

void InverterControl_AnnounceAgain(void) { messages.announceAgain(); }

void InverterControl_Init(void)
{
	if(loaded)
		return;
	loaded = true;
	battery.apply(file.load());
	//cmddetail:{"name":"inverterControl","args":"[key] [value]",
	//cmddetail:"descr":"Changes settings of the inverter. Keys: control (on, off), battery_mode (monitor, auto, battery_saver, charge, standby), charge_power, auto_limit, saver_max_power, charge_floor, charge_target, top_up_power, storage_mode, export_limit, export_limit_on, peak_shaving, timing, timing_slot, time_of_use, time_of_use_slot, and those of the inverter in /solar/sections.json. Off until turned on.",
	//cmddetail:"fn":"controlCommand","file":"driver/drv_inverter_control.cpp","requires":"",
	//cmddetail:"examples":"inverterControl battery_mode standby"}
	CMD_RegisterCommand("inverterControl", controlCommand, NULL);
}

void InverterControl_OnEverySecond(void)
{
	storage.tick(g_timeMs);
	exportLimit.tick(g_timeMs);
	schedule.tick(g_timeMs);
	setting.tick(g_timeMs);
	battery.tick(g_timeMs);
	commandTopic.everySecond(battery.settings().enabled);
	file.everySecond(battery.settings());
}

#endif
