#pragma once

#include <stddef.h>
#include <stdint.h>

namespace inverter {

using Millis = uint32_t;

// There is no code for writing on purpose: nothing built on these types can change an inverter.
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
	FunctionCode function;
	uint16_t start;
	uint8_t count;

	static constexpr uint8_t MaxCount = 60;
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
