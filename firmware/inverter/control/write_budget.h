#pragma once

#include "../types.h"

namespace inverter {

// Counts writes, because the inverter's memory may wear out. Every write that was handed over counts, also a repeated one.
class WriteBudget
{
public:
	static constexpr size_t MostPerHour = 20;
	static constexpr uint16_t MostPerDay = 200;
	static constexpr size_t KeptForSwitches = 4;

	void tick(Millis now);
	void count(Millis now);
	bool allowsAnother() const { return hourCount < MostPerHour && lastDay() < MostPerDay; }
	// Half of them for what the loop and the owner's settings write, so that charging can always be ended
	bool leavesRoom() const { return hourCount < MostPerHour / 2 && lastDay() < MostPerDay * 3 / 4; }
	// The last ones are for turning something off after a schedule was changed step by step
	bool leavesSwitches() const { return hourCount < MostPerHour - KeptForSwitches; }
	size_t lastHour() const { return hourCount; }	// never more than MostPerHour, also when there were
	uint16_t lastDay() const;	// up to an hour more, never less
	uint32_t total() const { return all; }

private:
	static constexpr size_t Slots = 25;	// hours; the first and last one are incomplete

	Millis recent[MostPerHour] = {};	// oldest first
	size_t hourCount = 0;
	uint16_t slots[Slots] = {};
	size_t slot = 0;
	Millis slotStart = 0;
	uint32_t all = 0;
};

}
