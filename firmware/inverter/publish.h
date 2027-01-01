#pragma once

#include "logger_facts.h"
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

// An inverter at some moment in the past, read back from storage
struct PastState
{
	const Profile* profile;
	const RegisterStore* registers;
	const Details* details;
	uint32_t time;		// seconds since 1970, 0 while unknown
	bool ageKnown;
	uint32_t age;		// seconds
};
// The first message is like writeState(), the others like writeDetails(). Each also says when it was. False when that message
// would be empty.
size_t pastMessages(const PastState& past);
bool writePast(const PastState& past, size_t message, Text& out);

struct Device
{
	const char* id;		// used in unique ids
	const char* name;
	const char* baseTopic;
	const char* version;
	const char* url;
};

// How the logger itself is doing, as one JSON object
void writeLogger(const LoggerFacts& logger, Text& out);

// The common values as JSON members, "key":value,...
void writeValues(const Monitor& monitor, Text& out);
// The first detail whose name contains `part`, such as "Software Version". False while unknown.
bool writeDetailNamed(const Monitor& monitor, const char* part, Text& out);

// Home Assistant entities of the current inverter: its values, calculated values, texts and yes/no states, those of the logger,
// then the details
size_t entityCount(const Monitor& monitor);
// For which there is a place to remember that Home Assistant knows them
constexpr size_t MaxEntities = 1024;
// "sensor" or "binary_sensor"
const char* entityComponent(const Monitor& monitor, size_t index);
void writeEntityKey(const Monitor& monitor, size_t index, Text& out);
bool entityHasValue(const Monitor& monitor, size_t index);
void writeDiscovery(const Monitor& monitor, size_t index, const Device& device, Text& out);
// The part of it about the device, with a comma first. Needs a known inverter.
void writeDevice(const Monitor& monitor, const Device& device, Text& out);

}
