// Solarman LSW-3 start-up, external watchdog and LEDs.

#include "src/new_common.h"
#include "src/new_cfg.h"
#include "src/logging/logging.h"
#include "src/driver/drv_public.h"
#include "gpio_api.h"
#include "rda_sys_wrapper.h"
#include "lsw3.h"
#include "lsw3_leds.h"

#define WATCHDOG_PIN	GPIO_PIN24
#define NET_PIN			GPIO_PIN8
#define COM_PIN			GPIO_PIN22
#define READY_PIN		GPIO_PIN3

#define MAIN_STUCK_STEPS 100	// tenths of a second without a round of the main program

static gpio_t g_watchdog;
static int g_level;
static int g_flash = LSW3_OK;
static bool g_started;
static volatile unsigned int g_mainLoops;

// mbed calls this before main(), for board code
void mbed_main(void)
{
	gpio_init_out(&g_watchdog, WATCHDOG_PIN);
	g_flash = LSW3_Flash_Init();
}

static void LedThread(void* unused)
{
	const PinName pins[] = { NET_PIN, COM_PIN, READY_PIN };
	gpio_t leds[3];
	for(int i = 0; i < 3; i++)
		gpio_init_out_ex(&leds[i], pins[i], 1);
	unsigned int seen = 0, seenAt = 0;
	for(unsigned int step = 0;; step++)
	{
		if(seen != g_mainLoops)
		{
			seen = g_mainLoops;
			seenAt = step;
		}
		LedPattern patterns[3];
		LedInputs in = {
			.ownNetwork = Main_IsOpenAccessPointMode(),
			.wifi = Main_HasWiFiConnected(),
			.mqttWanted = CFG_GetMQTTHost()[0],
			.mqtt = Main_HasMQTTConnected(),
			.link = Inverter_GetLink(),
			.inverterFault = Inverter_HasFault(),
			.deviceProblem = bSafeMode || g_flash != LSW3_OK || step - seenAt > MAIN_STUCK_STEPS,
		};
		LSW3_Leds_Choose(&in, &patterns[0], &patterns[1], &patterns[2]);
		// They light when the pin is low
		for(int i = 0; i < 3; i++)
			gpio_write(&leds[i], !LSW3_Leds_IsLit(patterns[i], step));
		rda_msleep(100);
	}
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
	if(g_started)
		return;
	g_started = true;
	if(g_flash)
		ADDLOG_ERROR(LOG_FEATURE_GENERAL, "LSW-3: %s", LSW3_ErrorText(g_flash));
	rda_thread_new((const r_u8*)"leds", LedThread, NULL, 1024, osPriorityNormal);
	if(!bSafeMode)
	{
		DRV_StartDriver("Inverter");
		LSW3_SpiFlash_Init();
	}
}

// The serial port leads to the inverter. OpenBeken's own serial commands could send it a write, so only the inverter
// driver may use the port.
void __real_HAL_UART_SendByte(byte b);

void __wrap_HAL_UART_SendByte(byte b)
{
	if(Inverter_IsSending())
		__real_HAL_UART_SendByte(b);
}
