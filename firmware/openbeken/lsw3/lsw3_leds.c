// What the three LEDs mean. Lit is good, regular blinking needs a look. No hardware access in here.

#include "lsw3_leds.h"

static LedPattern NetPattern(const LedInputs* in)
{
	if(in->ownNetwork)
		return LED_FAST;
	if(!in->wifi)
		return LED_SLOW;
	return in->mqttWanted && !in->mqtt ? LED_WINK : LED_ON;
}

static LedPattern ComPattern(const LedInputs* in)
{
	switch(in->link)
	{
		case INVERTER_LINK_ONLINE:
			return LED_ON;
		case INVERTER_LINK_UNKNOWN:
			return LED_FAST;
		case INVERTER_LINK_SILENT:
			return LED_SLOW;
		default:
			return LED_OFF;
	}
}

void LSW3_Leds_Choose(const LedInputs* in, LedPattern* net, LedPattern* com, LedPattern* ready)
{
	*net = NetPattern(in);
	*com = ComPattern(in);
	*ready = in->deviceProblem ? LED_FAST : in->inverterFault ? LED_SLOW : LED_HEARTBEAT;
}

// `step` counts tenths of a second
int LSW3_Leds_IsLit(LedPattern pattern, unsigned int step)
{
	switch(pattern)
	{
		case LED_ON:
			return 1;
		case LED_FAST:
			return step % 2 == 0;
		case LED_SLOW:
			return step % 20 < 10;
		case LED_WINK:
			return step % 20 >= 2;
		case LED_HEARTBEAT:
			return step % 50 != 0;
		default:
			return 0;
	}
}
