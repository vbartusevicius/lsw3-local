#include "control_write.h"

namespace inverter {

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

bool ControlWrite::operator==(const ControlWrite& other) const
{
	bool same = first == other.first && count == other.count;
	for(size_t i = 0; i < MaxRegisters; i++)
		same = same && values[i] == other.values[i];
	return same;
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

}
