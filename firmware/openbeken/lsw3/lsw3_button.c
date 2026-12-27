// The button in the case, as docs/hardware.md describes it. A line that is low all the time, or has been since the start, is not
// a press. No hardware access in here.

#include "lsw3_button.h"

bool LSW3_Button_WillReset(const ButtonState* state)
{
	return state->held >= BUTTON_RESET && state->held < BUTTON_STUCK;
}

static ButtonAction Forget(ButtonState* state)
{
	state->idle = state->held = state->up = state->unclear = 0;
	return BUTTON_NOTHING;
}

ButtonAction LSW3_Button_Step(ButtonState* state, ButtonLine line)
{
	if(line == BUTTON_UNCLEAR)
		return ++state->unclear > BUTTON_NOISE ? Forget(state) : BUTTON_NOTHING;
	if(line == BUTTON_DOWN)
	{
		if(state->idle < BUTTON_IDLE || state->up)	// pressed since the start, or it bounces
			return Forget(state);
		if(state->held < BUTTON_STUCK)
			state->held++;
		return BUTTON_NOTHING;
	}
	if(!state->held)
	{
		if(state->unclear)
			Forget(state);
		if(state->idle < BUTTON_IDLE)
			state->idle++;
		return BUTTON_NOTHING;
	}
	if(++state->up < BUTTON_LET_GO)
		return BUTTON_NOTHING;
	const ButtonAction action = LSW3_Button_WillReset(state) ? BUTTON_DO_RESET
		: state->held >= BUTTON_RESTART && state->held < BUTTON_CANCEL ? BUTTON_DO_RESTART : BUTTON_NOTHING;
	Forget(state);
	return action;
}
