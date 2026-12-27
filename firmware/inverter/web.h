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
};

void writeOverview(const Monitor& monitor, const LoggerFacts& logger, Millis now, Text& out);

// As many details as fit, from `index` on: ["name","value","unit"], with commas. Returns the next index, or 0 at the end.
size_t writeDetailRows(const Monitor& monitor, size_t index, Text& out);

// Whether a request that changes something may come from where it says. Any web page the owner visits could send one, but
// no page can lie about its Origin. The arguments are header values, nullptr when the request has none.
// From a script or a program: needs "X-Requested-With: solar", and an Origin, if there is one, that is the logger itself.
bool isOwnRequest(const char* requestedWith, const char* origin, const char* host);
// From a form, which cannot send that header: needs the logger itself as Origin. Browsers from before about 2020 may leave
// the Origin out of a form. Those are refused, because nothing tells them from a foreign page.
bool isOwnForm(const char* requestedWith, const char* origin, const char* host);

// One inverter to choose from: ["id","name",true when it is recognised by itself]
void writeModel(const Profile& profile, Text& out);

}
