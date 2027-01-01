#pragma once

#include "definitions/definitions.h"
#include "register_store.h"
#include "text.h"

namespace inverter {

// Writes the value as people read it. False while it is unknown or outside its limits.
bool writeField(const Definition& definition, size_t index, const RegisterStore& registers, Text& out);
// Numbers go into JSON as they are, everything else in quotes
inline bool isNumber(const Field& field) { return kindOf(field).format == Format::Number; }

const char* unitOf(const Field& field);
const char* deviceClassOf(const Field& field);
// "PV1 Power" becomes "pv1_power"
void writeKey(const char* name, Text& out);

// Whether the value starts at this register, whichever way its words are ordered
bool startsAt(const Definition& definition, size_t index, Register source);
bool anyRegisterSet(const Definition& definition, size_t index, const RegisterStore& registers);

}
