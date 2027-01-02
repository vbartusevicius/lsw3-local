#pragma once

#include "control_settings.h"
#include "../register_store.h"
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
	static constexpr size_t Most = 16;

	// The settings of the profile that it changes, first those that let the battery charge from the grid
	virtual Span<const char* const> keys() const = 0;
	// How many those are. They are turned off before anything else is changed and on after it, because the power may go halfway:
	// a level that is there to hold must never be one to charge to from the grid.
	virtual size_t sources() const = 0;
	// What one of them has to be. Another result in a later release makes the record of an inverter that is set by then unusable. `before` is what the owner had there
	virtual int32_t value(State state, size_t index, int32_t before, const SaverLimits& limits) const = 0;

	// Whether owners have seen it work on a real inverter of this family. Until then it is an experiment, which the owner has to turn on first
	virtual bool isTried() const { return false; }
	// Whether one of them limits the power from the grid. Without it the inverter charges as fast as it likes
	virtual bool limitsPower() const { return true; }
	// What the owner has to set on the inverter first, because no setting here does it. nullptr for nothing
	virtual const char* advice() const { return nullptr; }
	// Whether the inverter goes by them now: it has a battery, and manages it by its charge in %, not by its voltage. False, and `suits` as it was,
	// while that is not known
	virtual bool judge(const RegisterStore& registers, bool& suits) const = 0;

protected:
	~BatteryStates() = default;
};

}
