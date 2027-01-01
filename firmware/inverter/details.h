#pragma once

#include "field_value.h"
#include "profile.h"

namespace inverter {

// The generated values of the current inverter. Decides which of them are worth showing.
class Details
{
public:
	void begin(const Profile* profile);
	// Call after new registers arrived
	void observe(const RegisterStore& registers);

	size_t count() const { return definition ? definition->fields.size() : 0; }
	const Field& field(size_t index) const { return definition->fields[index]; }
	bool writeValue(size_t index, const RegisterStore& registers, Text& out) const;

private:
	bool isShown(size_t index, uint8_t solarInputs) const;

	const Profile* profile = nullptr;
	const Definition* definition = nullptr;
	// Solar inputs and battery packs that have shown something other than zero. A bit stays set, so panels do not vanish
	// at night.
	uint64_t present = 0;
};

}
