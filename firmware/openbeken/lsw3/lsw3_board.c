// Solarman LSW-3 start-up and external watchdog.

#include "src/new_common.h"
#include "src/logging/logging.h"
#include "gpio_api.h"
#include "lsw3.h"

#define WATCHDOG_PIN GPIO_PIN24

static gpio_t g_watchdog;
static int g_level;
static int g_flash = LSW3_OK;

// mbed calls this before main(), for board code
void mbed_main(void)
{
	gpio_init_out(&g_watchdog, WATCHDOG_PIN);
	g_flash = LSW3_Flash_Init();
}

// OpenBeken feeds the watchdog once a second, from the end of its main loop and also in safe mode. This logger has a
// second one: an external chip that restarts it after 3 to 4 minutes unless the pin keeps changing.
void __real_HAL_Run_WDT(void);

void __wrap_HAL_Run_WDT(void)
{
	__real_HAL_Run_WDT();
	g_level = !g_level;
	gpio_write(&g_watchdog, g_level);
	if(g_flash)
	{
		ADDLOG_ERROR(LOG_FEATURE_GENERAL, "LSW-3: %s", LSW3_ErrorText(g_flash));
		g_flash = LSW3_OK;
	}
}
