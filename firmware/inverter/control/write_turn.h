#pragma once

#include "../monitor.h"

namespace inverter {

// The only way to the monitor's one seat for writes. Whoever has the turn keeps it until giving it back, so nobody takes
// another's result, and everything written is counted in one place.
class WriteTurn
{
public:
	enum class Writer : uint8_t { Nobody, Battery, StorageMode, ExportLimit, Schedule, Setting, Saver };

	explicit WriteTurn(Monitor& monitor) : monitor(monitor) {}

	void tick(Millis now)
	{
		all.tick(now);
		own.tick(now);
	}

	// False while somebody else has it
	bool take(Writer who);
	bool isOf(Writer who) const { return owner == who; }
	void giveBack(Writer who);

	// What the logger writes by itself has a limit. What the owner asks for has none: how much wear it is worth is theirs to decide.
	// The same order again counts as the logger's: an automation may repeat it without end.
	// Ending a top-up counts, but must not wait: until then the battery is charged from the grid.
	enum class Cause : uint8_t { Owner, Logger, Ending };

	// Where the orders come from that are given next. Only for the record
	void setOrigin(Origin by) { ordering = by; }
	Origin origin() const { return ordering; }

	// Takes the turn too. False when the write cannot be handed over now.
	bool submit(Writer who, const ControlWrite& order, Cause cause, Origin by, Millis now);
	// True once, when the write of `who` has ended
	bool finished(Writer who, WriteState& result);
	// Takes back a write that was not sent yet, and gives back the turn
	bool withdraw(Writer who);

	const WriteBudget& writes() const { return all; }
	const WriteBudget& budget() const { return own; }

private:
	Monitor& monitor;
	WriteBudget all;	// only counted
	WriteBudget own;	// what the logger wrote by itself
	Writer owner = Writer::Nobody;
	Origin ordering = Origin::Logger;
	bool waiting = false;	// the monitor has the owner's write
};

}
