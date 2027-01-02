#include "decode.h"

namespace inverter {

namespace {

bool pair(const RegisterStore& registers, Register source, uint16_t& first, uint16_t& second)
{
	const Register next = { source.function, static_cast<uint16_t>(source.address + 1) };
	return registers.get(source, first) && registers.get(next, second);
}

int32_t join(uint16_t high, uint16_t low)
{
	return static_cast<int32_t>(static_cast<uint32_t>(high) << 16 | low);
}

bool isLetterOrDigit(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

}

bool unsigned16(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t raw;
	if(!registers.get(source, raw))
		return false;
	value = raw;
	return true;
}

int32_t joinPower(uint16_t high, uint16_t low)
{
	// shortcut: a real power between this and 65,536 would be taken for a wrong one. Raise it for an inverter that gets there
	constexpr int32_t Most = 50000;
	const int32_t value = static_cast<int32_t>(static_cast<uint32_t>(high) << 16 | low);
	const bool isSignOnly = high == 0 || high == 0xFFFF;
	return isSignOnly && (value > Most || value < -Most) ? static_cast<int16_t>(low) : value;
}

bool signed16(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t raw;
	if(!registers.get(source, raw))
		return false;
	value = static_cast<int16_t>(raw);
	return true;
}

bool unsigned32HighFirst(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t high, low;
	if(!pair(registers, source, high, low))
		return false;
	value = join(high, low);
	return value >= 0;
}

bool unsigned32LowFirst(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t low, high;
	if(!pair(registers, source, low, high))
		return false;
	value = join(high, low);
	return value >= 0;
}

bool readSerial(const RegisterStore& registers, Register source, size_t length, char* out, size_t capacity)
{
	out[0] = 0;
	if(length >= capacity)
		return false;
	for(size_t i = 0; i < length; i++)
	{
		uint16_t raw;
		const Register current = { source.function, static_cast<uint16_t>(source.address + i / 2) };
		const char c = registers.get(current, raw) ? static_cast<char>(i % 2 ? raw & 0xFF : raw >> 8) : '\0';
		if(!isLetterOrDigit(c))
		{
			out[0] = 0;
			return false;
		}
		out[i] = c;
	}
	out[length] = 0;
	return true;
}

}
