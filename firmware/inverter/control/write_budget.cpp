#include "write_budget.h"

namespace inverter {

namespace {

constexpr Millis Hour = 3600000;

}

void WriteBudget::tick(Millis now)
{
	size_t old = 0;
	while(old < hourCount && now - recent[old] >= Hour)
		old++;
	for(size_t i = old; i < hourCount; i++)
		recent[i - old] = recent[i];
	hourCount -= old;
	while(now - slotStart >= Hour)
	{
		slotStart += Hour;
		slot = (slot + 1) % Slots;
		slots[slot] = 0;
	}
}

void WriteBudget::count(Millis now)
{
	tick(now);
	if(hourCount == MostPerHour)	// there is room for the latest ones only
	{
		for(size_t i = 1; i < hourCount; i++)
			recent[i - 1] = recent[i];
		hourCount--;
	}
	recent[hourCount++] = now;
	slots[slot]++;
	all++;
}

uint16_t WriteBudget::lastDay() const
{
	uint16_t sum = 0;
	for(const uint16_t count : slots)
		sum = static_cast<uint16_t>(sum + count);
	return sum;
}

}
