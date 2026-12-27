// Gives the network server its thread, its clock and access to the monitor.

extern "C" {
#include "../new_common.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
bool DRV_Mutex_Take(int del);
void DRV_Mutex_Free();
void WiFI_GetMacAddress(char* mac);
}

#include "drv_inverter.h"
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

void serveForever(beken_thread_arg_t)
{
	for(;;)
		server.serve();
}

commandResult_t switchNetwork(const void*, const char*, const char* args, int)
{
	if(strcmp(args, "0") && strcmp(args, "1"))
		return CMD_RES_BAD_ARGUMENT;
	server.enable(args[0] == '1');
	return CMD_RES_OK;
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
	server.enable(true);
	if(started)
		return;
	server.setOwnSerial(serialFromMac());
	//cmddetail:{"name":"inverterNetwork","args":"[0 or 1]",
	//cmddetail:"descr":"Lets other programs read the inverter over Modbus TCP or Solarman's protocol, on ports 502 and 8899. On after start. Read only.",
	//cmddetail:"fn":"switchNetwork","file":"driver/drv_inverter_net.cpp","requires":"",
	//cmddetail:"examples":"inverterNetwork 0"}
	CMD_RegisterCommand("inverterNetwork", switchNetwork, NULL);
	started = rtos_create_thread(thread, BEKEN_APPLICATION_PRIORITY, "InverterNet", serveForever, 4096, 0) == kNoErr;
	if(!started)
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: no thread for the network server");
}

void InverterNetwork_Stop(void) { server.enable(false); }
unsigned InverterNetwork_ClientCount(void) { return server.clientCount(); }
unsigned InverterNetwork_ReadCount(void) { return server.readCount(); }

#endif
