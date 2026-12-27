#pragma once

#include "../publish.h"

namespace inverter {

// Home Assistant's controls and the text about control. They exist only while control is on.
size_t controlEntityCount();
// "select", "number" or "sensor"
const char* controlEntityComponent(size_t index);
const char* controlEntityKey(size_t index);
// Needs a known inverter
void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out);

}
