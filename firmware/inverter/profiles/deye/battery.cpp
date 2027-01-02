#include "profile.h"

// Battery saver with time of use: on at all times, the battery charge that a slot keeps, and whether the grid charges up to it. From Deye's
// "MODBUS RTU three-phase energy storage" V105.4 and its manuals. Nobody has tried it on a real inverter.

namespace inverter {

namespace {

constexpr int32_t FromGrid = 1, FromGenerator = 2;	// bits of a slot's source
constexpr int32_t Full = 100, On = 1, EveryDay = 0x7F;

class DeyeStates final : public BatteryStates
{
public:
	constexpr DeyeStates() {}

	Span<const char* const> keys() const override { return Keys; }
	size_t sources() const override { return Slots; }

	int32_t value(State state, size_t index, int32_t before, const SaverLimits& limits) const override
	{
		const bool isToppingUp = state == State::TopUp;
		if(index < Slots)	// whether a generator charges stays as the owner has it
			return (before & FromGenerator) | (isToppingUp ? FromGrid : 0);
		if(index < 2 * Slots)
			return isToppingUp ? limits.target : Full;
		return index == 2 * Slots ? On : EveryDay;
	}

	// The power of a slot is only for discharging, and how much the grid charges is a current in the battery menu
	bool limitsPower() const override { return false; }
	const char* advice() const override { return "Grid charging must be allowed in the battery menu on the inverter\u2019s display, too. How fast it charges is set there as well. Time of use needs at least one day before you start."; }

	bool judge(const RegisterStore& registers, bool& suits) const override
	{
		uint16_t managedBy;
		if(!registers.get(holding(DeyeBatteryManagedBy), managedBy))
			return false;
		suits = managedBy == DeyeByCharge;
		return true;
	}

private:
	static constexpr size_t Slots = 6;
	static constexpr const char* Keys[] = {
		"slot1_source", "slot2_source", "slot3_source", "slot4_source", "slot5_source", "slot6_source",
		"slot1_charge", "slot2_charge", "slot3_charge", "slot4_charge", "slot5_charge", "slot6_charge", "slots", "slots_days",
	};
};

constexpr size_t DeyeStates::Slots;
constexpr const char* DeyeStates::Keys[];
constexpr DeyeStates States;

}

const BatteryStates* Deye::batteryStates() const { return ownSensors.size() ? &States : nullptr; }

}
