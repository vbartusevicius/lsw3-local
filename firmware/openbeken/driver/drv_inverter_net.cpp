// Gives the network server its thread, its clock and access to the monitor, and keeps the owner's setting.

extern "C" {
#include "../new_common.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../hal/hal_ota.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
void WiFI_GetMacAddress(char* mac);
}

#include "drv_inverter.h"
#include "drv_inverter_file.h"
#include "drv_inverter_net.h"
#include "inverter_server.h"

#if ENABLE_DRIVER_INVERTER

using namespace inverter;

namespace {

class ObkServerPort final : public ServerPort
{
public:
	Millis now() const override { return g_timeMs; }
	void pause(Millis time) override { rtos_delay_milliseconds(time); }
	bool networkUp() const override { return Main_HasWiFiConnected() != 0; }
	Monitor* lockMonitor() override { return DRV_Mutex_Take(500) ? &Inverter_Monitor() : nullptr; }
	void unlockMonitor() override { DRV_Mutex_Free(); }
};

ObkServerPort serverPort;
InverterServer server(serverPort, { 502, 8899, 5 * 60 * 1000 });
beken_thread_t thread;
bool started;

// The setting over a restart. Without a file, or with a damaged one, others may only read.
class AccessFile
{
public:
	GuestAccess load()
	{
		GuestAccess access;
		const char* line = file.load();
		if(line[0] && !parseAccessLine(line, access))
			ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: the network setting is damaged, so others may only read");
		char buffer[LongestLine];
		file.standsFor(lineOf(access, buffer));
		stored = access;
		return access;
	}

	void everySecond(const GuestAccess& access)
	{
		char buffer[LongestLine];
		// Less than before must not be forgotten when the power goes a moment later
		if(file.everySecond(lineOf(access, buffer), access.takesAwayFrom(stored)))
			stored = access;
	}

private:
	static const char* lineOf(const GuestAccess& access, char (&buffer)[LongestLine])
	{
		Text text(buffer, sizeof(buffer));
		writeAccessLine(access, text);
		return buffer;
	}

	InverterFile file{"/network.cfg"};
	GuestAccess stored;
};

AccessFile file;

void serveForever(beken_thread_arg_t)
{
	for(;;)
		server.serve();
}

commandResult_t switchNetwork(const void*, const char*, const char* args, int)
{
	return args && InverterNetwork_Allow(args) ? CMD_RES_OK : CMD_RES_BAD_ARGUMENT;
}

// ha-solarman wants a serial number above 2^31
uint32_t serialFromMac()
{
	uint8_t mac[6] = {};
	WiFI_GetMacAddress(reinterpret_cast<char*>(mac));
	return 0x80000000u | static_cast<uint32_t>(mac[2]) << 24 | static_cast<uint32_t>(mac[3]) << 16
		| static_cast<uint32_t>(mac[4]) << 8 | mac[5];
}

}

void InverterNetwork_Init(void)
{
	static bool loaded = false;
	if(!loaded)
		Inverter_Monitor().allowGuests(file.load());
	loaded = true;
	server.enable(Inverter_Monitor().guestAccess().mayRead());
	if(started)
		return;
	server.setOwnSerial(serialFromMac());
	//cmddetail:{"name":"inverterNetwork","args":"[off, read, write, or write and an address]",
	//cmddetail:"descr":"What other programs may do over Modbus TCP or Solarman's protocol, on ports 502 and 8899. read is the default. write passes on every standard Modbus request, to any register, from everybody or only from that address. Kept over a restart. 0 and 1 mean off and read.",
	//cmddetail:"fn":"switchNetwork","file":"driver/drv_inverter_net.cpp","requires":"",
	//cmddetail:"examples":"inverterNetwork write 192.168.1.5"}
	CMD_RegisterCommand("inverterNetwork", switchNetwork, NULL);
	started = rtos_create_thread(thread, BEKEN_APPLICATION_PRIORITY, "InverterNet", serveForever, 4096, 0) == kNoErr;
	if(!started)
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: no thread for the network server");
}

void InverterNetwork_OnEverySecond(void) { file.everySecond(Inverter_Monitor().guestAccess()); }

bool InverterNetwork_Allow(const char* text)
{
	GuestAccess access;
	// Nothing can be stored during an update, and the restart after it would bring back the setting before
	if(!parseAccess(text, access) || OTA_GetProgress() != -1 || Inverter_GetLink() == INVERTER_LINK_OFF || !DRV_Mutex_Take(500))
		return false;
	Inverter_Monitor().allowGuests(access);
	server.enable(access.mayRead());
	DRV_Mutex_Free();
	ADDLOG_INFO(LOG_FEATURE_DRV, "Inverter: network access is now %s", text);
	return true;
}

void InverterNetwork_Stop(void) { server.enable(false); }
unsigned InverterNetwork_ClientCount(void) { return server.clientCount(); }
unsigned InverterNetwork_ReadCount(void) { return server.readCount(); }

#endif
