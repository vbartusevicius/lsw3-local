#ifndef DRV_INVERTER_STORAGE_H
#define DRV_INVERTER_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The flash chip for what the driver keeps. The board implements these. Erasing only starts it; nothing else may be asked
// while the chip is busy.
bool InverterFlash_IsThere(void);	// the expected chip answers. Also false while it is erasing, and before it was set up.
void InverterFlash_Read(uint32_t address, void* data, uint32_t count);
bool InverterFlash_Program(uint32_t address, const void* data, uint32_t count);
void InverterFlash_EraseSector(uint32_t address);
void InverterFlash_EraseAll(void);
bool InverterFlash_IsBusy(void);

// A counter that runs on whatever the threads do, and starts over after its last number. OpenBeken's own seconds and
// milliseconds count the turns of a loop, and fall behind.
uint32_t InverterClock_Read(void);
uint32_t InverterClock_PerSecond(void);

// Seconds since 1970, 0 while unknown
uint32_t InverterStorage_Time(void);

#ifdef __cplusplus
}

namespace inverter { class Text; }
void InverterStorage_Init(void);
// Under the driver mutex, like the monitor
void InverterStorage_OnEverySecond(void);
bool InverterStorage_NextMessage(inverter::Text& topic, inverter::Text& text);
void InverterStorage_MessageSent(void);
// Whether MQTT can take that many bytes, and a live message after them
bool InverterStorage_MqttHasRoom(size_t length);
// One word for the web page
const char* InverterStorage_State(void);
bool InverterStorage_IsBehind(void);
#endif

#endif
