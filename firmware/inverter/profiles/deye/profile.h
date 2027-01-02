#pragma once

#include "../../control/battery_states.h"
#include "../../profile.h"

namespace inverter {

constexpr uint16_t DeyeBatteryManagedBy = 111, DeyeByCharge = 1, DeyeNoBattery = 2;	// 0: by its voltage

// Deye and the same inverters under other names, such as Sunsynk. Register 0 says which family it is. Built from
// published register lists; only the three-phase one with a 48 V battery was seen working.
class Deye final : public Profile
{
public:
	constexpr Deye(const char* id, const char* name, Span<uint16_t> types, const char* definitionId, Span<Block> blocks, Span<Sensor> sensors)
		: ownId(id), ownName(name), types(types), definitionId(definitionId), ownBlocks(blocks), ownSensors(sensors) {}

	const char* id() const override { return ownId; }
	const char* name() const override { return ownName; }
	Span<RegisterRange> fingerprint() const override;
	bool recognise(const RegisterStore& registers, Identity& identity) const override;
	const Definition* definition() const override { return findDefinition(definitionId); }
	Span<Block> blocks() const override { return ownBlocks; }
	Span<Sensor> sensors() const override { return ownSensors; }
	Span<Section> sections() const override;
	Span<Setting> settings() const override;
	void readStatus(const RegisterStore& registers, Status& status) const override;
	bool readBattery(const RegisterStore& registers, BatteryFacts& battery) const override;
	uint8_t solarInputs(const RegisterStore& registers) const override;
	const BatteryStates* batteryStates() const override;

private:
	const char* ownId;
	const char* ownName;
	Span<uint16_t> types;
	const char* definitionId;
	Span<Block> ownBlocks;
	Span<Sensor> ownSensors;
};

Span<Deye> deyeProfiles();

}
