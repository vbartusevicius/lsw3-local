#pragma once

#include "types.h"

namespace inverter {

// The latest registers read from the inverter. What was not read is unknown, never zero.
class RegisterStore
{
public:
	struct Slot
	{
		RegisterRange range;
		uint16_t offset;
		uint8_t capacity;
		bool known;
	};

	void clear();
	// False when there is no room left
	bool save(const RegisterRange& range, const uint16_t* values);
	void forget(const RegisterRange& range);
	bool get(Register source, uint16_t& value) const;
	// Everything that is known, range by range. nullptr for one that is not.
	size_t ranges() const { return slotCount; }
	const uint16_t* range(size_t index, RegisterRange& range) const;

protected:
	RegisterStore(Slot* slots, size_t maxSlots, uint16_t* values, size_t maxValues)
		: slots(slots), maxSlots(maxSlots), values(values), maxValues(maxValues) {}
	~RegisterStore() = default;
	RegisterStore(const RegisterStore&) = delete;
	RegisterStore& operator=(const RegisterStore&) = delete;

private:
	Slot* find(const RegisterRange& range);

	Slot* slots;
	size_t maxSlots;
	size_t slotCount = 0;
	uint16_t* values;
	size_t maxValues;
	size_t valueCount = 0;
};

template <size_t Ranges, size_t Registers>
class SizedRegisterStore final : public RegisterStore
{
public:
	SizedRegisterStore() : RegisterStore(slotMemory, Ranges, valueMemory, Registers) {}

private:
	Slot slotMemory[Ranges] = {};
	uint16_t valueMemory[Registers] = {};
};

}
