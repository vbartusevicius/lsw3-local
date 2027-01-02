#pragma once

#include "control_settings.h"
#include "../register_store.h"

namespace inverter {

class ControlWrite;

// How one family is told to keep its battery power within a window. Without a state: what the inverter holds is in its registers.
class BatteryPort
{
public:
	enum class Readiness : uint8_t { Unknown, OtherMode, Ready };

	// Whether the inverter goes by the window now
	virtual Readiness readiness(const RegisterStore& registers) const = 0;
	// The window it holds. False while unknown
	virtual bool find(const RegisterStore& registers, BatteryWindow& window) const = 0;
	// False when it cannot be told that
	virtual bool order(const BatteryWindow& window, ControlWrite& write) const = 0;
	// For how long it keeps a window that is not repeated, in seconds. 0: for good, or unknown
	virtual uint16_t keepsFor(const RegisterStore& registers) const = 0;

protected:
	~BatteryPort() = default;
};

}
