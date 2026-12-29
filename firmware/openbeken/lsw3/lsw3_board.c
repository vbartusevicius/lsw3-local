// Solarman LSW-3 start-up, external watchdog and LEDs.

#include "src/new_common.h"
#include "src/new_cfg.h"
#include "src/cmnds/cmd_public.h"
#include "src/logging/logging.h"
#include "src/driver/drv_public.h"
#include "src/hal/hal_ota.h"
#include "src/hal/hal_generic.h"
#include "src/driver/drv_inverter_storage.h"
#include "gpio_api.h"
#include "rda_sys_wrapper.h"
#include "lsw3.h"
#include "lsw3_leds.h"
#include "lsw3_button.h"
#include "lsw3_threads.h"
#include "lsw3_watch.h"
#include "src/littlefs/our_lfs.h"

size_t xPortGetFreeHeapSize();	// OpenBeken has no header for it

#define WATCHDOG_PIN	GPIO_PIN24
#define NET_PIN			GPIO_PIN8
#define COM_PIN			GPIO_PIN22
#define READY_PIN		GPIO_PIN3
#define BUTTON_PIN		GPIO_PIN25	// low while it is pressed. The SDK cannot give it a pull-up.
#define BUTTON_QUIET	300			// seconds after the start

static gpio_t g_watchdog;
static int g_level;
static int g_flash = LSW3_OK;
static bool g_started;
static volatile unsigned int g_mainLoops;
static volatile ButtonAction g_buttonAction;

// mbed calls this before main(), for board code
void mbed_main(void)
{
	LSW3_Watch_Begin();
	gpio_init_out(&g_watchdog, WATCHDOG_PIN);
	g_flash = LSW3_Flash_Init();
}

// Takes a tenth of a second. The gaps are uneven, so that hum from the mains cannot look like a steady line.
static ButtonLine ReadButton(gpio_t* button)
{
	static const unsigned char gaps[] = { 5, 17, 9, 13, 11, 19, 7, 19 };
	unsigned int down = 0;
	for(unsigned int i = 0; i < sizeof(gaps); i++)
	{
		down += !gpio_read(button);
		rda_msleep(gaps[i]);
	}
	return !down ? BUTTON_UP : down == sizeof(gaps) ? BUTTON_DOWN : BUTTON_UNCLEAR;
}

// The LEDs and the button
static void LedThread(void* unused)
{
	const PinName pins[] = { NET_PIN, COM_PIN, READY_PIN };
	gpio_t leds[3];
	for(int i = 0; i < 3; i++)
		gpio_init_out_ex(&leds[i], pins[i], 1);
	gpio_t button;
	gpio_init_in(&button, BUTTON_PIN);
	ButtonState buttonState = { 0 };
	LedState state = { 0 };
	for(;;)
	{
		const ButtonAction action = LSW3_Button_Step(&buttonState, ReadButton(&button));
		if(action != BUTTON_NOTHING)
			g_buttonAction = action;	// done by the main thread, which is the one that writes settings
		const LedInputs in = {
			.ownNetwork = Main_IsOpenAccessPointMode(),
			.wifi = Main_HasWiFiConnected(),
			.mqttWanted = CFG_GetMQTTHost()[0],
			.mqtt = Main_HasMQTTConnected(),
			.link = Inverter_GetLink(),
			.inverterFault = Inverter_HasFault(),
			.deviceProblem = bSafeMode || g_flash != LSW3_OK,
			.willReset = LSW3_Button_WillReset(&buttonState),
			.rounds = g_mainLoops,
			.answers = Inverter_AnswerCount(),
		};
		const LedLights lights = LSW3_Leds_Step(&state, &in);
		// They light when the pin is low
		gpio_write(&leds[0], !lights.net);
		gpio_write(&leds[1], !lights.com);
		gpio_write(&leds[2], !lights.ready);
	}
}

// Everything the owner set goes, also the web password and battery control. The recorded history stays.
static void ResetSettings(void)
{
	init_lfs(0);	// not done yet in safe mode
	if(lfs_present())
	{
		// Battery control must not come back on by itself, without the password
		const int battery = lfs_remove(&lfs, "/battery.cfg"), inverter = lfs_remove(&lfs, "/inverter.cfg");
		if((battery && battery != LFS_ERR_NOENT) || (inverter && inverter != LFS_ERR_NOENT))
			CMD_ExecuteCommand("lfs_format", 0);
	}
	CFG_SetDefaultConfig();
	CFG_Save_IfThereArePendingChanges();
}

static void FollowButton(void)
{
	if(g_buttonAction == BUTTON_NOTHING || OTA_GetProgress() != -1)
		return;
	const bool reset = g_buttonAction == BUTTON_DO_RESET;
	// Whatever is wrong with the line, there is always time for an update, and a reset does not follow another one
	if(g_mainLoops < BUTTON_QUIET && !(reset && CFG_GetWiFiSSID()[0]))
	{
		g_buttonAction = BUTTON_NOTHING;
		return;
	}
	if(reset)
		ResetSettings();
	else
		CFG_Save_IfThereArePendingChanges();
	LSW3_Watch_ButtonPressed();
	HAL_RebootModule();
}

// OpenBeken feeds the watchdog once a second, from the end of its main loop and also in safe mode. This logger has a
// second one: an external chip that restarts it after 3 to 4 minutes unless the pin keeps changing.
void __real_HAL_Run_WDT(void);

void __wrap_HAL_Run_WDT(void)
{
	__real_HAL_Run_WDT();
	g_mainLoops++;
	g_level = !g_level;
	gpio_write(&g_watchdog, g_level);
	LSW3_Watch_Beat(g_secondsElapsed, InverterStorage_Time(), xPortGetFreeHeapSize());
	LSW3_Threads_Clean();
	FollowButton();
	if(g_started)
		return;
	g_started = true;
	if(g_flash)
		ADDLOG_ERROR(LOG_FEATURE_GENERAL, "LSW-3: %s", LSW3_ErrorText(g_flash));
	rda_thread_new((const r_u8*)"leds", LedThread, NULL, 1024, osPriorityNormal);
	LSW3_Watch_Report(USER_SW_VER);
	if(!bSafeMode)
	{
		LSW3_Watch_Start();
		LSW3_SpiFlash_Init();
		DRV_StartDriver("Inverter");
		DRV_StartDriver("NTP");		// what is recorded needs the time
	}
}

// The system timer, which also wakes up the threads. Starts over after half a minute.
uint32_t InverterClock_Read(void) { return osKernelSysTick(); }
uint32_t InverterClock_PerSecond(void) { return osKernelSysTickFrequency; }

// The serial port leads to the inverter. OpenBeken's own serial commands could send it a write, so only the inverter
// driver may use the port.
void __real_HAL_UART_SendByte(byte b);

void __wrap_HAL_UART_SendByte(byte b)
{
	if(Inverter_IsSending())
		__real_HAL_UART_SendByte(b);
}
