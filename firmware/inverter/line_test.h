#pragma once

#include "modbus_client.h"

namespace inverter {

// For finding out why an inverter does not answer: sends one read request, or nothing, and keeps every byte that comes
// back with the time of the first and the last one.
class LineTest
{
public:
	explicit LineTest(SerialPort& port) : port(port) {}

	// Only listens when there is no request
	void begin(BaudRate baud, const Request* request, Millis duration, Millis now);
	void tick(Millis now);
	void stop() { active = false; }

	bool running() const { return active; }
	size_t length() const { return used; }
	const uint8_t* bytes() const { return data; }
	Millis firstByteAfter() const { return firstAt; }
	Millis lastByteAfter() const { return lastAt; }

	static constexpr size_t Capacity = 512;

private:
	SerialPort& port;
	bool active = false;
	Millis startedAt = 0;
	Millis duration = 0;
	Millis firstAt = 0;
	Millis lastAt = 0;
	size_t used = 0;
	uint8_t data[Capacity] = {};
};

}
