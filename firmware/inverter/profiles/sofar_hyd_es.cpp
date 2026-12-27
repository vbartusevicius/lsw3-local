#include "sofar_hyd_es.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint16_t SerialNumber = 0x2002;
constexpr uint8_t SerialRegisters = 6;

constexpr RegisterRange Fingerprint[] = {
	{ FunctionCode::ReadInput, SerialNumber, SerialRegisters },
};

const char* const Prefixes[] = { "SM1E", "ZM1E" };

}

Span<RegisterRange> SofarHydEs::fingerprint() const { return Fingerprint; }

bool SofarHydEs::recognise(const RegisterStore& registers, Identity& identity) const
{
	if(!readSerial(registers, input(SerialNumber), 2 * SerialRegisters, identity.serial, sizeof(identity.serial)))
		return false;
	for(const char* prefix : Prefixes)
		if(!strncmp(identity.serial, prefix, strlen(prefix)))
			return true;
	return false;
}

}
