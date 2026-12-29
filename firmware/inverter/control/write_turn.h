#pragma once

#include "../monitor.h"

namespace inverter {

// Counts writes, because the inverter's memory may wear out. Every write that was handed over counts, also a repeated one.
class WriteBudget
{
public:
	static constexpr size_t MostPerHour = 20;
	static constexpr uint16_t MostPerDay = 200;

	void tick(Millis now);
	void count(Millis now);
	bool allowsAnother() const { return hourCount < MostPerHour && lastDay() < MostPerDay; }
	// Half of them for what the loop and the owner's settings write, so that charging can always be ended
	bool leavesRoom() const { return hourCount < MostPerHour / 2 && lastDay() < MostPerDay * 3 / 4; }
	size_t lastHour() const { return hourCount; }
	uint16_t lastDay() const;	// up to an hour more, never less
	uint32_t total() const { return all; }

private:
	static constexpr size_t Slots = 25;	// hours; the first and last one are incomplete

	Millis recent[MostPerHour] = {};	// oldest first
	size_t hourCount = 0;
	uint8_t slots[Slots] = {};
	size_t slot = 0;
	Millis slotStart = 0;
	uint32_t all = 0;
};

// The only way to the monitor's one seat for writes. Whoever has the turn keeps it until giving it back, so nobody takes
// another's result, and everything written is counted in one place.
class WriteTurn
{
public:
	enum class Writer : uint8_t { Nobody, Battery, StorageMode, ExportLimit, Schedule };

	explicit WriteTurn(Monitor& monitor) : monitor(monitor) {}

	void tick(Millis now) { writes.tick(now); }

	// False while somebody else has it
	bool take(Writer who);
	bool isOf(Writer who) const { return owner == who; }
	void giveBack(Writer who);

	// Takes the turn too. False when the write cannot be handed over now.
	bool submit(Writer who, const ControlWrite& order, Millis now);
	// True once, when the write of `who` has ended
	bool finished(Writer who, WriteState& result);
	// Takes back a write that was not sent yet, and gives back the turn
	bool withdraw(Writer who);

	const WriteBudget& budget() const { return writes; }

private:
	Monitor& monitor;
	WriteBudget writes;
	Writer owner = Writer::Nobody;
	bool waiting = false;	// the monitor has the owner's write
};

}
