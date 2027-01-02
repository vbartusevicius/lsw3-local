#include "profile.h"
#include "write.h"

#include "../../control/battery_port.h"

namespace inverter {

namespace {

constexpr uint16_t StorageModeRegister = 0x1110, PassiveTimeoutRegister = 0x1184;

static_assert(ControlSettings::MostWatts <= SofarG3Write::MostWatts, "every window of battery control can be ordered");

class SofarG3Battery final : public BatteryPort
{
public:
	constexpr SofarG3Battery() {}

	Readiness readiness(const RegisterStore& registers) const override
	{
		uint16_t mode;
		if(!registers.get(holding(StorageModeRegister), mode))
			return Readiness::Unknown;
		return mode == static_cast<uint16_t>(StorageMode::Passive) ? Readiness::Ready : Readiness::OtherMode;
	}

	// Only good before the first write: afterwards it can show the window before for minutes
	bool find(const RegisterStore& registers, BatteryWindow& window) const override
	{
		ControlWrite layout;
		uint16_t values[ControlWrite::MaxRegisters];
		if(!SofarG3Write::passiveWindow(0, 0, layout))
			return false;
		for(size_t i = 0; i < layout.size(); i++)
			if(!registers.get(holding(static_cast<uint16_t>(layout.start() + i)), values[i]))
				return false;
		const auto signed32 = [&values](size_t i) { return static_cast<int32_t>(static_cast<uint32_t>(values[i]) << 16 | values[i + 1]); };
		window = { signed32(2), signed32(4) };
		return true;
	}

	bool order(const BatteryWindow& window, ControlWrite& write) const override
	{
		return SofarG3Write::passiveWindow(window.lowest, window.highest, write);
	}

	uint16_t keepsFor(const RegisterStore& registers) const override
	{
		uint16_t seconds;
		return registers.get(holding(PassiveTimeoutRegister), seconds) ? seconds : 0;
	}
};

constexpr SofarG3Battery Battery;

}

const BatteryPort* SofarG3::battery() const { return &Battery; }

}
