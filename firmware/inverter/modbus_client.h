#pragma once

#include "serial_port.h"

namespace inverter {

struct Request
{
	BaudRate baud;
	UnitAddress unit;
	RegisterRange range;
};

enum class Outcome : uint8_t
{
	Answered,
	Refused,	// a valid "no" from the inverter
	Garbled,	// bytes arrived, but no valid answer to this question
	Silent,
};

// Reads registers over Modbus RTU, one request at a time, without blocking
class ModbusClient
{
public:
	explicit ModbusClient(SerialPort& port) : port(port) {}

	bool busy() const { return waiting; }
	bool readyToAsk(Millis now) const { return !waiting && now - quietSince >= QuietTime; }
	void ask(const Request& request, Millis now);
	// True once the request is finished
	bool finished(Millis now, Outcome& outcome);
	void cancel() { waiting = false; }
	const uint16_t* values() const { return registers; }

	static constexpr Millis Timeout = 1000;
	static constexpr Millis QuietTime = 50;	// Sofar needs about 20 ms between frames

private:
	enum class Frame : uint8_t { Incomplete, Data, Exception };
	static constexpr size_t MaxFrame = 5 + 2 * RegisterRange::MaxCount;

	Frame findAnswer(const uint8_t* data, size_t length);

	SerialPort& port;
	Request current = {};
	Millis askedAt = 0;
	Millis quietSince = 0;
	bool waiting = false;
	uint16_t registers[RegisterRange::MaxCount] = {};
};

uint16_t modbusCrc(const uint8_t* data, size_t length);

constexpr size_t ReadRequestLength = 8;
void buildReadRequest(const Request& request, uint8_t (&frame)[ReadRequestLength]);

}
