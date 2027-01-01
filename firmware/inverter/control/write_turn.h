#pragma once

#include "../monitor.h"

namespace inverter {

// The only way to the monitor's one seat for writes. Whoever has the turn keeps it until giving it back, so nobody takes
// another's result, and everything written is counted in one place.
class WriteTurn
{
public:
	enum class Writer : uint8_t { Nobody, Battery, StorageMode, ExportLimit, Schedule, Setting };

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
