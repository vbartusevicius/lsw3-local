#pragma once

#include "register_store.h"

namespace inverter {

// Turns registers into a number. False means unknown. Profiles can add their own.
using Decoder = bool (*)(const RegisterStore& registers, Register source, int32_t& value);

bool unsigned16(const RegisterStore& registers, Register source, int32_t& value);
bool signed16(const RegisterStore& registers, Register source, int32_t& value);
bool unsigned32HighFirst(const RegisterStore& registers, Register source, int32_t& value);
bool unsigned32LowFirst(const RegisterStore& registers, Register source, int32_t& value);

// Copies a serial number. False unless every character is a letter or digit.
bool readSerial(const RegisterStore& registers, Register source, size_t length, char* out, size_t capacity);

}
