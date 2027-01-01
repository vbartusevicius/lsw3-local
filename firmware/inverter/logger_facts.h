#pragma once

#include <stdint.h>

namespace inverter {

// About the logger itself, for the web page and MQTT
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

}
