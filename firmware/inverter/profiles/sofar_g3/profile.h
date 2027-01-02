#pragma once

#include "../../profile.h"

namespace inverter {

// Sofar G3 and HYD hybrids, KTL-X G3, and the same inverters sold as ZCS Azzurro
class SofarG3 final : public Profile
{
public:
	constexpr SofarG3() {}

	const char* id() const override;
	const char* name() const override;
	Span<RegisterRange> fingerprint() const override;
	const char* registerName(uint16_t start, uint16_t count) const override;
	const char* valueName(uint16_t address, uint16_t value) const override;
	bool recognise(const RegisterStore& registers, Identity& identity) const override;
	const Definition* definition() const override;
	Span<Block> blocks() const override;
	Span<Sensor> sensors() const override;
	Span<Section> sections() const override;
	void readStatus(const RegisterStore& registers, Status& status) const override;
	const BatteryPort* battery() const override;
	bool takes(const ControlWrite& write) const override;
	Span<ControlEntity> controlEntities() const override;
	bool steersBattery(uint16_t start, uint16_t count) const override;
	bool readBattery(const RegisterStore& registers, BatteryFacts& battery) const override;
};

}
