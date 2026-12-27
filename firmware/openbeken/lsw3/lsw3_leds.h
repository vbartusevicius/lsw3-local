#ifndef LSW3_LEDS_H
#define LSW3_LEDS_H

#include <stdbool.h>
#include "src/driver/drv_inverter.h"

typedef struct
{
	bool ownNetwork, wifi, mqttWanted, mqtt;
	InverterLink link;
	bool inverterFault, deviceProblem;
	bool willReset;			// the button was held long enough: let go now
	unsigned int rounds;	// of the main program, one a second
	unsigned int answers;	// from the inverter, ever
} LedInputs;

// Starts as all zeros
typedef struct
{
	unsigned int step;
	unsigned int rounds, movedAt;	// the last new round of the main program
	unsigned int beatAt;
	unsigned int answers;
	bool answerLit;
} LedState;

typedef struct { bool net, com, ready; } LedLights;

// To be called every tenth of a second
LedLights LSW3_Leds_Step(LedState* state, const LedInputs* in);

#endif
