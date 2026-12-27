#include "write_turn.h"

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
	if(hourCount < MostPerHour)
		recent[hourCount++] = now;
	slots[slot]++;
	all++;
}

uint16_t WriteBudget::lastDay() const
{
	uint16_t sum = 0;
	for(const uint8_t count : slots)
		sum = static_cast<uint16_t>(sum + count);
	return sum;
}

bool WriteTurn::take(Writer who)
{
	if(owner == Writer::Nobody)
		owner = who;
	return owner == who;
}

void WriteTurn::giveBack(Writer who)
{
	if(owner == who && !waiting)
		owner = Writer::Nobody;
}

bool WriteTurn::submit(Writer who, const ControlWrite& order, Millis now)
{
	if(waiting || !writes.allowsAnother() || monitor.writeState() == WriteState::Waiting || !take(who))
		return false;
	if(!monitor.requestWrite(order))
		return false;
	waiting = true;
	writes.count(now);
	return true;
}

bool WriteTurn::finished(Writer who, WriteState& result)
{
	if(owner != who || !waiting || monitor.writeState() == WriteState::Waiting)
		return false;
	waiting = false;
	result = monitor.writeState();
	monitor.forgetWrite();
	if(result == WriteState::Idle)	// somebody else took the result away
		result = WriteState::Unconfirmed;
	return true;
}

bool WriteTurn::withdraw(Writer who)
{
	if(owner != who || !waiting || !monitor.cancelWrite())
		return false;
	waiting = false;
	owner = Writer::Nobody;
	return true;
}

}
