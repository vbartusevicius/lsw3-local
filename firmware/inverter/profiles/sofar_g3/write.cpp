#include "write.h"

#include "profile.h"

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

bool SofarG3Write::passiveWindow(int32_t lowest, int32_t highest, ControlWrite& write)
{
	if(!isWithin(lowest, -MostWatts, MostWatts) || !isWithin(highest, -MostWatts, MostWatts) || lowest > highest)
		return false;
	SofarG3Write made(PassiveWindowRegister, 6);
	made.put32(0, 0);
	made.put32(2, lowest);
	made.put32(4, highest);
	write = made;
	return true;
}

bool SofarG3Write::storageMode(StorageMode mode, ControlWrite& write)
{
	switch(mode)
	{
		case StorageMode::SelfUse:
		case StorageMode::TimeOfUse:
		case StorageMode::Timing:
		case StorageMode::Passive:
		case StorageMode::PeakShaving:
		case StorageMode::ExportFirst:
			SofarG3Write made(StorageModeRegister, 1);
			made.put(0, static_cast<uint16_t>(mode));
			write = made;
			return true;
	}
	return false;
}

bool SofarG3Write::passiveTimeout(uint16_t seconds, TimeoutAction action, ControlWrite& write)
{
	if((seconds && !isWithin(seconds, ShortestTimeout, LongestTimeout)) || static_cast<uint8_t>(action) > 1)
		return false;
	SofarG3Write made(PassiveTimeoutRegister, 2);
	made.put(0, seconds);
	made.put(1, static_cast<uint16_t>(action));
	write = made;
	return true;
}

bool SofarG3Write::exportLimit(bool enabled, int32_t watts, ControlWrite& write)
{
	if(!isWithin(watts, 0, MostWatts) || watts % ExportLimitStep)
		return false;
	SofarG3Write made(ExportLimitRegister, 2);
	made.put(0, enabled);
	made.put(1, static_cast<uint16_t>(watts / ExportLimitStep));
	write = made;
	return true;
}

bool SofarG3Write::peakShaving(const PeakShaving& limits, ControlWrite& write)
{
	if(!limits.isValid())
		return false;
	SofarG3Write made(PeakShavingRegister, 4);
	made.put32(0, limits.buy);
	made.put32(2, limits.sell);
	write = made;
	return true;
}

bool SofarG3Write::timingRule(const TimingRule& rule, ControlWrite& write)
{
	if(!rule.isValid())
		return false;
	SofarG3Write made(TimingRegister, 15, About::Rules);	// 10 to 13 are reserved, and 0
	made.put(0, rule.slot);
	made.put(1, static_cast<uint16_t>(rule.charge.on | rule.discharge.on << 1));
	made.put(2, pack(rule.charge.from));
	made.put(3, pack(rule.charge.to));
	made.put(4, pack(rule.discharge.from));
	made.put(5, pack(rule.discharge.to));
	made.put32(6, rule.charge.watts);
	made.put32(8, rule.discharge.watts);
	made.save();
	write = made;
	return true;
}

bool SofarG3Write::timeOfUseRule(const TimeOfUseRule& rule, ControlWrite& write)
{
	if(!rule.isValid())
		return false;
	SofarG3Write made(TimeOfUseRegister, 16, About::Rules);	// 10 to 14 are reserved, and 0
	made.put(0, rule.slot);
	made.put(1, rule.on);
	made.put(2, pack(rule.from));
	made.put(3, pack(rule.to));
	made.put(4, rule.target);
	made.put32(5, rule.watts);
	made.put(7, pack(rule.first));
	made.put(8, pack(rule.last));
	made.put(9, rule.weekdays);
	made.save();
	write = made;
	return true;
}

bool SofarG3Write::timingSlot(uint8_t slot, ControlWrite& write)
{
	if(slot >= TimingRule::Slots)
		return false;
	SofarG3Write made(TimingRegister, 1, About::Rules);
	made.put(0, slot);
	write = made;
	return true;
}

bool SofarG3Write::timeOfUseSlot(uint8_t slot, ControlWrite& write)
{
	if(slot >= TimeOfUseRule::Slots)
		return false;
	SofarG3Write made(TimeOfUseRegister, 1, About::Rules);
	made.put(0, slot);
	write = made;
	return true;
}

bool SofarG3Write::isOneOf(const ControlWrite& write)
{
	static const struct { uint16_t start; uint8_t size; } Kinds[] = {
		{ PassiveWindowRegister, 6 }, { StorageModeRegister, 1 }, { PassiveTimeoutRegister, 2 }, { ExportLimitRegister, 2 }, { PeakShavingRegister, 4 },
		{ TimingRegister, 15 }, { TimingRegister, 1 }, { TimeOfUseRegister, 16 }, { TimeOfUseRegister, 1 },
	};
	for(const auto& kind : Kinds)
		if(write.start() == kind.start && write.size() == kind.size)
			return true;
	return false;
}

bool SofarG3::takes(const ControlWrite& write) const { return SofarG3Write::isOneOf(write); }

}
