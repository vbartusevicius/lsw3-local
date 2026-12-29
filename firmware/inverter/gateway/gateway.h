#pragma once

#include "../modbus_pdu.h"
#include "../types.h"

#include <stddef.h>
#include <stdint.h>

namespace inverter {

enum class Protocol : uint8_t
{
	ModbusTcp,
	SolarmanV5,
};

enum class ParseStatus : uint8_t
{
	NeedMore,
	Complete,
	Bad,	// the frame is damaged; the caller should close the connection
};

struct ParseResult
{
	ParseStatus status;
	size_t consumed;	// how many bytes the caller should advance past
};

// What the server needs to answer a request. Filled by parseRequest.
struct NetRequest
{
	Protocol protocol;
	uint16_t transaction;	// Modbus TCP transaction id
	uint16_t sequence;		// Solarman V5 sequence (echoed in the answer)
	uint32_t serial;		// Solarman V5 serial (echoed in the answer; 0 means "use our own")
	UnitAddress unit;		// the unit byte the client sent (echoed in the answer)
	const uint8_t* pdu;		// the function and what follows it, in the caller's own bytes
	size_t pduLength;
	PduFault fault;			// anything but None must not reach the inverter
};

// Own serial is passed in at construction; no global setter.
class Gateway
{
public:
	static constexpr size_t MaxRequest = 300, MaxAnswer = 300;

	explicit Gateway(uint32_t ownSerial) : ownSerialValue(ownSerial) {}

	// Sniffs both protocols from a stream of bytes. Needs at least 4 bytes to tell them apart.
	ParseResult parseRequest(const uint8_t* data, size_t length, NetRequest& request) const;

	// Writes an answer of the inverter, the function and what follows it, into out. Returns the length, or 0 on error.
	size_t writeAnswer(const NetRequest& request, const uint8_t* pdu, size_t length, uint8_t* out, size_t capacity) const;

	// Writes a Modbus exception frame. Returns the length, or 0 on error.
	size_t writeException(const NetRequest& request, uint8_t code, uint8_t* out, size_t capacity) const;

private:
	uint32_t ownSerialValue;
};

}
