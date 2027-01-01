#pragma once

#include "definitions/definitions.h"
#include "register_store.h"
#include "text.h"

namespace inverter {

// Groups of fields up to this one are solar inputs, those above are battery packs
constexpr uint8_t MostSolarInputs = 12;

// Writes the value as people read it. False while it is unknown or outside its limits. Sums leave out solar inputs above `solarInputs`.
bool writeField(const Definition& definition, size_t index, const RegisterStore& registers, Text& out, uint8_t solarInputs = MostSolarInputs);
// Numbers go into JSON as they are, everything else in quotes
inline bool isNumber(const Field& field) { return kindOf(field).format == Format::Number; }

const char* unitOf(const Field& field);
const char* deviceClassOf(const Field& field);
// "PV1 Power" becomes "pv1_power"
void writeKey(const char* name, Text& out);

// Whether the value starts at this register, whichever way its words are ordered
bool startsAt(const Definition& definition, size_t index, Register source);
// Whether it only belongs to something that is switched off, like the points of a grid curve
bool isUnused(const Definition& definition, size_t index, const RegisterStore& registers);
// To something other than 0 and 0xFFFF, which inverters have where there is nothing
bool anyRegisterSet(const Definition& definition, size_t index, const RegisterStore& registers);

}
