// What the three LEDs mean: docs/leds.md. Dark with short flashes is good, and every flash comes from something that was
// really done, so that a program that hangs cannot look healthy. No hardware access in here.

#include "lsw3_leds.h"

#define BEAT_ROUNDS		3	// rounds of the main program between two flashes
#define SECOND_FLASH	3	// tenths of a second after the first one
#define STUCK_STEPS		100

static bool Fast(const LedState* state) { return state->step % 2 == 0; }
static bool Slow(const LedState* state) { return state->step % 20 < 10; }

static bool Net(const LedState* state, const LedInputs* in, unsigned int sinceBeat)
{
	if(in->ownNetwork)
		return Fast(state);
	if(!in->wifi)
		return Slow(state);
	return sinceBeat == 0 || (in->mqttWanted && !in->mqtt && sinceBeat == SECOND_FLASH);
}

// Answers that come faster than it can flash share one
static bool Com(LedState* state, const LedInputs* in)
{
	state->answerLit = !state->answerLit && in->answers != state->answers;
	if(state->answerLit)
		state->answers = in->answers;
	return in->link == INVERTER_LINK_UNKNOWN ? Fast(state) : state->answerLit;
}

LedLights LSW3_Leds_Step(LedState* state, const LedInputs* in)
{
	state->step++;
	if(in->rounds != state->rounds)
	{
		state->movedAt = state->step;
		if(in->rounds / BEAT_ROUNDS != state->rounds / BEAT_ROUNDS)
			state->beatAt = state->step;
		state->rounds = in->rounds;
	}
	const unsigned int sinceBeat = state->step - state->beatAt;
	const bool problem = in->deviceProblem || state->step - state->movedAt > STUCK_STEPS;
	LedLights lights;
	lights.net = Net(state, in, sinceBeat);
	lights.com = Com(state, in);
	lights.ready = problem ? Fast(state) : in->inverterFault ? Slow(state) : sinceBeat == 0;
	if(in->willReset)
		lights.net = lights.com = lights.ready = true;
	return lights;
}
