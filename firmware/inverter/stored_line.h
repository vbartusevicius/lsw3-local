#pragma once

#include "text.h"

namespace inverter {

// What is kept over a restart is one line of text for each file. Whoever reads one builds the line again from what it
// understood and compares: anything that is not exactly the same counts as damaged.
constexpr size_t LongestLine = 128;	// with the end of the text

// Adds a checksum of everything since `start`, and the end of the line
void endLine(Text& out, const char* start);

}
