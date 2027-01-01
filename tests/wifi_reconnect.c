// The logger's board code with a router that is slow, silent, gone or hangs the SDK. Time is simulated, in ms. The board code is
// the real one; the SDK's part is a model of rda59xx_sta_connect_internal() with its own limits. The radio is not in here.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "lsw3_button.h"
#include "lsw3_leds.h"
#include "lsw3_restart.h"
#include "lsw3_wifi_wait.h"

typedef uint8_t byte;
typedef uint8_t r_u8;
typedef int gpio_t;
typedef int PinName;
typedef int obkStaticIP_t;
enum { GPIO_PIN3 = 3, GPIO_PIN8 = 8, GPIO_PIN22 = 22, GPIO_PIN24 = 24, GPIO_PIN25 = 25 };
enum { LSW3_OK = 0, LFS_ERR_NOENT = -2, LOG_FEATURE_GENERAL = 0, osPriorityNormal = 0, osKernelSysTickFrequency = 1000 };
#define USER_SW_VER "test"
#define ADDLOG_ERROR(...) ((void)0)

static const uint32_t ChipLimit = 10000, ExternalLimit = 180000;
static uint32_t now, fed, flipped, wakeAt;
static uint32_t restartedAt;		// by a watchdog; 0 = not
static ucontext_t mainContext, lightContext;
static char lightStack[256 * 1024];
static void (*lightThread)(void*);
static int restartsAsked;
static bool hasWifi;

static void lightStart(void) { lightThread(NULL); }
static void rda_msleep(uint32_t ms)	// only the thread of the lights sleeps
{
	wakeAt = now + ms;
	swapcontext(&lightContext, &mainContext);
}
static void rda_thread_new(const r_u8* name, void (*function)(void*), void* arg, int stack, int priority)
{
	(void)name; (void)arg; (void)stack; (void)priority;
	lightThread = function;
	getcontext(&lightContext);
	lightContext.uc_stack.ss_sp = lightStack;
	lightContext.uc_stack.ss_size = sizeof(lightStack);
	makecontext(&lightContext, lightStart, 0);
	wakeAt = now;
}
static void pass(uint32_t ms)	// the main program waits, the lights go on
{
	for(uint32_t end = now + ms; now < end && !restartedAt; now++)
	{
		if(lightThread && now >= wakeAt)
			swapcontext(&mainContext, &lightContext);
		if(now - fed > ChipLimit || now - flipped > ExternalLimit)
			restartedAt = now;
	}
}

static char lfs;
static int g_secondsElapsed, bSafeMode;
void __real_HAL_Run_WDT(void) { fed = now; }
static void gpio_write(gpio_t* pin, int level) { (void)level; if(*pin == GPIO_PIN24) flipped = now; }
static int gpio_read(gpio_t* pin) { (void)pin; return 1; }
static void gpio_init_out(gpio_t* pin, PinName name) { *pin = name; }
static void gpio_init_out_ex(gpio_t* pin, PinName name, int level) { (void)level; *pin = name; }
static void gpio_init_in(gpio_t* pin, PinName name) { *pin = name; }
static void init_lfs(int create) { (void)create; }
static bool lfs_present(void) { return false; }
static int lfs_remove(char* disk, const char* name) { (void)disk; (void)name; return 0; }
static void CMD_ExecuteCommand(const char* line, int flags) { (void)line; (void)flags; }
static void CFG_SetDefaultConfig(void) { }
static void CFG_Save_IfThereArePendingChanges(void) { }
static const char* CFG_GetWiFiSSID(void) { return "net"; }
static const char* CFG_GetMQTTHost(void) { return ""; }
static int OTA_GetProgress(void) { return -1; }
static void HAL_RebootModule(void) { restartsAsked++; }
static bool ownNetwork;	// what OpenBeken believes
enum { EVENT_AP_STARTED = 0x10, EVENT_AP_START_FAIL };
static uint32_t apState = EVENT_AP_START_FAIL;	// what the SDK knows
static uint32_t rda59xx_get_wifi_state_ap(void) { return apState; }
static int Main_IsOpenAccessPointMode(void) { return ownNetwork; }
static int Main_HasWiFiConnected(void) { return hasWifi; }
static int Main_HasMQTTConnected(void) { return 0; }
InverterLink Inverter_GetLink(void) { return INVERTER_LINK_ONLINE; }
bool Inverter_HasFault(void) { return false; }
unsigned int Inverter_AnswerCount(void) { return 0; }
bool Inverter_IsSending(void) { return false; }
static uint32_t InverterStorage_Time(void) { return 0; }
size_t xPortGetFreeHeapSize(void) { return 0; }
static int LSW3_Flash_Init(void) { return LSW3_OK; }
enum { RESCUE_PROVEN = 90 };
static int LSW3_Rescue_Begin(const char* version) { (void)version; return LSW3_OK; }
static uint32_t provenAt;	// 0 = not
static int LSW3_Rescue_Proven(void) { if(!provenAt) provenAt = now; return LSW3_OK; }
static const char* LSW3_ErrorText(int error) { (void)error; return ""; }
static void LSW3_SpiFlash_Init(void) { }
static void LSW3_Threads_Clean(void) { }
static void LSW3_Watch_Begin(void) { }
static void LSW3_Watch_Start(void) { }
static RestartCause lastRestart = RESTART_POWER, nextRestart = RESTART_ASKED;
static void LSW3_Watch_NextRestart(RestartCause cause) { nextRestart = cause; }
static RestartCause LSW3_Watch_LastRestart(void) { return lastRestart; }
static void LSW3_Watch_Report(const char* version) { (void)version; }
static void LSW3_Watch_Beat(uint32_t seconds, uint32_t time, uint32_t heap) { (void)seconds; (void)time; (void)heap; }
static void DRV_StartDriver(const char* name) { (void)name; }
static uint32_t osKernelSysTick(void) { return now; }
void __real_HAL_UART_SendByte(byte b) { (void)b; }

#include BOARD

// The router. Times until it answers; Never = not at all
enum { Never = 1000000000 };
typedef struct { uint32_t join, address; bool present, hangs; uint32_t readyAt; } Router;
static Router router;

void __real_HAL_ConnectToWiFi(const char* ssid, const char* key, obkStaticIP_t* ip)
{
	(void)ssid; (void)key; (void)ip;
	if(router.hangs)
		pass(Never);
	for(int scan = 0; scan < 10; scan++)
	{
		pass(1500);
		if(router.present)
			break;
	}
	if(!router.present)
		return;
	for(int attempt = 0; attempt < 4 && !restartedAt; attempt++)
	{
		const bool ready = now >= router.readyAt;
		const uint32_t join = ready ? 300 : router.join, address = ready ? 500 : router.address;
		pass(join < 6000 ? join : 6000);
		if(join < 6000)
		{
			pass(address < 20000 ? address : 20000);
			if(address < 20000)
			{
				hasWifi = !restartedAt;
				return;
			}
		}
		pass(1100);
	}
}
void __real_HAL_DisconnectFromWifi(void) { if(router.hangs) pass(Never); hasWifi = false; }
static bool apWorks = true;
int __real_HAL_SetupWiFiOpenAccessPoint(const char* ssid)
{
	(void)ssid;
	pass(6000);
	apState = apWorks ? EVENT_AP_STARTED : EVENT_AP_START_FAIL;
	return 7;
}

// OpenBeken: a round each second, and another try 60 s after one that failed
static void run(Router with, uint32_t seconds, bool wrapped)
{
	now = 1000; fed = flipped = now; restartedAt = 0; hasWifi = false; lightThread = NULL;
	g_started = false; g_waitsForWifi = false; g_secondsElapsed = 0; provenAt = 0;
	router = with;
	mbed_main();
	int connectIn = 4;
	for(const uint32_t end = now + seconds * 1000; now < end && !restartedAt; )
	{
		pass(1000);
		if(!hasWifi && --connectIn == 0)
		{
			(wrapped ? __wrap_HAL_ConnectToWiFi : __real_HAL_ConnectToWiFi)("net", "key", NULL);
			connectIn = 60;
		}
		g_secondsElapsed++;
		if(!restartedAt)
			__wrap_HAL_Run_WDT();
	}
}

static int bad;
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s (restarted at %u ms)\n", __LINE__, #c, (unsigned)restartedAt); } } while(0)

int main(void)
{
	const Router good = { 300, 500, true, false, 0 };
	const Router slow = { 300, 15000, true, false, Never }, noAddress = { 300, Never, true, false, Never };
	const Router noJoin = { Never, 0, true, false, Never }, gone = { 0, 0, false, false, Never }, hangs = { 0, 0, true, true, Never };
	const Router starting = { 5900, Never, true, false, 300000 };	// on after a power cut, but useless for 5 minutes

	// What was seen on the logger: without the fix, a slow router restarts it
	run(slow, 600, false); CHECK(restartedAt && !hasWifi);
	run(noAddress, 600, false); CHECK(restartedAt);
	// With it, nothing does, and it connects as soon as the router is able to
	run(good, 3600, true); CHECK(!restartedAt && hasWifi);
	run(slow, 3600, true); CHECK(!restartedAt && hasWifi);
	run(starting, 900, true); CHECK(!restartedAt && hasWifi);
	run(noAddress, 24 * 3600, true); CHECK(!restartedAt && !hasWifi);
	run(noJoin, 24 * 3600, true); CHECK(!restartedAt && !hasWifi);
	run(gone, 24 * 3600, true); CHECK(!restartedAt && !hasWifi);
	// A new version is good once its owner has been able to reach it for a while
	run(good, 85, true); CHECK(!provenAt);
	run(good, 130, true); CHECK(provenAt >= 90000);
	run(gone, 3600, true); CHECK(!provenAt);
	ownNetwork = true; run(gone, 3600, true); CHECK(!provenAt);	// OpenBeken believes it is on, the SDK could not start it
	apState = EVENT_AP_STARTED; run(gone, 3600, true); CHECK(provenAt >= 90000);
	ownNetwork = false; apState = EVENT_AP_START_FAIL;
	// The SDK hangs for good: still a restart, by the chip's own watchdog
	run(hangs, 3600, true); CHECK(restartedAt > 120000 && restartedAt - flipped < ExternalLimit);
	// The other calls that wait
	run(good, 10, true);
	CHECK(__wrap_HAL_SetupWiFiOpenAccessPoint("own") == 7 && !g_waitsForWifi);
	router = hangs; __wrap_HAL_DisconnectFromWifi(); CHECK(restartedAt - flipped > 120000);
	CHECK(!restartsAsked);	// nobody touched the button
	// Its own network does not start: one restart, and no second one if that did not help
	apWorks = false; run(good, 10, true);
	CHECK(__wrap_HAL_SetupWiFiOpenAccessPoint("own") == 7 && restartsAsked == 1 && nextRestart == RESTART_NETWORK);
	lastRestart = RESTART_NETWORK;
	CHECK(__wrap_HAL_SetupWiFiOpenAccessPoint("own") == 7 && restartsAsked == 1);
	return bad;
}
