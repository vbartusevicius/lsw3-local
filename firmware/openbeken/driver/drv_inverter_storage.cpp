// Gives the recorder its flash chip, the time and the state of MQTT.

extern "C" {
#include "../new_common.h"
#include "../new_cfg.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../mqtt/new_mqtt.h"
#include "drv_ntp.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"
extern mqtt_client_t* mqtt_client;
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
uint32_t TIME_GetCurrentTimeWithoutOffset();
}

#include <new>

#include "drv_inverter.h"
#include "drv_inverter_messages.h"
#include "drv_inverter_storage.h"
#include "inverter/storage/recorder.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

class BoardFlash final : public FlashChip
{
public:
	void read(uint32_t address, void* data, size_t length) override { InverterFlash_Read(address, data, static_cast<uint32_t>(length)); }
	bool program(uint32_t address, const void* data, size_t length) override
	{
		return InverterFlash_Program(address, data, static_cast<uint32_t>(length));
	}
	void beginErase(uint32_t address) override { InverterFlash_EraseSector(address); }
	void beginEraseAll() override { InverterFlash_EraseAll(); }
	bool busy() override { return InverterFlash_IsBusy(); }
};

BoardFlash flash;
Recorder* recorder;	// 10 KB, allocated once and for good: the memory for variables is nearly full
Surroundings around;
unsigned secondsWithoutChip;

class Clock
{
public:
	void everySecond()
	{
		const uint32_t now = InverterClock_Read(), perSecond = InverterClock_PerSecond();
		part += running ? now - last : 0;
		running = true;
		last = now;
		up += static_cast<uint32_t>(part / perSecond);
		part %= perSecond;
		// OpenBeken's time is right when it was just set, and falls behind afterwards
		const unsigned count = NTP_GetSyncCount();
		const uint32_t told = TIME_GetCurrentTimeWithoutOffset();
		if((count != syncs || !zero) && told >= Year2026 && told < Year2036)
			zero = told - up;
		syncs = count;
	}
	uint32_t uptime() const { return up; }
	uint32_t time() const { return zero ? zero + up : 0; }

private:
	// Anything else is a mistake of the time server. The seconds of NTP start over in February 2036.
	static constexpr uint32_t Year2026 = 1767225600, Year2036 = 2082758400;

	bool running = false;
	uint32_t last = 0, up = 0;
	uint64_t part = 0;
	uint32_t zero = 0;	// the time at uptime 0
	unsigned syncs = 0;
};

Clock timer;

bool mqttIsIdle()
{
	LOCK_TCPIP_CORE();
	const bool idle = mqtt_client && !mqtt_client->pend_req_queue && mqtt_client->output.put == mqtt_client->output.get;
	UNLOCK_TCPIP_CORE();
	return idle;
}

commandResult_t storageCommand(const void*, const char*, const char* args, int)
{
	if(strcmp(args, "clear") || !recorder || !DRV_Mutex_Take(500))
		return CMD_RES_BAD_ARGUMENT;
	recorder->clear();
	const bool started = recorder->state() == Recorder::State::Clearing;
	DRV_Mutex_Free();
	return started ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

}

void InverterStorage_Init(void)
{
	//cmddetail:{"name":"inverterStorage","args":"clear",
	//cmddetail:"descr":"Erases the stored history and the recorded messages on the second flash chip. Takes minutes, and recording goes on afterwards.",
	//cmddetail:"fn":"storageCommand","file":"driver/drv_inverter_storage.cpp","requires":"",
	//cmddetail:"examples":"inverterStorage clear"}
	CMD_RegisterCommand("inverterStorage", storageCommand, NULL);
	if(recorder)
		return;
	if(void* memory = os_malloc(sizeof(Recorder)))
		recorder = new(memory) Recorder(flash);
	else
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: not enough memory to record anything");
}

uint32_t InverterStorage_Time(void) { return around.time; }

void InverterStorage_OnEverySecond(void)
{
	timer.everySecond();
	const bool idle = mqttIsIdle();	// before the errors: a message that was given up is one of them
	around = { g_timeMs, timer.uptime(), timer.time(), CFG_GetMQTTHost()[0] != 0, Main_HasMQTTConnected() != 0,
		static_cast<uint32_t>(MQTT_GetConnectEvents()), static_cast<uint32_t>(MQTT_GetPublishErrorCounter()), idle };
	if(!recorder)
		return;
	// It cannot answer while an erase from before a restart is still going on
	if(recorder->state() == Recorder::State::Off && secondsWithoutChip++ % 10 == 0 && InverterFlash_IsThere())
		recorder->begin();
	const Recorder::State before = recorder->state();
	recorder->everySecond(Inverter_Monitor(), Inverter_History(), around);
	if(before != recorder->state() && recorder->state() == Recorder::State::Failed)
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the second flash chip does not keep what is written. Nothing is recorded.");
	InverterMessages_OnEverySecond(flash, *recorder, around);
}

bool InverterStorage_NextMessage(Text& topic, Text& text) { return recorder && recorder->nextMessage(around, topic, text); }
void InverterStorage_MessageSent(void) { recorder->messageSent(); }

// What does not fit into the connection waits in the client's own buffer, and a live message has to fit behind it. Without
// this the client reports errors, and after five of them OpenBeken starts a new connection.
bool InverterStorage_MqttHasRoom(size_t length)
{
	constexpr size_t LiveMessage = 1536, MostPending = 8;
	const size_t needed = length + strlen(CFG_GetMQTTClientId()) + 16;
	LOCK_TCPIP_CORE();
	size_t pending = 0, room = 0, buffer = 0;
	if(mqtt_client && mqtt_client->conn)
	{
		buffer = MQTT_OUTPUT_RINGBUF_SIZE - static_cast<uint16_t>(mqtt_client->output.put - mqtt_client->output.get);
		room = buffer + tcp_sndbuf(mqtt_client->conn);
		for(const mqtt_request_t* request = mqtt_client->pend_req_queue; request; request = request->next)
			pending++;
	}
	UNLOCK_TCPIP_CORE();
	return buffer >= needed && room >= needed + LiveMessage && pending < MostPending;
}

bool InverterStorage_IsBehind(void) { return recorder && recorder->isBehind(); }

const char* InverterStorage_State(void)
{
	switch(recorder ? recorder->state() : Recorder::State::Off)
	{
		case Recorder::State::Off: return "no_chip";
		case Recorder::State::Clearing: return "clearing";
		case Recorder::State::Failed: return "failed";
		default: return "working";
	}
}

#endif
