// OpenBeken's main program stands still while the SDK connects to a network. No hardware access in here.

#include "lsw3_wifi_wait.h"

bool LSW3_WifiWait_Step(WifiWait* state, bool waiting)
{
	if(!waiting)
	{
		state->waited = 0;
		return false;
	}
	if(state->waited >= WIFI_WAIT_MOST)
		return false;
	return ++state->waited % WIFI_WAIT_FEED == 0;
}
