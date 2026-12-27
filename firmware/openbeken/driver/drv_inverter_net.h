#ifndef DRV_INVERTER_NET_H
#define DRV_INVERTER_NET_H

// Lets other programs read the inverter through this logger, on ports 502 and 8899. Read only.
void InverterNetwork_Init(void);
void InverterNetwork_Stop(void);
unsigned InverterNetwork_ClientCount(void);
unsigned InverterNetwork_ReadCount(void);

#endif
