#include "reading_pace.h"

#include <string.h>

namespace inverter {

constexpr uint8_t ReadingPace::Choices[];

namespace {

constexpr int PaceVersion = 1;

}

bool parsePace(const char* text, ReadingPace& pace)
{
	for(const uint8_t seconds : ReadingPace::Choices)
	{
		char buffer[8];
		Text choice(buffer, sizeof(buffer));
		choice.addFormat("%u", static_cast<unsigned>(seconds));
		if(strcmp(buffer, text))
			continue;
		pace.seconds = seconds;
		return true;
	}
	return false;
}

void writePace(const ReadingPace& pace, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %u", PaceVersion, static_cast<unsigned>(pace.seconds));
	endLine(out, start);
}

bool parseStoredPace(const char* line, ReadingPace& pace)
{
	pace = ReadingPace();
	for(const uint8_t seconds : ReadingPace::Choices)
	{
		char buffer[LongestLine];
		Text stored(buffer, sizeof(buffer));
		ReadingPace choice;
		choice.seconds = seconds;
		writePace(choice, stored);
		if(strcmp(buffer, line))
			continue;
		pace = choice;
		return true;
	}
	return false;
}

}
