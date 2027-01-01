#ifndef LSW3_WATCH_H
#define LSW3_WATCH_H

#include <stdbool.h>
#include <stdint.h>
#include "lsw3_restart.h"

// Before anything else: looks at what was kept from before the restart
void LSW3_Watch_Begin(void);
// From now on crashes and a main program that stands still leave a trace. Not in safe mode, which has to work whatever happens.
void LSW3_Watch_Start(void);
// Once a second, from the main program
void LSW3_Watch_Beat(uint32_t seconds, uint32_t time, uint32_t freeMemory);
// Why this program restarts the logger next, if it was not just asked to
void LSW3_Watch_NextRestart(RestartCause cause);
// Why it started this time
RestartCause LSW3_Watch_LastRestart(void);
// Adds the last restart to the file, and keeps the text for the web page. Once, from the main program.
void LSW3_Watch_Report(const char* version);

#endif
