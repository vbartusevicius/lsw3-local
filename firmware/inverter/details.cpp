#include "details.h"

namespace inverter {

void Details::begin(const Profile* newProfile)
{
	profile = newProfile;
	definition = profile ? profile->definition() : nullptr;
	present = 0;
}

void Details::observe(const RegisterStore& registers)
{
	for(size_t i = 0; i < count(); i++)
	{
		const uint64_t bit = 1ull << field(i).group;
		if(field(i).group && !(present & bit) && anyRegisterSet(*definition, i, registers))
			present |= bit;
	}
}

bool Details::isShown(size_t index) const
{
	if(definition->terms[index] == Definition::Missing)
		return false;
	if(field(index).group && !(present >> field(index).group & 1))
		return false;
	// Already published under its common name
	const Register source = firstRegister(*definition, index);
	if(field(index).termCount == 1 && isNumber(field(index)))
		for(const Sensor& sensor : profile->sensors())
			if(sensor.source.function == source.function && sensor.source.address == source.address)
				return false;
	return true;
}

bool Details::writeValue(size_t index, const RegisterStore& registers, Text& out) const
{
	return isShown(index) && writeField(*definition, index, registers, out);
}

}
