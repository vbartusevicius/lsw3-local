#pragma once

#include "modbus_client.h"

namespace inverter {

// Something that needs a series of reads: finding out what the inverter is, or following its values
class Activity
{
public:
	// False when there is nothing to ask right now
	virtual bool next(Millis now, Request& request) = 0;
	virtual void done(const Request& request, Outcome outcome, const uint16_t* values) = 0;

protected:
	~Activity() = default;
};

}
