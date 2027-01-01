// What is known about the last restart, as text. No hardware access in here: that is lsw3_watch.c.

#include "lsw3_restart.h"

#include <stdio.h>
#include <string.h>

#define MAGIC 0x4C535733

static uint32_t Check(const RestartRecord* record)
{
	const uint32_t* words = (const uint32_t*)record;
	uint32_t sum = 0x811C9DC5;
	for(size_t i = 0; i < offsetof(RestartRecord, check) / sizeof(uint32_t); i++)
		sum = (sum ^ words[i]) * 16777619u;
	return sum;
}

void LSW3_Restart_Seal(RestartRecord* record)
{
	record->magic = MAGIC;
	record->check = Check(record);
}

RestartCause LSW3_Restart_Cause(const RestartRecord* record)
{
	if(record->magic != MAGIC || record->check != Check(record) || record->cause >= RESTART_POWER)
		return RESTART_POWER;
	return (RestartCause)record->cause;
}

const char* LSW3_Restart_Name(RestartCause cause)
{
	switch(cause)
	{
		case RESTART_ASKED: return "asked";
		case RESTART_BUTTON: return "button";
		case RESTART_NETWORK: return "network";
		case RESTART_CRASH: return "crash";
		case RESTART_HALTED: return "halted";
		case RESTART_STUCK: return "stuck";
		case RESTART_POWER: return "power";
		default: return "unexplained";
	}
}

// Of the year 1970 and later, in UTC
static int WriteTime(uint32_t time, char* out, size_t size)
{
	const uint32_t days = time / 86400 + 719468, era = days / 146097, day = days % 146097;
	const uint32_t year = (day - day / 1460 + day / 36524 - day / 146096) / 365, rest = day - (365 * year + year / 4 - year / 100);
	const uint32_t shifted = (5 * rest + 2) / 153, month = shifted < 10 ? shifted + 3 : shifted - 9;
	return snprintf(out, size, "%u-%02u-%02u %02u:%02u:%02u UTC", (unsigned)(year + era * 400 + (month <= 2)), (unsigned)month,
		(unsigned)(rest - (153 * shifted + 2) / 5 + 1), (unsigned)(time / 3600 % 24), (unsigned)(time / 60 % 60), (unsigned)(time % 60));
}

size_t LSW3_Restart_Line(const RestartRecord* record, const char* version, char* line, size_t size)
{
	const RestartCause cause = LSW3_Restart_Cause(record);
	size_t length = 0;
	line[0] = 0;
#define ADD(...) do { if(length < size) length += (size_t)snprintf(line + length, size - length, __VA_ARGS__); } while(0)
	if(cause == RESTART_POWER)
		ADD("power was off, new firmware, or the button held for 5 s");
	else
	{
		if(record->time && length < size)
			length += (size_t)WriteTime(record->time, line, size);
		else
			ADD("no time");
		ADD(", up %u s, %u free: %s", (unsigned)record->seconds, (unsigned)record->freeMemory, LSW3_Restart_Name(cause));
		if(cause != RESTART_NOTHING)
			ADD(" at %x from %x", (unsigned)record->at, (unsigned)record->from);
		if(cause == RESTART_NOTHING || cause == RESTART_STUCK)
			ADD(" after %u ms, last at %x from %x thread %x", (unsigned)record->late, (unsigned)record->lastAt,
				(unsigned)record->lastFrom, (unsigned)record->lastThread);
		if(cause > RESTART_NETWORK)
		{
			ADD(" thread %x code %x %x %x trace", (unsigned)record->thread, (unsigned)record->code[0], (unsigned)record->code[1],
				(unsigned)record->code[2]);
			for(int i = 0; i < RESTART_TRACE && record->trace[i]; i++)
				ADD(" %x", (unsigned)record->trace[i]);
		}
	}
	ADD(" [started %s]\n", version);
#undef ADD
	if(length >= size)
	{
		length = size - 1;
		line[length - 1] = '\n';
	}
	return length;
}

void LSW3_Restart_Append(char* log, const char* line)
{
	const size_t added = strlen(line);
	size_t length = strnlen(log, RESTART_LOG);
	if(length == RESTART_LOG || added >= RESTART_LOG)	// not our text
		length = 0;
	const char* rest = log;
	while(length && length + added >= RESTART_LOG)
	{
		const char* end = (const char*)memchr(rest, '\n', length);
		const size_t gone = end ? (size_t)(end - rest) + 1 : length;
		rest += gone;
		length -= gone;
	}
	memmove(log, rest, length);
	if(added < RESTART_LOG)
		memcpy(log + length, line, added + 1);
	else
		log[0] = 0;
}
