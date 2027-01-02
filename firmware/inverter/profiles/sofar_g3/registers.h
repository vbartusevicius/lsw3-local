#pragma once

#include <stdint.h>

namespace inverter {

// Registers of a Sofar G3 that more than one file here reads or writes
constexpr uint16_t ExportLimitRegister = 0x1023;	// on or off, then the limit in 100 W
constexpr uint16_t StorageModeRegister = 0x1110;
constexpr uint16_t TimingRegister = 0x1111;			// up to 0x111F
constexpr uint16_t TimeOfUseRegister = 0x1120;		// up to 0x112F
constexpr uint16_t PeakShavingRegister = 0x1130;	// most bought, most sold, 32 bits each
constexpr uint16_t PassiveTimeoutRegister = 0x1184;	// and the action after it
constexpr uint16_t TimeoutActionRegister = 0x1185;
constexpr uint16_t PassiveWindowRegister = 0x1187;	// wanted grid power, lowest and highest battery power, 32 bits each
constexpr uint16_t PassiveWindowRegisters = 6;

}
