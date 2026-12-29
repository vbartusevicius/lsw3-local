#ifndef LSW3_WIFI_WAIT_H
#define LSW3_WIFI_WAIT_H

#include <stdbool.h>

// Tenths of a second. The SDK tries 4 times to join a network, with up to 6 s for that and 20 s for an address each time,
// after up to 10 scans. The external watchdog acts after 180 s at the earliest, and the chip's own 10 s after the last feed.
#define WIFI_WAIT_FEED	10
#define WIFI_WAIT_MOST	1400

// Starts as all zeros
typedef struct { unsigned int waited; } WifiWait;

// To be called every tenth of a second. True when the watchdog is to be fed because the main program, which feeds it
// otherwise, waits for the Wi-Fi part of the SDK. Not for ever: that part may hang, too.
bool LSW3_WifiWait_Step(WifiWait* state, bool waiting);

#endif
