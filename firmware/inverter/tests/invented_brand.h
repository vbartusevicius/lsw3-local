// A brand that does not exist. All that is known about it is this profile: whatever is missing on the page, in MQTT or in Home
// Assistant because of that would be missing for the next real brand, too.
#pragma once

#include "../profile.h"

namespace inverter {

class InventedBrand final : public Profile
{
public:
	const char* id() const override { return "acme"; }
	const char* name() const override { return "Acme 5000"; }
	Span<RegisterRange> fingerprint() const override { return Fingerprint; }
	bool recognise(const RegisterStore& registers, Identity& identity) const override
	{
		uint16_t mark;
		strcpy(identity.serial, "ACME1");
		return registers.get(holding(Mark), mark) && mark == 0xACE0;
	}
	Span<Block> blocks() const override { return Blocks; }
	Span<Sensor> sensors() const override { return Sensors; }
	void readStatus(const RegisterStore&, Status& status) const override { status.state = "Running"; }
	Span<Section> sections() const override { return Sections; }
	Span<Setting> settings() const override { return Settings; }

	static constexpr uint16_t Mark = 0x3000, Power = 0x3001, Offset = 0x3010, Budget = 0x3011, Reserve = 0x3013, Boost = 0x3015;

private:
	static constexpr RegisterRange Fingerprint[] = { { FunctionCode::ReadHolding, Mark, 1 } };
	static constexpr Block Blocks[] = {
		{ { FunctionCode::ReadHolding, Power, 1 }, Period::Fast, 0 },
		{ { FunctionCode::ReadHolding, Offset, 6 }, Period::Slow, 0 },
	};
	static constexpr Sensor Sensors[] = { { Metric::PvPower, holding(Power), unsigned16, 1, 0 } };
	static constexpr const char* OffOn[] = { "Off", "On" };
	static constexpr Setting Settings[] = {
		{ "grid_offset", "Grid offset", Setting::Kind::Number, Offset, 0, 16, -500, 500, "W", nullptr },
		{ "day_budget", "Day budget", Setting::Kind::Number, Budget, 0, 32, 0, 2000000, "Wh", nullptr, nullptr, false, Setting::Layout::HighFirst },
		{ "reserve_power", "Reserve power", Setting::Kind::Number, Reserve, 0, 32, -100000, 100000, "W", nullptr, nullptr, false, Setting::Layout::LowFirst },
		{ "boost", "Boost", Setting::Kind::Choice, Boost, 4, 1, 0, 1, "", OffOn },
	};
	static void writeBoost(const RegisterStore& registers, SectionWriter& section)
	{
		uint16_t value;
		if(!registers.get(holding(Boost), value))
			return;
		section.open(onOrOff(value >> 4 & 1));
		section.row({ "Boost", onOrOff(value >> 4 & 1).with("boost") });
	}
	static constexpr Section Sections[] = { { "Boost", "Boost", writeBoost } };
};

// C++14 needs these outside the class, too
constexpr uint16_t InventedBrand::Mark, InventedBrand::Power, InventedBrand::Offset, InventedBrand::Budget, InventedBrand::Reserve, InventedBrand::Boost;
constexpr RegisterRange InventedBrand::Fingerprint[];
constexpr Block InventedBrand::Blocks[];
constexpr Sensor InventedBrand::Sensors[];
constexpr const char* InventedBrand::OffOn[];
constexpr Setting InventedBrand::Settings[];
constexpr Section InventedBrand::Sections[];

}
