#ifndef LSW3_LEDS_H
#define LSW3_LEDS_H

#include <stdbool.h>
#include "src/driver/drv_inverter.h"

typedef enum { LED_OFF, LED_ON, LED_FAST, LED_SLOW, LED_WINK, LED_HEARTBEAT } LedPattern;

typedef struct
{
	bool ownNetwork, wifi, mqttWanted, mqtt;
	InverterLink link;
	bool inverterFault, deviceProblem;
} LedInputs;

void LSW3_Leds_Choose(const LedInputs* in, LedPattern* net, LedPattern* com, LedPattern* ready);
int LSW3_Leds_IsLit(LedPattern pattern, unsigned int step);

#endif
