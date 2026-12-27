#include "stored_line.h"

#include <string.h>

#include "modbus_client.h"

namespace inverter {

void endLine(Text& out, const char* start)
{
	const uint16_t check = modbusCrc(reinterpret_cast<const uint8_t*>(start), strlen(start));
	out.addFormat(" %04x\n", static_cast<unsigned>(check));
}

}
