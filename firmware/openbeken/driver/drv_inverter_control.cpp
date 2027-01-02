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
#include "inverter/controls.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

Controls controls(Inverter_Monitor());
const BatteryControl& battery = controls.battery;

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

// What the owner had before battery saver changed it, on inverters without a window. It has to be there before the first change.
class KeptFile
{
public:
	void load()
	{
		if(!file.load([](const char* line) { return controls.states.readKept(line); }))
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the settings from before battery saver are damaged");
	}

	void everySecond()
	{
		if(controls.states.isDamaged())	// perhaps somebody can still read it
			return;
		char buffer[LongestLine] = {};
		Text line(buffer, sizeof(buffer));
		controls.states.writeKept(line);
		if(!line.fits())	// cut off, it would be damaged after a restart
			return controls.states.setStored(false);
		file.everySecond(buffer);
		controls.states.setStored(file.holds(buffer));
	}

private:
	SafeFile file{"/before.cfg", "/before2.cfg"};
};

int receiveCommand(obk_mqtt_request_t* request);
bool execute(const char* key, const char* value, Origin by);
constexpr int LongestValue = 64;

// The inverter gets one change at a time, but an automation sends several at once. Here the others wait for their turn.
class WaitingCommands
{
public:
	void receive(const char* key, const char* value)
	{
		if(strlen(key) >= sizeof(Command::key))
			return;
		if(!isOfTheLogger(key) && (count || controls.isChanging()))
		{
			if(!add(key, value))
				ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: too many commands at once, %s was dropped", key);
			return;
		}
		carryOut(key, value);
	}

	void forgetAll()
	{
		count = 0;
		running = nullptr;
	}

	// The same was ordered in another way since
	void forget(const char* key)
	{
		for(size_t i = count; i-- > 0;)
			if(!strcmp(commands[i].key, key))
				remove(i);
	}

	void everySecond()
	{
		if(count && since.passed(g_timeMs, LongestWait))
		{
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: %u commands waited too long and were dropped", static_cast<unsigned>(count));
			count = 0;
		}
		if(!count || controls.isChanging())
			return;
		if(running && running->result() != ChangeResult::Done)	// the others may build on it
		{
			drop();
			return;
		}
		const Command first = commands[0];
		remove(0);
		since.start(g_timeMs);
		carryOut(first.key, first.value);
	}

private:
	struct Command
	{
		char key[24];
		char value[LongestValue + 1];
	};
	static constexpr size_t Most = 32;	// all slots of a schedule
	static constexpr Millis LongestWait = 120000;

	// These do not wait for the inverter
	static bool isOfTheLogger(const char* key)
	{
		for(const NumberSetting& number : numberSettings())
			if(!strcmp(key, number.key))
				return true;
		return !strcmp(key, "control") || !strcmp(key, "battery_mode") || !strcmp(key, "experimental") || !strcmp(key, ReadingIntervalKey);
	}

	void carryOut(const char* key, const char* value)
	{
		const bool good = execute(key, value, Origin::Mqtt);
		if(!good)
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: command %s over MQTT is not possible", key);
		if(isOfTheLogger(key))	// it did not wait, so what is under way is still what the next one builds on
			return;
		running = good ? controls.of(key) : nullptr;
		if(!good)
			drop();
	}

	void drop()
	{
		if(count)
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: %u commands after one that failed were dropped", static_cast<unsigned>(count));
		forgetAll();
	}

	void remove(size_t index)
	{
		count--;
		memmove(commands + index, commands + index + 1, (count - index) * sizeof(Command));
	}

	bool add(const char* key, const char* value)
	{
		if(!commands)	// from the free memory, because the fixed part is almost full
			commands = static_cast<Command*>(os_malloc(Most * sizeof(Command)));
		if(!commands)
			return false;
		const bool isNewer = count && !strcmp(commands[count - 1].key, key);	// a slider sends many, and the last one counts
		if(!isNewer && count == Most)
			return false;
		if(!count)
			since.start(g_timeMs);
		Command& command = commands[isNewer ? count - 1 : count++];
		strcpy(command.key, key);
		strcpy(command.value, value);
		return true;
	}

	Command* commands = nullptr;
	size_t count = 0;
	const SettingControl* running = nullptr;	// which has the last command that went
	Stopwatch since;	// the last one that went, or the first one that came
};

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
		state.sendAgain();
		settings.sendAgain();
		rules.sendAgain();
	}

	bool sendNext(const char* prefix, const Device& device, char* buffer, size_t size)
	{
		const bool isOn = battery.settings().enabled;
		const Profile* const profile = Inverter_Monitor().profile();
		if(isOn != on)
		{
			on = isOn;
			leaving = cleaned = false;
			toRemove = isOn ? 0 : allOf(owner);
			announceAgain();
			sayOff = !isOn;
		}
		if(on && profile && profile != owner)	// those of the inverter before go first
		{
			if(!leaving)
				toRemove = allOf(owner);
			leaving = true;
			announced = 0;
			if(removeNext(prefix))
				return true;
			leaving = false;
			owner = profile;
			offered = 0;
			settings.sendAgain();
			rules.sendAgain();
		}
		if(on && owner && offered != offeredOf(*owner))	// those of an experiment come and go with it
		{
			offered = offeredOf(*owner);
			toRemove = allOf(owner) & ~offered;
			announced &= offered;
		}
		if(on && owner && removeNext(prefix))
			return true;
		if(on)
			return sendState(buffer, size, false) || sendSettings(buffer, size) || sendRules(buffer, size) || announceNext(prefix, device, buffer, size);
		if(sayOff)
		{
			sayOff = !sendState(buffer, size, true);
			return true;
		}
		if(!cleaned && !owner && profile)	// what stayed from before a restart
		{
			owner = profile;
			toRemove = allOf(owner);
		}
		if(removeNext(prefix))
			return true;
		cleaned = cleaned || owner;
		owner = nullptr;
		return false;
	}

private:
	// Sent on a change, and once a minute
	class Report
	{
	public:
		explicit Report(const char* channel) : channel(channel) {}
		void sendAgain() { sent.stop(); }

		bool publish(const Text& text, bool always)
		{
			const uint16_t mark = modbusCrc(reinterpret_cast<const uint8_t*>(text.c_str()), text.length());
			if(!text.fits() || (!always && sent.isRunning() && mark == sentMark && !sent.passed(g_timeMs, Period)))
				return false;
			if(MQTT_Publish(CFG_GetMQTTClientId(), channel, text.c_str(), 0) != OBK_PUBLISH_OK)
				return false;
			sentMark = mark;
			sent.start(g_timeMs);
			return true;
		}

	private:
		static constexpr Millis Period = 60000;

		const char* channel;
		uint16_t sentMark = 0;
		Stopwatch sent;
	};

	bool sendState(char* buffer, size_t size, bool always)
	{
		Text text(buffer, size);
		controls.writeReport(text);
		return state.publish(text, always);
	}

	bool sendSettings(char* buffer, size_t size)
	{
		// While one is changed it is read again, and not known for a moment
		if(!owner || !owner->settings().size() || !controls.setting.isIdle())
			return false;
		Text text(buffer, size);
		writeSettingValues(Inverter_Monitor(), text);
		return settings.publish(text, false);
	}

	bool sendRules(char* buffer, size_t size)
	{
		if(!owner || !hasRules(*owner))
			return false;
		Text text(buffer, size);
		controls.writeRules(text);
		return rules.publish(text, false);
	}

	static uint64_t offeredOf(const Profile& profile)
	{
		uint64_t found = 0;
		for(size_t i = 0; i < controlEntityCount(profile); i++)
			found |= uint64_t(controlEntityIsOffered(profile, battery.settings(), i)) << i;
		return found;
	}

	static uint64_t allOf(const Profile* profile) { return profile ? (uint64_t(1) << controlEntityCount(*profile)) - 1 : 0; }

	static bool sendConfig(const char* prefix, const Profile& profile, size_t index, const char* config)
	{
		char topic[128];
		snprintf(topic, sizeof(topic), "%s/%s_control_%s/config", controlEntityComponent(profile, index), CFG_GetDeviceName(), controlEntityKey(profile, index));
		return MQTT_Publish(prefix, topic, config, OBK_PUBLISH_FLAG_RETAIN) == OBK_PUBLISH_OK;
	}

	bool announceNext(const char* prefix, const Device& device, char* buffer, size_t size)
	{
		const Profile* const profile = Inverter_Monitor().profile();
		for(size_t i = 0; profile && i < controlEntityCount(*profile); i++)
		{
			if(announced >> i & 1 || !(offered >> i & 1) || !controlEntityIsKnown(Inverter_Monitor(), i))
				continue;
			Text text(buffer, size);
			writeControlDiscovery(Inverter_Monitor(), i, device, text);
			if(!text.fits() || sendConfig(prefix, *profile, i, buffer))
				announced |= uint64_t(1) << i;
			return true;
		}
		return false;
	}

	// An empty retained message takes the entity out of Home Assistant
	bool removeNext(const char* prefix)
	{
		for(size_t i = 0; owner && i < controlEntityCount(*owner); i++)
		{
			if(!(toRemove >> i & 1))
				continue;
			if(sendConfig(prefix, *owner, i, ""))
				toRemove &= ~(uint64_t(1) << i);
			return true;
		}
		return false;
	}

	bool on = false;
	bool sayOff = false;
	const Profile* owner = nullptr;	// whose entities those are
	bool leaving = false;			// until they are removed
	bool cleaned = false;			// none is left in Home Assistant
	uint64_t announced = 0;	// one bit for each
	uint64_t offered = 0;
	uint64_t toRemove = 0;
	Report state{"inverter/control"};
	Report settings{"inverter/settings"};	// of the inverter, each by its key
	Report rules{"inverter/rules"};	// all that the inverter has shown
};

SettingsFile file;
KeptFile keptFile;
CommandTopic commandTopic;
WaitingCommands waiting;
ControlMessages messages;
bool loaded;

// The payload is not terminated
int receiveCommand(obk_mqtt_request_t* request)
{
	const char* key = commandTopic.keyOf(request->topic);
	if(!key)
		return 0;
	char value[LongestValue + 1];
	if(request->receivedLen <= 0 || request->receivedLen > LongestValue || !InverterControl_IsOn() || Inverter_GetLink() == INVERTER_LINK_OFF)
		return 1;
	memcpy(value, request->received, static_cast<size_t>(request->receivedLen));
	value[request->receivedLen] = 0;
	if(!DRV_Mutex_Take(500))
		return 1;
	waiting.receive(key, value);
	DRV_Mutex_Free();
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
	return InverterControl_Command(key, args + length + 1, Origin::Console) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

bool execute(const char* key, const char* value, Origin by)
{
	if(!controls.execute(key, value, by))
		return false;
	if(!battery.settings().enabled)
		waiting.forgetAll();
	return true;
}

}

bool InverterControl_IsOn(void) { return battery.settings().enabled; }

bool InverterControl_Command(const char* key, const char* value, Origin by)
{
	if(Inverter_GetLink() == INVERTER_LINK_OFF || !DRV_Mutex_Take(500))
		return false;
	const bool good = execute(key, value, by);
	if(good)
		waiting.forget(key);
	DRV_Mutex_Free();
	ADDLOG_INFO(LOG_FEATURE_DRV, "Inverter: control command %s %s", key, good ? "accepted" : "refused");
	return good;
}

void InverterControl_WriteState(Text& out)
{
	controls.writeReport(out);
}

void InverterControl_WriteRules(Text& out) { controls.writeRules(out); }

static bool hasExperiment() { return controls.report().experiment != ControlReport::Experiment::None; }

bool InverterControl_WritePlan(size_t index, const char* separator, Text& out)
{
	return hasExperiment() && controls.states.writePlan(index, separator, out);
}

const char* InverterControl_Advice(void)
{
	return hasExperiment() ? Inverter_Monitor().profile()->batteryStates()->advice() : nullptr;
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
	controls.battery.apply(file.load());
	keptFile.load();
	//cmddetail:{"name":"inverterControl","args":"[key] [value]",
	//cmddetail:"descr":"Changes settings of the inverter. Keys: control (on, off), battery_mode (monitor, auto, battery_saver, charge, standby), charge_power, auto_limit, saver_max_power, charge_floor, charge_target, top_up_power, storage_mode, export_limit, export_limit_on, peak_shaving, timing, timing_slot, time_of_use, time_of_use_slot, reading_interval (1, 2, 5, 10), forget_before (yes), experimental (on, off), and those of the inverter in /solar/sections.json. Off until turned on.",
	//cmddetail:"fn":"controlCommand","file":"driver/drv_inverter_control.cpp","requires":"",
	//cmddetail:"examples":"inverterControl battery_mode standby"}
	CMD_RegisterCommand("inverterControl", controlCommand, NULL);
}

void InverterControl_OnEverySecond(void)
{
	controls.tick(g_timeMs);
	waiting.everySecond();
	commandTopic.everySecond(battery.settings().enabled);
	file.everySecond(battery.settings());
	keptFile.everySecond();
}

#endif
