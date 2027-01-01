#pragma once

#include "stored_line.h"

namespace inverter {

// How often the power values are read, which the owner chooses. Everything else keeps its own pace.
struct ReadingPace
{
	uint8_t seconds = 5;

	static constexpr uint8_t Choices[] = { 1, 2, 5, 10 };
	bool isQuick() const { return seconds < 5; }
};

// As in "2". Anything that is not one of the choices gives false.
bool parsePace(const char* text, ReadingPace& pace);

// For storing. Damaged text gives false, and the usual pace.
void writePace(const ReadingPace& pace, Text& out);
bool parseStoredPace(const char* line, ReadingPace& pace);

}
