#include "control_write.h"

namespace inverter {

namespace {

constexpr uint16_t PassiveWindowRegister = 0x1187;	// wanted grid power, lowest and highest battery power, 32 bits each
constexpr uint16_t StorageModeRegister = 0x1110;
constexpr uint16_t PassiveTimeoutRegister = 0x1184;
constexpr uint16_t ExportLimitRegister = 0x1023;
constexpr int32_t ExportLimitStep = 100;

bool isWithin(int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; }

}

void ControlWrite::put32(size_t index, int32_t value)
{
	const uint32_t bits = static_cast<uint32_t>(value);
	values[index] = static_cast<uint16_t>(bits >> 16);
	values[index + 1] = static_cast<uint16_t>(bits & 0xFFFF);
}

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

}
