#include "profile.h"

// The settings of the three-phase hybrid with a 48 V battery, as in Deye's "MODBUS RTU three-phase energy storage" V105.4

namespace inverter {

namespace {

constexpr uint16_t BatteryManagedBy = 111, ByCharge = 1;
constexpr uint16_t WorkMode = 142, ExportFirst = 0;
constexpr uint16_t MostSold = 143, SellsSolar = 145;
constexpr uint16_t TimeOfUse = 146;		// bit 0: on, then the days from Monday
constexpr uint16_t SlotTime = 148, SlotPower = 154, SlotVolts = 160, SlotCharge = 166, SlotSource = 172;
constexpr uint16_t Slots = 6;
constexpr uint16_t Functions = 178;		// two bits each: 2 is off, 3 is on
constexpr uint16_t GeneratorShavingBits = 2, GridShavingBits = 4;
constexpr uint16_t GeneratorShavingPower = 190, GridShavingPower = 191;

constexpr const char* OffOn[] = { "Off", "On" };
constexpr const char* NoYes[] = { "No", "Yes" };
constexpr const char* WorkModes[] = { "Export first", "Zero export to load", "Zero export to CT" };
// As in Deye's manuals
constexpr const char* AboutWorkModes[] = {
	"Sells what the house does not need. With time of use, it can sell from the battery, too.",
	"Supplies only what is wired to the backup output. The rest of the house buys from the grid.",
	"Supplies the whole house. Needs the current sensor (CT) at the grid connection.",
};
constexpr const char* Sources[] = { "Solar", "Grid", "Generator", "Grid, generator" };
constexpr const char* AboutSources[] = { "Use the battery", "Charge from the grid", "Charge from the generator", "Charge from both" };

// The ranges are those of the biggest models; a smaller inverter keeps to its own. Deye's document ends peak shaving from the grid at 16000 W,
// but a 20 kW inverter was seen with 40000 W. None was written on a real inverter yet.
#define SLOT(number) \
	{ "slot" #number "_time", "Start of slot " #number, Setting::Kind::Time, SlotTime + number - 1, 0, 16, 0, 2355, "", nullptr, nullptr, true }, \
	{ "slot" #number "_charge", "Battery in slot " #number, Setting::Kind::Number, SlotCharge + number - 1, 0, 16, 0, 100, "%", nullptr, nullptr, true }, \
	{ "slot" #number "_power", "Power in slot " #number, Setting::Kind::Number, SlotPower + number - 1, 0, 16, 0, 32000, "W", nullptr, nullptr, true }, \
	{ "slot" #number "_source", "Slot " #number " charges from", Setting::Kind::Choice, SlotSource + number - 1, 0, 2, 0, 3, "", Sources, AboutSources, true }

constexpr Setting Settings[] = {
	{ ModeSetting, "Work mode", Setting::Kind::Choice, WorkMode, 0, 16, 0, 2, "", WorkModes, AboutWorkModes },
	{ "sell_solar", "Sells spare solar power", Setting::Kind::Choice, SellsSolar, 0, 16, 0, 1, "", NoYes },
	{ "sell_power", "Most power sold", Setting::Kind::Number, MostSold, 0, 16, 0, 24000, "W", nullptr },
	{ "slots", "Time of use", Setting::Kind::Choice, TimeOfUse, 0, 1, 0, 1, "", OffOn },
	{ "slots_days", "Days of time of use", Setting::Kind::Days, TimeOfUse, 1, 7, 1, 0x7F, "", nullptr },
	SLOT(1), SLOT(2), SLOT(3), SLOT(4), SLOT(5), SLOT(6),
	{ "grid_shaving", "Peak shaving from the grid", Setting::Kind::Choice, Functions, GridShavingBits, 2, 2, 3, "", OffOn },
	{ "grid_shaving_power", "Grid limit (peak shaving)", Setting::Kind::Number, GridShavingPower, 0, 16, 0, 40000, "W", nullptr },
	{ "gen_shaving", "Peak shaving from the generator", Setting::Kind::Choice, Functions, GeneratorShavingBits, 2, 2, 3, "", OffOn },
	{ "gen_shaving_power", "Generator limit (peak shaving)", Setting::Kind::Number, GeneratorShavingPower, 0, 16, 0, 16000, "W", nullptr },
};

#undef SLOT

// What belongs to a slot, by its number from 0
constexpr const char* SlotKeys[Slots][4] = {
	{ "slot1_time", "slot1_charge", "slot1_power", "slot1_source" }, { "slot2_time", "slot2_charge", "slot2_power", "slot2_source" },
	{ "slot3_time", "slot3_charge", "slot3_power", "slot3_source" }, { "slot4_time", "slot4_charge", "slot4_power", "slot4_source" },
	{ "slot5_time", "slot5_charge", "slot5_power", "slot5_source" }, { "slot6_time", "slot6_charge", "slot6_power", "slot6_source" },
};

bool read(const RegisterStore& registers, uint16_t address, uint16_t& value) { return registers.get(holding(address), value); }
bool isTime(uint16_t value) { return value / 100 < 24 && value % 100 < 60; }
uint16_t minutes(uint16_t time) { return static_cast<uint16_t>(time / 100 * 60 + time % 100); }

// The chosen level of the battery in a slot, which the inverter keeps as charge or as voltage
Cell batteryLevel(uint16_t managedBy, uint16_t charge, uint16_t volts, const char* key)
{
	return managedBy == ByCharge ? Cell::format("%u %%", charge).with(key) : Cell::format("%u.%02u V", volts / 100, volts % 100);
}

void timeOfUse(const RegisterStore& registers, SectionWriter& section)
{
	struct Slot { uint16_t time, power, volts, charge, source; } slots[Slots];
	uint16_t enabled, managedBy;
	if(!read(registers, TimeOfUse, enabled) || !read(registers, BatteryManagedBy, managedBy))
		return;
	for(uint16_t i = 0; i < Slots; i++)
	{
		Slot& slot = slots[i];
		const auto get = [&](uint16_t first, uint16_t& value) { return read(registers, static_cast<uint16_t>(first + i), value); };
		if(!get(SlotTime, slot.time) || !get(SlotPower, slot.power) || !get(SlotVolts, slot.volts) || !get(SlotCharge, slot.charge)
			|| !get(SlotSource, slot.source) || !isTime(slot.time))
			return;
	}
	const Cell on = onOrOff(enabled & 1).with("slots");
	section.open(on);
	section.head({ weekdays(static_cast<uint8_t>(enabled >> 1)).with("slots_days"), "Battery", "Power", "Charges from" });
	section.row({ "Time of use", on, "", "" });
	for(uint16_t i = 0; i < Slots; i++)
	{
		const char* const* keys = SlotKeys[i];
		const Slot& slot = slots[i];
		const uint16_t end = slots[(i + 1) % Slots].time;
		const uint8_t level = managedBy == ByCharge && slot.charge <= 100 ? static_cast<uint8_t>(slot.charge) : DaySlot::UnknownLevel;
		section.row({ minutes(slot.time), minutes(end), level, (slot.source & 3) != 0 }, { Cell::format("%02u:%02u to %02u:%02u", slot.time / 100, slot.time % 100, end / 100, end % 100).with(keys[0]),
			batteryLevel(managedBy, slot.charge, slot.volts, keys[1]), Cell::format("%u W", slot.power).with(keys[2]),
			Cell(Sources[slot.source & 3]).with(keys[3]) });
	}
}

// Returns whether that is known
bool shaving(const RegisterStore& registers, uint16_t shift, uint16_t power, bool& on, uint16_t& watts)
{
	uint16_t functions;
	if(!read(registers, Functions, functions) || !read(registers, power, watts))
		return false;
	on = (functions >> shift & 3) == 3;
	return (functions >> shift & 2) != 0;
}

void peakShaving(const RegisterStore& registers, SectionWriter& section)
{
	bool gridOn = false, generatorOn = false;
	uint16_t gridWatts, generatorWatts;
	const bool grid = shaving(registers, GridShavingBits, GridShavingPower, gridOn, gridWatts);
	const bool generator = shaving(registers, GeneratorShavingBits, GeneratorShavingPower, generatorOn, generatorWatts);
	if(!grid && !generator)
		return;
	section.open(onOrOff(gridOn || generatorOn));
	if(grid)
		section.row({ "From the grid", onOrOff(gridOn).with("grid_shaving"), Cell::format("Up to %u W", gridWatts).with("grid_shaving_power") });
	if(generator)
		section.row({ "From the generator", onOrOff(generatorOn).with("gen_shaving"), Cell::format("Up to %u W", generatorWatts).with("gen_shaving_power") });
}

void exportLimit(const RegisterStore& registers, SectionWriter& section)
{
	uint16_t mode, watts, sellsSolar;
	if(!read(registers, WorkMode, mode) || !read(registers, MostSold, watts) || !read(registers, SellsSolar, sellsSolar))
		return;
	const Cell most = Cell::format("Up to %u W", watts);
	section.open(mode == ExportFirst || sellsSolar ? most : Cell("Nothing is sold"));
	section.row({ "Sells spare solar power", Cell(NoYes[sellsSolar != 0]).with("sell_solar") });
	section.row({ "Most power sold", Cell::format("%u W", watts).with("sell_power") });
}

constexpr Section Sections[] = {
	{ ModeDrawer, "Time of use", timeOfUse },
	{ ModeDrawer, "Peak shaving", peakShaving },
	{ ExportDrawer, "Selling", exportLimit },
};

}

Span<Setting> Deye::settings() const { return ownSensors.size() ? Span<Setting>(Settings) : Span<Setting>(); }
Span<Section> Deye::sections() const { return ownSensors.size() ? Span<Section>(Sections) : Span<Section>(); }

}
