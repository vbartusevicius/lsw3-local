#ifndef LSW3_RESCUE_H
#define LSW3_RESCUE_H

#include <stdbool.h>

// Once a new version has failed to start RESCUE_STARTS times, the bootloader is told to wait for an app over USB from the next
// failure on. More than OpenBeken needs for its safe mode, which gets its chance first if the failure comes within 5 s.
#define RESCUE_STARTS	6
#define RESCUE_PROVEN	90	// seconds with a network: enough to update it over the web, so it needs no computer even if it fails later

// As early as possible, after LSW3_Flash_Init()
int LSW3_Rescue_Begin(const char* version);
// Known from the flash, so it is true only once for each version, whatever happens to the memory. False if that failed.
bool LSW3_Rescue_IsFirstStart(void);
// This version runs and can be updated over the network. Once is enough; more often does no harm.
int LSW3_Rescue_Proven(void);

#endif
