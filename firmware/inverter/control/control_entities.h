#pragma once

#include "../publish.h"
#include "control_settings.h"

namespace inverter {

struct ControlEntity
{
	const char* component;	// "select", "number", "switch", "text" or "sensor"
	const char* key;
	const char* name;
	const char* member;		// in the report
	const char* value;		// a template for it, or nullptr for the member itself
	const char* more = "";	// further parts of the announcement
	bool hidden = false;	// Home Assistant adds it, but the user has to enable it there
	const char* topic = "control";
};
constexpr const char* RulesTopic = "rules";

// Home Assistant's controls and the text about control. They exist only while control is on: one for each setting of the profile, those of
// battery control where the inverter takes it, and what the profile adds itself.
size_t controlEntityCount(const Profile& profile);
const char* controlEntityComponent(const Profile& profile, size_t index);
const char* controlEntityKey(const Profile& profile, size_t index);
// False for those of an experiment that the owner has not turned on
bool controlEntityIsOffered(const Profile& profile, const ControlSettings& settings, size_t index);
// Whether one of them needs the topic with the rules
bool hasRules(const Profile& profile);
// False while the inverter has not told the setting. Not every model has each of them.
bool controlEntityIsKnown(const Monitor& monitor, size_t index);
// Needs a known inverter
void writeControlDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out);

}
