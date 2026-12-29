#pragma once

#include "monitor.h"
#include "text.h"

namespace inverter {

// The documents the web page reads. A missing member means unknown.

struct LoggerFacts
{
	const char* name;
	const char* version;
	const char* mqtt;
	uint32_t uptimeSeconds;
	int signal;				// dBm
	unsigned clients;
	unsigned clientReads;
	unsigned freeMemory;
	const char* storage;	// "working", "no_chip", "clearing", "failed"
	bool behind;			// MQTT has not got everything yet
	uint32_t time;			// seconds since 1970, 0 while unknown
	const char* restart;	// why it started: "power", "asked", "button", "crash", "halted", "stuck", "unexplained"
};

void writeOverview(const Monitor& monitor, const LoggerFacts& logger, Millis now, Text& out);

// As many details as fit, from `index` on: ["name","value","unit"], with commas. Returns the next index, or 0 at the end.
size_t writeDetailRows(const Monitor& monitor, size_t index, Text& out);

// A second check, after the guard in front of all pages (openbeken/lsw3/lsw3_guard.h), for what controls the battery: needs
// "X-Requested-With: solar", and an Origin, if there is one, that is the logger itself. The arguments are header values,
// nullptr when the request has none.
bool isOwnRequest(const char* requestedWith, const char* origin, const char* host);

// One inverter to choose from: ["id","name",true when it is recognised by itself]
void writeModel(const Profile& profile, Text& out);

}
