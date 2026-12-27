#include "snapshot.h"

#include <string.h>

#include "../profile.h"

namespace inverter {

namespace {

constexpr size_t IdSize = 32;

struct RangeHead
{
	uint8_t function, count;
	uint16_t start;
};

}

// The id of the profile, then each range: function, count, start, registers
size_t packSnapshot(const Profile& profile, const RegisterStore& registers, void* body, size_t capacity)
{
	uint8_t* const out = static_cast<uint8_t*>(body);
	const size_t idLength = strlen(profile.id());
	if(capacity < IdSize || idLength >= IdSize)
		return 0;
	memset(out, 0, IdSize);
	memcpy(out, profile.id(), idLength);
	size_t used = IdSize;
	for(size_t i = 0; i < registers.ranges(); i++)
	{
		RegisterRange range;
		const uint16_t* values = registers.range(i, range);
		if(!values)
			continue;
		const RangeHead head = { static_cast<uint8_t>(range.function), range.count, range.start };
		const size_t size = range.count * sizeof(uint16_t);
		if(used + sizeof(head) + size > capacity)
			return 0;
		memcpy(out + used, &head, sizeof(head));
		memcpy(out + used + sizeof(head), values, size);
		used += sizeof(head) + size;
	}
	return used;
}

const Profile* unpackSnapshot(const void* body, size_t length, RegisterStore& registers)
{
	const uint8_t* const in = static_cast<const uint8_t*>(body);
	registers.clear();
	if(length < IdSize || in[IdSize - 1])
		return nullptr;
	for(size_t used = IdSize; used < length;)
	{
		RangeHead head;
		if(used + sizeof(head) > length)
			return nullptr;
		memcpy(&head, in + used, sizeof(head));
		used += sizeof(head);
		const size_t size = head.count * sizeof(uint16_t);
		if(!head.count || head.count > RegisterRange::MaxCount || used + size > length)
			return nullptr;
		uint16_t values[RegisterRange::MaxCount];
		memcpy(values, in + used, size);
		used += size;
		if(!registers.save({ static_cast<FunctionCode>(head.function), head.start, head.count }, values))
			return nullptr;
	}
	return findProfile(allProfiles(), static_cast<const char*>(body));
}

}
