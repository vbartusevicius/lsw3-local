#pragma once

#include "../publish.h"

namespace inverter {

// Home Assistant's controls and the text about control. They exist only while control is on. A Sofar has those of battery control and of its
// modes, other inverters one for each setting of their profile.
size_t controlEntityCount(const Profile& profile);
// "select", "number", "switch", "text" or "sensor"
const char* controlEntityComponent(const Profile& profile, size_t index);
const char* controlEntityKey(const Profile& profile, size_t index);
// False while the inverter has not told the setting. Not every model has each of them.
bool controlEntityIsKnown(const Monitor& monitor, size_t index);
// Needs a known inverter
void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out);

}
