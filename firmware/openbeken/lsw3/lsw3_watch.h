#ifndef LSW3_WATCH_H
#define LSW3_WATCH_H

#include <stdbool.h>
#include <stdint.h>

// Before anything else: looks at what was kept from before the restart
void LSW3_Watch_Begin(void);
// From now on crashes and a main program that stands still leave a trace. Not in safe mode, which has to work whatever happens.
void LSW3_Watch_Start(void);
// Once a second, from the main program
void LSW3_Watch_Beat(uint32_t seconds, uint32_t time, uint32_t freeMemory);
// The next restart is the button's
void LSW3_Watch_ButtonPressed(void);
// Adds the last restart to the file, and keeps the text for the web page. Once, from the main program.
void LSW3_Watch_Report(const char* version);

#endif
