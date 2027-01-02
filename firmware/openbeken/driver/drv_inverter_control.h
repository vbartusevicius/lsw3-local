#ifndef DRV_INVERTER_CONTROL_H
#define DRV_INVERTER_CONTROL_H

// Battery control. Everything here does nothing until the owner turns control on.

#include <stddef.h>

#include "inverter/message_listener.h"

namespace inverter { class Text; struct Device; }

// These three run inside the driver's own calls, which hold the driver mutex
void InverterControl_Init(void);
void InverterControl_OnEverySecond(void);
bool InverterControl_IsOn(void);

// One setting, "control" on or off, or "storage_mode". Takes the driver mutex itself, so not while holding it.
bool InverterControl_Command(const char* key, const char* value, inverter::Origin by);

// With the driver mutex: everything about control as JSON
void InverterControl_WriteState(inverter::Text& out);
// With the driver mutex: the rules of a Sofar that are known, as JSON
void InverterControl_WriteRules(inverter::Text& out);
// What an experiment changes, one setting at a time, and what to do first. False when there are no more
bool InverterControl_WritePlan(size_t index, const char* separator, inverter::Text& out);
const char* InverterControl_Advice(void);
// With the driver mutex, while MQTT is connected: sends the next message about control. False when there is none.
bool InverterControl_SendNext(const char* discoveryPrefix, const inverter::Device& device, char* buffer, size_t size);
void InverterControl_AnnounceAgain(void);

#endif
