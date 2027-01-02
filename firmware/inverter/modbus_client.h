#pragma once

#include "control/control_write.h"
#include "message_listener.h"
#include "modbus_pdu.h"
#include "serial_port.h"

namespace inverter {

struct Request
{
	BaudRate baud;
	UnitAddress unit;
	RegisterRange range;
};

// Talks to the inverter over Modbus RTU, one request at a time, without blocking.
// The caller (Monitor) tracks whose request is on the wire.
class ModbusClient
{
public:
	explicit ModbusClient(SerialPort& port) : port(port) {}

	// nullptr for nobody
	void tell(MessageListener* who) { listener = who; }
	// On whose behalf the next one is asked
	void askFor(Origin who, IpAddress from) { origin = who; program = from; }

	bool busy() const { return waiting; }
	bool readyToAsk(Millis now) const { return !waiting && now - quietSince >= QuietTime; }
	void ask(const Request& request, Millis now);
	// Answered means that the inverter confirmed it. Without an answer it may still have been carried out.
	void ask(const ControlWrite& write, UnitAddress unit, Millis now);
	// Something that judgePdu() found good, unchanged
	void ask(UnitAddress unit, const uint8_t* pdu, size_t length, Millis now);
	// True once the request is finished
	bool finished(Millis now, Outcome& outcome);
	void cancel() { waiting = false; }
	// Of an answered read of registers, as many as we ask for ourselves
	const uint16_t* values() const { return registers; }
	// Of any answered request: the function and what follows it
	const uint8_t* answer() const { return answerPdu; }
	size_t answerLength() const { return expected.length; }
	// The exception code of the last Refused answer (0 when not refused)
	uint8_t refusal() const { return refusalCode; }

	static constexpr Millis Timeout = 1000;
	static constexpr Millis QuietTime = 50;	// Sofar needs about 20 ms between frames

private:
	enum class Frame : uint8_t { Incomplete, Data, Exception };
	static constexpr size_t MaxFrame = 1 + LongestPdu + 2;

	// `data` and `length` become those of the answer, without checksum, when there is one
	Frame findAnswer(const uint8_t*& data, size_t& length);
	void keep(const uint8_t* pdu);

	SerialPort& port;
	MessageListener* listener = nullptr;
	Origin origin = Origin::Logger;
	IpAddress program = 0;
	UnitAddress asked = {};
	ExpectedAnswer expected = {};
	Millis askedAt = 0;
	Millis quietSince = 0;
	bool waiting = false;
	uint8_t refusalCode = 0;
	uint16_t registers[RegisterRange::OwnMaxCount] = {};
	uint8_t answerPdu[LongestPdu] = {};
};

uint16_t modbusCrc(const uint8_t* data, size_t length);

constexpr size_t ReadRequestLength = 8;
void buildReadRequest(const Request& request, uint8_t (&frame)[ReadRequestLength]);

}
