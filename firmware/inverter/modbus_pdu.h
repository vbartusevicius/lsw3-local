#pragma once

#include <stddef.h>
#include <stdint.h>

namespace inverter {

// What Modbus calls a PDU: the function and what belongs to it, without unit and checksum. Here for what other programs send,
// which is passed on as it is.
constexpr size_t LongestPdu = 253;

// The numbers are Modbus' own exception codes
enum class PduFault : uint8_t { None = 0, UnknownFunction = 1, BadCount = 3 };

// Only functions whose answer has a known length, and only requests that are as long as they say
PduFault judgePdu(const uint8_t* pdu, size_t length);

// For the functions that judgePdu() accepts:
bool changesInverter(uint8_t function);

struct WrittenRange
{
	bool registers;		// false: single bits, "coils"
	uint16_t start;
	uint16_t count;
};
WrittenRange writtenRange(const uint8_t* pdu);

// How a good answer begins, and how long it is
struct ExpectedAnswer
{
	uint8_t start[5];
	uint8_t compared;
	uint8_t length;
};
ExpectedAnswer expectedAnswer(const uint8_t* pdu);

}
