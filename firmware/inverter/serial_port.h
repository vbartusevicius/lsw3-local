#pragma once

#include "types.h"

namespace inverter {

// The wire to the inverter: 8 data bits, no parity, 1 stop bit
class SerialPort
{
public:
	virtual void open(BaudRate baud) = 0;
	virtual void discardInput() = 0;
	virtual void transmit(const uint8_t* data, size_t length) = 0;
	// Everything received since discardInput(). Returns the number of bytes.
	virtual size_t received(uint8_t* data, size_t capacity) = 0;

protected:
	~SerialPort() = default;
};

}
