#pragma once

#include "register_store.h"

namespace inverter {

// Turns registers into a number. False means unknown. Profiles can add their own.
using Decoder = bool (*)(const RegisterStore& registers, Register source, int32_t& value);

bool unsigned16(const RegisterStore& registers, Register source, int32_t& value);
bool signed16(const RegisterStore& registers, Register source, int32_t& value);
// A power whose two words are read one after the other. If its sign changed in between, they do not belong together and are
// 65,536 off: then the low word is the whole number.
int32_t joinPower(uint16_t high, uint16_t low);
bool unsigned32HighFirst(const RegisterStore& registers, Register source, int32_t& value);
bool unsigned32LowFirst(const RegisterStore& registers, Register source, int32_t& value);

// Copies a serial number. False unless every character is a letter or digit.
bool readSerial(const RegisterStore& registers, Register source, size_t length, char* out, size_t capacity);

}
