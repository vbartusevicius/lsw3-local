#pragma once

#include "guest_access.h"
#include "types.h"

namespace inverter {

// Who wants something from the inverter
enum class Origin : uint8_t { Logger, WebPage, Mqtt, Console, Program };

enum class Outcome : uint8_t
{
	Answered,
	Refused,	// a valid "no" from the inverter
	Garbled,	// bytes arrived, but no valid answer to this question
	Silent,
};

// Hears everything that is said on the inverter's line. Must not take long.
class MessageListener
{
public:
	// Unit and what follows it, without the checksum. `from` only of a program
	virtual void asked(Origin by, IpAddress from, const uint8_t* message, size_t length, Millis now) = 0;
	// The same of the answer, but all that arrived when it was garbled
	virtual void answered(Outcome outcome, const uint8_t* message, size_t length, Millis now) = 0;

protected:
	~MessageListener() = default;
};

}
