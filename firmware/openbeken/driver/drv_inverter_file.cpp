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

// An empty file is what a power cut leaves, so "nothing" has a text, too
static const char Nothing[] = "0\n";

bool SafeFile::load(bool (*take)(const char* line))
{
	bool isFound = false, isTaken = false;
	bool same = true;
	for(const char* name : names)
	{
		byte* const text = lfs_present() ? LFS_ReadFile(name) : nullptr;
		const char* const line = text ? reinterpret_cast<const char*>(text) : "";
		if(isTaken)
			same = same && !strcmp(line, saved[0] ? saved : Nothing);
		else if(line[0])
		{
			isFound = true;
			const char* const content = strcmp(line, Nothing) ? line : "";
			isTaken = strlen(line) < sizeof(saved) && take(content);
			if(isTaken)
				strcpy(saved, content);
			same = isTaken && name == names[0];
		}
		free(text);
	}
	isKnown = isTaken ? same : !isFound;
	return isTaken || !isFound;
}

bool SafeFile::store(const char* name, const char* text)
{
	const int length = static_cast<int>(strlen(text));
	if(LFS_WriteFile(name, reinterpret_cast<const byte*>(text), length, false) != length)
		return false;
	byte* const found = LFS_ReadFile(name);	// a failure while closing the file is not reported
	const bool good = found && !strcmp(reinterpret_cast<const char*>(found), text);
	free(found);
	return good;
}

void SafeFile::everySecond(const char* line)
{
	if(strcmp(line, tried))
		failures = 0;
	snprintf(tried, sizeof(tried), "%s", line);
	if(holds(line))
	{
		failures = 0;
		return;
	}
	if(failures >= MostFailures || (failures && !failed.passed(g_timeMs, Pause)) || OTA_GetProgress() != -1)
		return;
	isKnown = false;
	for(const char* name : names)
		if(!store(name, line[0] ? line : Nothing))	// the other copy stays as it is
		{
			failed.start(g_timeMs);
			if(++failures == MostFailures)
				ADDLOG_ERROR(LOG_FEATURE_DRV, "Inverter: could not save %s", name);
			return;
		}
	strcpy(saved, tried);
	isKnown = true;
}

#endif
