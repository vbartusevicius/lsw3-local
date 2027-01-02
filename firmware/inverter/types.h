#pragma once

#include <stddef.h>
#include <stdint.h>

namespace inverter {

using Millis = uint32_t;

// What this firmware asks for itself: reading only, on purpose. What it may write is a ControlWrite, and nothing
// else can be. What other programs in the network send is in modbus_pdu.h.
enum class FunctionCode : uint8_t
{
	ReadHolding = 3,
	ReadInput = 4,
};

struct UnitAddress { uint8_t value; };
struct BaudRate { uint32_t value; };

struct Register
{
	FunctionCode function;
	uint16_t address;
};

struct RegisterRange
{
	FunctionCode function = {};
	uint8_t count = 0;		// before `start`, or each of the many would need two bytes more
	uint16_t start = 0;

	constexpr RegisterRange() = default;
	constexpr RegisterRange(FunctionCode function, uint16_t start, uint8_t count) : function(function), count(count), start(start) {}

	// The wire can carry up to 125 registers in one Modbus frame; guests (ha-solarman, pymodbus) may ask for that many.
	static constexpr uint8_t MaxCount = 125;
	// Our own poller never asks for more than this, so its plan is unchanged.
	static constexpr uint8_t OwnMaxCount = 60;
};

constexpr Register holding(uint16_t address) { return { FunctionCode::ReadHolding, address }; }
constexpr Register input(uint16_t address) { return { FunctionCode::ReadInput, address }; }

// A view of a constant table
template <typename T>
class Span
{
public:
	constexpr Span() : first(nullptr), count(0) {}
	template <size_t N>
	constexpr Span(const T (&table)[N]) : first(table), count(N) {}
	constexpr Span(const T* first, size_t count) : first(first), count(count) {}

	constexpr size_t size() const { return count; }
	constexpr const T& operator[](size_t index) const { return first[index]; }
	constexpr const T* begin() const { return first; }
	constexpr const T* end() const { return first + count; }

private:
	const T* first;
	size_t count;
};

}
