#include "control_write.h"

namespace inverter {

namespace {

constexpr uint16_t PassiveWindowRegister = 0x1187;	// wanted grid power, lowest and highest battery power, 32 bits each
constexpr uint16_t StorageModeRegister = 0x1110;
constexpr uint16_t PassiveTimeoutRegister = 0x1184;
constexpr uint16_t ExportLimitRegister = 0x1023;
constexpr uint16_t PeakShavingRegister = 0x1130;	// most bought, most sold, 32 bits each
constexpr uint16_t TimingRegister = 0x1111;			// up to 0x111F
constexpr uint16_t TimeOfUseRegister = 0x1120;		// up to 0x112F

bool isWithin(int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; }
uint16_t pack(uint8_t high, uint8_t low) { return static_cast<uint16_t>(high << 8 | low); }
uint16_t pack(const ClockTime& time) { return pack(time.hour, time.minute); }
uint16_t pack(const DayOfYear& day) { return pack(day.month, day.day); }

}

void ControlWrite::put32(size_t index, int32_t value)
{
	const uint32_t bits = static_cast<uint32_t>(value);
	values[index] = static_cast<uint16_t>(bits >> 16);
	values[index + 1] = static_cast<uint16_t>(bits & 0xFFFF);
}

void ControlWrite::save()
{
	values[count - 1] = 1;
	saves = true;
}

bool ControlWrite::isAboutRules() const { return !source && (first == TimingRegister || first == TimeOfUseRegister); }

bool ControlWrite::operator==(const ControlWrite& other) const
{
	bool same = first == other.first && count == other.count;
	for(size_t i = 0; i < MaxRegisters; i++)
		same = same && values[i] == other.values[i];
	return same;
}

bool ControlWrite::passiveWindow(int32_t lowest, int32_t highest, ControlWrite& write)
{
	if(!isWithin(lowest, -MostWatts, MostWatts) || !isWithin(highest, -MostWatts, MostWatts) || lowest > highest)
		return false;
	write = ControlWrite(PassiveWindowRegister, 6);
	write.put32(0, 0);
	write.put32(2, lowest);
	write.put32(4, highest);
	return true;
}

bool ControlWrite::storageMode(StorageMode mode, ControlWrite& write)
{
	switch(mode)
	{
		case StorageMode::SelfUse:
		case StorageMode::TimeOfUse:
		case StorageMode::Timing:
		case StorageMode::Passive:
		case StorageMode::PeakShaving:
		case StorageMode::ExportFirst:
			write = ControlWrite(StorageModeRegister, 1);
			write.values[0] = static_cast<uint16_t>(mode);
			return true;
	}
	return false;
}

bool ControlWrite::passiveTimeout(uint16_t seconds, TimeoutAction action, ControlWrite& write)
{
	if((seconds && !isWithin(seconds, ShortestTimeout, LongestTimeout)) || static_cast<uint8_t>(action) > 1)
		return false;
	write = ControlWrite(PassiveTimeoutRegister, 2);
	write.values[0] = seconds;
	write.values[1] = static_cast<uint16_t>(action);
	return true;
}

bool ControlWrite::exportLimit(bool enabled, int32_t watts, ControlWrite& write)
{
	if(!isWithin(watts, 0, MostWatts) || watts % ExportLimitStep)
		return false;
	write = ControlWrite(ExportLimitRegister, 2);
	write.values[0] = enabled;
	write.values[1] = static_cast<uint16_t>(watts / ExportLimitStep);
	return true;
}

bool ControlWrite::peakShaving(const PeakShaving& limits, ControlWrite& write)
{
	if(!limits.isValid())
		return false;
	write = ControlWrite(PeakShavingRegister, 4);
	write.put32(0, limits.buy);
	write.put32(2, limits.sell);
	return true;
}

bool ControlWrite::timingRule(const TimingRule& rule, ControlWrite& write)
{
	if(!rule.isValid())
		return false;
	write = ControlWrite(TimingRegister, 15);	// 10 to 13 are reserved, and 0
	write.values[0] = rule.slot;
	write.values[1] = static_cast<uint16_t>(rule.charge.on | rule.discharge.on << 1);
	write.values[2] = pack(rule.charge.from);
	write.values[3] = pack(rule.charge.to);
	write.values[4] = pack(rule.discharge.from);
	write.values[5] = pack(rule.discharge.to);
	write.put32(6, rule.charge.watts);
	write.put32(8, rule.discharge.watts);
	write.save();
	return true;
}

bool ControlWrite::timeOfUseRule(const TimeOfUseRule& rule, ControlWrite& write)
{
	if(!rule.isValid())
		return false;
	write = ControlWrite(TimeOfUseRegister, 16);	// 10 to 14 are reserved, and 0
	write.values[0] = rule.slot;
	write.values[1] = rule.on;
	write.values[2] = pack(rule.from);
	write.values[3] = pack(rule.to);
	write.values[4] = rule.target;
	write.put32(5, rule.watts);
	write.values[7] = pack(rule.first);
	write.values[8] = pack(rule.last);
	write.values[9] = rule.weekdays;
	write.save();
	return true;
}

bool ControlWrite::setting(const Setting& setting, const char* text, uint32_t before, ControlWrite& write)
{
	static_assert(Setting::MostRegisters <= MaxRegisters, "a setting has to fit into one write");
	uint32_t after;
	if(!setting.change(text, before, after))
		return false;
	write = ControlWrite(setting.address, setting.registers());
	write.source = &setting;
	for(size_t i = 0; i < write.size(); i++)
		write.values[i] = setting.part(after, i);
	return true;
}

bool ControlWrite::timingSlot(uint8_t slot, ControlWrite& write)
{
	if(slot >= TimingRule::Slots)
		return false;
	write = ControlWrite(TimingRegister, 1);
	write.values[0] = slot;
	return true;
}

bool ControlWrite::timeOfUseSlot(uint8_t slot, ControlWrite& write)
{
	if(slot >= TimeOfUseRule::Slots)
		return false;
	write = ControlWrite(TimeOfUseRegister, 1);
	write.values[0] = slot;
	return true;
}

}
