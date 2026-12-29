#include "modbus_pdu.h"

#include <string.h>

namespace inverter {

namespace {

enum Function : uint8_t
{
	ReadCoils = 0x01, ReadDiscrete = 0x02, ReadHoldingRegisters = 0x03, ReadInputRegisters = 0x04,
	WriteCoil = 0x05, WriteRegister = 0x06, WriteCoils = 0x0F, WriteRegisters = 0x10, MaskRegister = 0x16, ReadWriteRegisters = 0x17,
};

// The most of each in one request, from the Modbus specification
constexpr uint16_t MostBitsRead = 2000, MostBitsWritten = 1968, MostRead = 125, MostWritten = 123, MostWrittenWithRead = 121;

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
size_t bytesOfBits(uint16_t bits) { return (bits + 7u) / 8; }

bool fits(uint16_t start, uint16_t count, uint16_t most)
{
	return count >= 1 && count <= most && static_cast<uint32_t>(start) + count <= 0x10000;
}

}

PduFault judgePdu(const uint8_t* pdu, size_t length)
{
	const auto check = [](bool good) { return good ? PduFault::None : PduFault::BadCount; };
	const auto range = [&](size_t at, uint16_t most) { return fits(be16(pdu + at), be16(pdu + at + 2), most); };
	switch(length ? pdu[0] : 0)
	{
		case ReadCoils:
		case ReadDiscrete:
			return check(length == 5 && range(1, MostBitsRead));
		case ReadHoldingRegisters:
		case ReadInputRegisters:
			return check(length == 5 && range(1, MostRead));
		case WriteCoil:
		case WriteRegister:
			return check(length == 5);
		case WriteCoils:
			return check(length > 6 && range(1, MostBitsWritten) && pdu[5] == bytesOfBits(be16(pdu + 3)) && length == 6u + pdu[5]);
		case WriteRegisters:
			return check(length > 6 && range(1, MostWritten) && pdu[5] == 2 * be16(pdu + 3) && length == 6u + pdu[5]);
		case MaskRegister:
			return check(length == 7);
		case ReadWriteRegisters:
			return check(length > 10 && range(1, MostRead) && range(5, MostWrittenWithRead) && pdu[9] == 2 * be16(pdu + 7)
				&& length == 10u + pdu[9]);
		default:
			return PduFault::UnknownFunction;
	}
}

bool changesInverter(uint8_t function) { return function > ReadInputRegisters; }

WrittenRange writtenRange(const uint8_t* pdu)
{
	switch(pdu[0])
	{
		case WriteCoil: return { false, be16(pdu + 1), 1 };
		case WriteCoils: return { false, be16(pdu + 1), be16(pdu + 3) };
		case WriteRegister:
		case MaskRegister: return { true, be16(pdu + 1), 1 };
		case WriteRegisters: return { true, be16(pdu + 1), be16(pdu + 3) };
		case ReadWriteRegisters: return { true, be16(pdu + 5), be16(pdu + 7) };
		default: return { false, 0, 0 };
	}
}

ExpectedAnswer expectedAnswer(const uint8_t* pdu)
{
	ExpectedAnswer answer = {};
	// A read tells how many bytes follow. Everything else repeats where it wrote, and how many if it was more than one.
	const auto values = [&](size_t bytes)
	{
		answer.start[1] = static_cast<uint8_t>(bytes);
		answer.compared = 2;
		answer.length = static_cast<uint8_t>(2 + bytes);
	};
	const auto repeats = [&](uint8_t compared, uint8_t length)
	{
		memcpy(answer.start, pdu, compared);
		answer.compared = compared;
		answer.length = length;
	};
	answer.start[0] = pdu[0];
	switch(pdu[0])
	{
		case ReadCoils:
		case ReadDiscrete: values(bytesOfBits(be16(pdu + 3))); break;
		case ReadHoldingRegisters:
		case ReadInputRegisters:
		case ReadWriteRegisters: values(2u * be16(pdu + 3)); break;
		case MaskRegister: repeats(3, 7); break;
		case WriteCoil:
		case WriteRegister: repeats(3, 5); break;
		default: repeats(5, 5); break;
	}
	return answer;
}

}
