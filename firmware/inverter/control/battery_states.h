#pragma once

#include "control_settings.h"
#include "../types.h"

namespace inverter {

// For inverters whose battery cannot be told a window of power: what battery saver sets instead, in settings that the inverter goes by itself.
// Without a state. The third state, Normal, is not here: it is what the owner had before, and StateSaver brings that back.
class BatteryStates
{
public:
	enum class State : uint8_t
	{
		Hold,	// charge from the sun, and do not discharge while the grid is there. In an outage the battery must still supply the home
		TopUp,	// charge from the grid. It must end at the target by itself, because the logger may be gone by then
	};
	static constexpr size_t Most = 12;

	// The settings of the profile that it changes, in the order in which they are written. They are brought back the other way round.
	// Halfway must do no harm: the power may go there.
	virtual Span<const char* const> keys() const = 0;
	// At most 10 of them should differ between the two states, or ending a top-up can wait for the limit on writes.
	// What one of them has to be. Another result in a later release makes the record of an inverter that is set by then unusable. `before` is what the owner had there
	virtual int32_t value(State state, size_t index, int32_t before, const SaverLimits& limits) const = 0;

protected:
	~BatteryStates() = default;
};

}
