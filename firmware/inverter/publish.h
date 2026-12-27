#pragma once

#include "monitor.h"
#include "text.h"

namespace inverter {

// The number as people read it, for example -12.34
void writeNumber(Text& out, int32_t value, uint8_t decimals);

// All known values as one JSON object
void writeState(const Monitor& monitor, Text& out);

// The other values of the inverter, a few in each message so none gets too long
constexpr size_t DetailsPerMessage = 12;
size_t detailMessages(const Monitor& monitor);
// Returns how many values it holds
size_t writeDetails(const Monitor& monitor, size_t message, Text& out);

struct Device
{
	const char* id;		// used in unique ids
	const char* name;
	const char* baseTopic;
};

// Home Assistant entities of the current inverter: its sensors, then state, mode and faults, then the details
size_t entityCount(const Monitor& monitor);
void writeEntityKey(const Monitor& monitor, size_t index, Text& out);
bool entityHasValue(const Monitor& monitor, size_t index);
void writeDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out);

}
