#pragma once

#include "register_store.h"
#include "setting.h"
#include "text.h"
#include "types.h"

#include <initializer_list>

namespace inverter {

// How an inverter is set, to look at. Each profile lists the sections it has, and the web page draws whatever it gets. So a new
// one is a function and a line in the profile's table: no other profile and nothing on the page has to change.

struct Cell
{
	char text[36];
	const char* key = nullptr;	// of the setting that changes it, when there is one

	Cell(const char* words);
	Cell with(const char* settingKey) const;
	static Cell format(const char* format, ...) __attribute__((format(printf, 1, 2)));
};

Cell onOrOff(bool on);
// Monday is the lowest bit
Cell weekdays(uint8_t bits);

// A part of the day, for the page to draw the day as a bar
struct DaySlot
{
	static constexpr uint8_t UnknownLevel = 255;

	uint16_t from, to;	// minutes since midnight. May go past it
	uint8_t level;		// of the battery, percent
	bool charges;		// up to this level, from the grid or a generator. Otherwise the battery is used down to it
};

struct Section;

// Call open() first, then perhaps head(), then row() for each line. A section that was not opened is left out.
class SectionWriter
{
public:
	SectionWriter(const Section& section, const char* separator, bool namesSettings, Text& out)
		: section(section), separator(separator), namesSettings(namesSettings), out(out) {}

	// The state is what the closed drawer shows, when this is its first section
	void open(const Cell& state);
	void head(std::initializer_list<Cell> cells);
	void row(std::initializer_list<Cell> cells);
	void row(const DaySlot& slot, std::initializer_list<Cell> cells);
	// Returns whether there is a section
	bool close();

private:
	void writeCells(std::initializer_list<Cell> cells, const DaySlot* slot = nullptr);
	void writeRow(std::initializer_list<Cell> cells, const DaySlot* slot);

	const Section& section;
	const char* separator;
	const bool namesSettings;
	Text& out;
	bool isOpen = false;
	size_t rows = 0;
};

struct Section
{
	const char* drawer;		// sections of the same drawer are shown together
	const char* title;
	void (*write)(const RegisterStore& registers, SectionWriter& section);	// opens nothing while the setting is unknown
};

// The page has its own controls in these, for inverters that the logger may change
constexpr const char* ModeDrawer = "Inverter mode";
constexpr const char* ExportDrawer = "Export limit";

// A list. A cell is its text, or its text and the key of its setting when the inverter takes that. The row
// of a part of the day has that at its end.
void writeSections(const Monitor& monitor, Text& out);

}
