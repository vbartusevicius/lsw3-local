#pragma once

#include "control/control_write.h"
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

// Talks to the inverter over Modbus RTU, one request at a time, without blocking.
// The caller (Monitor) tracks whose request is on the wire.
class ModbusClient
{
public:
	explicit ModbusClient(SerialPort& port) : port(port) {}

	bool busy() const { return waiting; }
	bool readyToAsk(Millis now) const { return !waiting && now - quietSince >= QuietTime; }
	void ask(const Request& request, Millis now);
	// Answered means that the inverter confirmed it. Without an answer it may still have been carried out.
	void ask(const ControlWrite& write, BaudRate baud, UnitAddress unit, Millis now);
	// True once the request is finished
	bool finished(Millis now, Outcome& outcome);
	void cancel() { waiting = false; }
	const uint16_t* values() const { return registers; }
	// The exception code of the last Refused answer (0 when not refused)
	uint8_t refusal() const { return refusalCode; }

	static constexpr Millis Timeout = 1000;
	static constexpr Millis QuietTime = 50;	// Sofar needs about 20 ms between frames

private:
	enum class Frame : uint8_t { Incomplete, Data, Exception };
	static constexpr size_t MaxFrame = 5 + 2 * RegisterRange::MaxCount;

	Frame findAnswer(const uint8_t* data, size_t length);
	void begin(const uint8_t* frame, size_t length, uint8_t function, Millis now);

	SerialPort& port;
	Request current = {};
	uint8_t function = 0;
	uint8_t expected[4] = {};	// of the confirmation of a write: where and how many
	Millis askedAt = 0;
	Millis quietSince = 0;
	bool waiting = false;
	uint8_t refusalCode = 0;
	uint16_t registers[RegisterRange::MaxCount] = {};
};

uint16_t modbusCrc(const uint8_t* data, size_t length);

constexpr size_t ReadRequestLength = 8;
void buildReadRequest(const Request& request, uint8_t (&frame)[ReadRequestLength]);

}
