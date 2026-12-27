#pragma once

#include <stddef.h>
#include <stdint.h>

namespace inverter {

// A flash chip: erasing sets a whole sector to FF, programming only turns ones into zeros. Implemented by the board, and by
// a simulated chip in the tests.
class FlashChip
{
public:
	static constexpr uint32_t SectorSize = 4096;

	// Not while busy
	virtual void read(uint32_t address, void* data, size_t length) = 0;
	// Waits the few milliseconds it takes. False when the chip did not finish.
	virtual bool program(uint32_t address, const void* data, size_t length) = 0;
	// These only start it. A sector takes up to half a second, the whole chip minutes.
	virtual void beginErase(uint32_t address) = 0;
	virtual void beginEraseAll() = 0;
	virtual bool busy() = 0;

protected:
	~FlashChip() = default;
};

}
