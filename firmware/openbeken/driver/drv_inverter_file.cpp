extern "C" {
#include "../new_common.h"
#include "../quicktick.h"
#include "../logging/logging.h"
#include "../cmnds/cmd_public.h"
#include "../hal/hal_ota.h"
int lfs_present();
}

#include "drv_inverter_file.h"

#if ENABLE_DRIVER_INVERTER

const char* InverterFile::load()
{
	saved[0] = 0;
	byte* text = lfs_present() ? LFS_ReadFile(name) : nullptr;
	if(text)
		snprintf(saved, sizeof(saved), "%s", reinterpret_cast<const char*>(text));	// too long is damaged anyway
	free(text);
	return saved;
}

void InverterFile::standsFor(const char* line)
{
	snprintf(saved, sizeof(saved), "%s", line);
	strcpy(tried, saved);
}

bool InverterFile::everySecond(const char* line, bool urgent)
{
	if(!strcmp(line, saved))
		return false;
	if(strcmp(line, tried))
		failures = 0;
	snprintf(tried, sizeof(tried), "%s", line);
	const bool tooSoon = attempted.isRunning() && !attempted.passed(g_timeMs, Pause) && !(urgent && !failures);
	if(tooSoon || failures >= MostFailures || OTA_GetProgress() != -1)
		return false;
	attempted.start(g_timeMs);
	const int length = static_cast<int>(strlen(line));
	if(LFS_WriteFile(name, reinterpret_cast<const byte*>(line), length, false) == length)
	{
		strcpy(saved, tried);
		return true;
	}
	if(++failures == MostFailures)
		ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: could not save %s", name);
	return false;
}

#endif
