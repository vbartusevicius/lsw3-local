#ifndef DRV_INVERTER_NET_H
#define DRV_INVERTER_NET_H

// Lets other programs use the inverter through this logger, on ports 502 and 8899. Read only, unless the owner allows more.
void InverterNetwork_Init(void);
void InverterNetwork_OnEverySecond(void);
// "off", "read", "write", or "write" and the only address that may. False when it is none of them.
bool InverterNetwork_Allow(const char* access);
void InverterNetwork_Stop(void);
unsigned InverterNetwork_ClientCount(void);
unsigned InverterNetwork_ReadCount(void);

#endif
