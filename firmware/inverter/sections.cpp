#include "sections.h"

#include "monitor.h"

#include <stdarg.h>
#include <stdio.h>

namespace inverter {

Cell::Cell(const char* words)
{
	snprintf(text, sizeof(text), "%s", words);
}

Cell Cell::format(const char* format, ...)
{
	Cell cell("");
	va_list args;
	va_start(args, format);
	vsnprintf(cell.text, sizeof(cell.text), format, args);
	va_end(args);
	return cell;
}

Cell Cell::with(const char* settingKey) const
{
	Cell cell = *this;
	cell.key = settingKey;
	return cell;
}

Cell onOrOff(bool on) { return on ? "On" : "Off"; }

Cell weekdays(uint8_t bits)
{
	constexpr uint8_t EveryDay = 0x7F;
	static const char* const Names[] = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };
	if((bits & EveryDay) == EveryDay)
		return "Every day";
	Cell days("");
	Text list(days.text, sizeof(days.text));
	for(unsigned day = 0; day < 7; day++)
		if(bits >> day & 1)
			list.add(list.length() ? " " : "").add(Names[day]);
	return list.length() ? days : Cell("No day");
}

void SectionWriter::open(const Cell& state)
{
	isOpen = true;
	out.addFormat("%s{\"drawer\":\"%s\",\"title\":\"%s\",\"state\":\"", separator, section.drawer, section.title);
	out.addSafe(state.text).add("\"");
}

void SectionWriter::writeCells(std::initializer_list<Cell> cells, const DaySlot* slot)
{
	const char* between = "[";
	for(const Cell& cell : cells)
	{
		const bool hasSetting = cell.key && namesSettings;
		out.add(between).add(hasSetting ? "[\"" : "\"").addSafe(cell.text).add("\"");
		if(hasSetting)
			out.addFormat(",\"%s\"]", cell.key);
		between = ",";
	}
	if(slot)
	{
		out.addFormat(",{\"from\":%u,\"to\":%u,\"charges\":%s", slot->from, slot->to, slot->charges ? "true" : "false");
		if(slot->level != DaySlot::UnknownLevel)
			out.addFormat(",\"level\":%u", slot->level);
		out.add("}");
	}
	out.add("]");
}

void SectionWriter::head(std::initializer_list<Cell> cells)
{
	out.add(",\"head\":");
	writeCells(cells);
}

void SectionWriter::row(std::initializer_list<Cell> cells) { writeRow(cells, nullptr); }
void SectionWriter::row(const DaySlot& slot, std::initializer_list<Cell> cells) { writeRow(cells, &slot); }

void SectionWriter::writeRow(std::initializer_list<Cell> cells, const DaySlot* slot)
{
	out.add(rows++ ? "," : ",\"rows\":[");
	writeCells(cells, slot);
}

bool SectionWriter::close()
{
	if(isOpen)
		out.add(rows ? "]}" : ",\"rows\":[]}");
	return isOpen;
}

void writeSections(const Monitor& monitor, Text& out)
{
	static constexpr Section Mode = { ModeDrawer, "Mode", nullptr };
	const char* separator = "";
	const Profile* profile = monitor.profile();
	const bool takesSettings = monitor.isRecognised();	// as the monitor demands for a write
	out.add("[");
	const Status status = monitor.status();
	if(status.mode)
	{
		SectionWriter mode(Mode, separator, takesSettings, out);
		mode.open(status.mode);
		mode.row({ "Mode", Cell(status.mode).with(profile && findSetting(profile->settings(), ModeSetting) ? ModeSetting : nullptr) });
		mode.close();
		separator = ",";
	}
	if(profile)
		for(const Section& section : profile->sections())
		{
			SectionWriter writer(section, separator, takesSettings, out);
			section.write(monitor.registers(), writer);
			if(writer.close())
				separator = ",";
		}
	out.add("]");
}

}
