#include "register_store.h"

namespace inverter {

void RegisterStore::clear()
{
	slotCount = 0;
	valueCount = 0;
}

RegisterStore::Slot* RegisterStore::find(const RegisterRange& range)
{
	for(size_t i = 0; i < slotCount; i++)
		if(slots[i].range.function == range.function && slots[i].range.start == range.start)
			return &slots[i];
	return nullptr;
}

bool RegisterStore::save(const RegisterRange& range, const uint16_t* source)
{
	Slot* slot = find(range);
	if(!slot)
	{
		if(slotCount == maxSlots || valueCount + range.count > maxValues)
			return false;
		slot = &slots[slotCount++];
		slot->offset = static_cast<uint16_t>(valueCount);
		slot->capacity = range.count;
		valueCount += range.count;
	}
	if(range.count > slot->capacity)
		return false;
	slot->range = range;
	slot->known = true;
	for(size_t i = 0; i < range.count; i++)
		values[slot->offset + i] = source[i];
	return true;
}

void RegisterStore::forget(const RegisterRange& range)
{
	if(Slot* slot = find(range))
		slot->known = false;
}

const uint16_t* RegisterStore::range(size_t index, RegisterRange& range) const
{
	range = slots[index].range;
	return slots[index].known ? values + slots[index].offset : nullptr;
}

bool RegisterStore::get(Register source, uint16_t& value) const
{
	for(size_t i = 0; i < slotCount; i++)
	{
		const Slot& slot = slots[i];
		if(!slot.known || slot.range.function != source.function || source.address < slot.range.start
			|| source.address - slot.range.start >= slot.range.count)
			continue;
		value = values[slot.offset + source.address - slot.range.start];
		return true;
	}
	return false;
}

}
