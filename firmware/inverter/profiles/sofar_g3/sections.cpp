#include "profile.h"

#include "../../control/schedule.h"

namespace inverter {

namespace {

constexpr uint16_t ExportLimit = 0x1023, ExportLimitStep = 100;
constexpr uint16_t Timing = 0x1111, TimeOfUse = 0x1120, Shaving = 0x1130;

// False while unknown, and for a rule that nobody filled in
template <typename Rule>
bool read(const RegisterStore& registers, uint16_t first, Rule& rule)
{
	uint16_t values[Rule::Registers];
	for(uint16_t i = 0; i < Rule::Registers; i++)
		if(!registers.get(holding(static_cast<uint16_t>(first + i)), values[i]))
			return false;
	return decodeRule(values, rule) && rule.isValid();
}

Cell span(const ClockTime& from, const ClockTime& to) { return Cell::format("%02u:%02u to %02u:%02u", from.hour, from.minute, to.hour, to.minute); }
Cell watts(int32_t value) { return Cell::format("%ld W", static_cast<long>(value)); }

void timeOfUse(const RegisterStore& registers, SectionWriter& section)
{
	TimeOfUseRule rule;
	if(!read(registers, TimeOfUse, rule))
		return;
	section.open(onOrOff(rule.on));
	section.row({ "Rule shown", Cell::format("%u of %u, %s", rule.slot + 1u, static_cast<unsigned>(TimeOfUseRule::Slots), rule.on ? "on" : "off") });
	section.row({ "Time", span(rule.from, rule.to) });
	section.row({ "Charges up to", Cell::format("%u %%", rule.target) });
	section.row({ "Power", watts(rule.watts) });
	section.row({ "Days", weekdays(rule.weekdays) });
	section.row({ "Dates (month-day)", Cell::format("%02u-%02u to %02u-%02u", rule.first.month, rule.first.day, rule.last.month, rule.last.day) });
}

void timing(const RegisterStore& registers, SectionWriter& section)
{
	TimingRule rule;
	if(!read(registers, Timing, rule))
		return;
	section.open(onOrOff(rule.charge.on || rule.discharge.on));
	section.head({ Cell::format("Rule %u of %u", rule.slot + 1u, static_cast<unsigned>(TimingRule::Slots)), "Time", "Power" });
	const auto part = [&](const char* name, const TimingRule::Part& part)
	{
		if(part.on)
			section.row({ name, span(part.from, part.to), watts(part.watts) });
		else
			section.row({ name, "Off", "" });
	};
	part("Charge", rule.charge);
	part("Discharge", rule.discharge);
}

void peakShaving(const RegisterStore& registers, SectionWriter& section)
{
	PeakShaving limits;
	if(!read(registers, Shaving, limits))
		return;
	section.open("Set");
	section.row({ "Most from the grid", watts(limits.buy) });
	section.row({ "Most to the grid", watts(limits.sell) });
}

void exportLimit(const RegisterStore& registers, SectionWriter& section)
{
	uint16_t on, steps;
	if(!registers.get(holding(ExportLimit), on) || !registers.get(holding(ExportLimit + 1), steps) || on > 1)
		return;
	const Cell limit = on ? watts(static_cast<int32_t>(steps) * ExportLimitStep) : Cell("No limit");
	section.open(limit);
	section.row({ "Most power sold", limit });
}

constexpr Section Sections[] = {
	{ ModeDrawer, "Time of use", timeOfUse },
	{ ModeDrawer, "Timing", timing },
	{ ModeDrawer, "Peak shaving", peakShaving },
	{ ExportDrawer, "Selling", exportLimit },
};

}

Span<Section> SofarG3::sections() const { return Sections; }

}
