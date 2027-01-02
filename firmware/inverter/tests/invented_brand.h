// A brand that does not exist. All that is known about it is this profile: whatever is missing on the page, in MQTT or in Home
// Assistant because of that would be missing for the next real brand, too.
#pragma once

#include "../control/battery_port.h"
#include "../control/battery_states.h"
#include "../control/control_write.h"
#include "../profile.h"

namespace inverter {

// Its battery stays between two registers, lowest and highest, while the one before them is 1
class InventedWrite : public ControlWrite
{
public:
	static constexpr uint16_t Steered = 0x3020, Lowest = 0x3021;

	static bool window(const BatteryWindow& window, ControlWrite& write)
	{
		InventedWrite made(Lowest, 2);
		made.put(0, static_cast<uint16_t>(window.lowest));
		made.put(1, static_cast<uint16_t>(window.highest));
		write = made;
		return true;
	}

private:
	using ControlWrite::ControlWrite;
};

class InventedBattery final : public BatteryPort
{
public:
	constexpr InventedBattery() {}
	Readiness readiness(const RegisterStore& registers) const override
	{
		uint16_t steered;
		return !registers.get(holding(InventedWrite::Steered), steered) ? Readiness::Unknown : steered ? Readiness::Ready : Readiness::OtherMode;
	}
	bool find(const RegisterStore& registers, BatteryWindow& window) const override
	{
		return signedAt(registers, InventedWrite::Lowest, window.lowest) && signedAt(registers, InventedWrite::Lowest + 1, window.highest);
	}
	bool order(const BatteryWindow& window, ControlWrite& write) const override { return InventedWrite::window(window, write); }
	uint16_t keepsFor(const RegisterStore&) const override { return 0; }

private:
	static bool signedAt(const RegisterStore& registers, uint16_t address, int32_t& value)
	{
		uint16_t raw;
		if(!registers.get(holding(address), raw))
			return false;
		value = static_cast<int16_t>(raw);
		return true;
	}
};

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
	const BatteryPort* battery() const override { return &Battery; }
	bool takes(const ControlWrite& write) const override { return write.start() == InventedWrite::Lowest && write.size() == 2; }
	bool steersBattery(uint16_t start, uint16_t count) const override { return start <= InventedWrite::Lowest + 1 && start + count > InventedWrite::Steered; }

	static constexpr uint16_t Mark = 0x3000, Power = 0x3001, Offset = 0x3010, Budget = 0x3011, Reserve = 0x3013, Boost = 0x3015;

private:
	static constexpr RegisterRange Fingerprint[] = { { FunctionCode::ReadHolding, Mark, 1 } };
	static constexpr Block Blocks[] = {
		{ { FunctionCode::ReadHolding, Power, 1 }, Period::Fast, 0 },
		{ { FunctionCode::ReadHolding, Offset, 6 }, Period::Slow, 0 },
		{ { FunctionCode::ReadHolding, InventedWrite::Steered, 3 }, Period::Slow, 0 },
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
	static constexpr InventedBattery Battery{};
};

// C++14 needs these outside the class, too
constexpr uint16_t InventedBrand::Mark, InventedBrand::Power, InventedBrand::Offset, InventedBrand::Budget, InventedBrand::Reserve, InventedBrand::Boost;
constexpr RegisterRange InventedBrand::Fingerprint[];
constexpr Block InventedBrand::Blocks[];
constexpr Sensor InventedBrand::Sensors[];
constexpr const char* InventedBrand::OffOn[];
constexpr Setting InventedBrand::Settings[];
constexpr Section InventedBrand::Sections[];
constexpr InventedBattery InventedBrand::Battery;
constexpr uint16_t InventedWrite::Steered, InventedWrite::Lowest;

// Another one, whose battery cannot be told a window: it keeps a reserve, and charges up to it from the grid when that is allowed
class ReserveStates final : public BatteryStates
{
public:
	constexpr ReserveStates() {}
	Span<const char* const> keys() const override { return Keys; }
	int32_t value(State state, size_t index, int32_t, const SaverLimits& limits) const override
	{
		const bool isToppingUp = state == State::TopUp;
		return index == 0 ? isToppingUp : index == 1 ? (isToppingUp ? limits.target : 100) : limits.topUpPower;
	}

private:
	static constexpr const char* Keys[] = { "grid_charge", "reserve", "grid_charge_power" };
};

class ReserveBrand final : public Profile
{
public:
	const char* id() const override { return "reserve"; }
	const char* name() const override { return "Reserve 5000"; }
	Span<RegisterRange> fingerprint() const override { return Fingerprint; }
	bool recognise(const RegisterStore& registers, Identity& identity) const override
	{
		uint16_t mark;
		const bool found = registers.get(holding(Mark), mark) && mark >> 4 == 0xACE;	// its last digit is the serial number
		snprintf(identity.serial, sizeof(identity.serial), "RES%u", found ? mark & 15u : 0u);
		return found;
	}
	Span<Block> blocks() const override { return Blocks; }
	Span<Sensor> sensors() const override { return Sensors; }
	void readStatus(const RegisterStore&, Status& status) const override { status.state = "Running"; }
	Span<Setting> settings() const override { return Settings; }
	const BatteryStates* batteryStates() const override { return &States; }

	static constexpr uint16_t Mark = 0x4000, Charge = 0x4001, Flags = 0x4010, Reserve = 0x4100, Power = 0x4200;	// far apart, so each is read alone

private:
	static constexpr RegisterRange Fingerprint[] = { { FunctionCode::ReadHolding, Mark, 1 } };
	static constexpr Block Blocks[] = {
		{ { FunctionCode::ReadHolding, Charge, 1 }, Period::Fast, 0 },
		{ { FunctionCode::ReadHolding, Flags, 1 }, Period::Slow, 0 },
		{ { FunctionCode::ReadHolding, Reserve, 1 }, Period::Slow, 0 },
		{ { FunctionCode::ReadHolding, Power, 1 }, Period::Slow, 0 },
	};
	static constexpr Sensor Sensors[] = { { Metric::BatteryCharge, holding(Charge), unsigned16, 1, 0 } };
	static constexpr const char* OffOn[] = { "Off", "On" };
	static constexpr Setting Settings[] = {
		{ "grid_charge", "Charge from the grid", Setting::Kind::Choice, Flags, 2, 1, 0, 1, "", OffOn },
		{ "reserve", "Reserve", Setting::Kind::Number, Reserve, 0, 16, 10, 100, "%", nullptr },
		{ "grid_charge_power", "Power from the grid", Setting::Kind::Number, Power, 0, 16, 0, 8000, "W", nullptr },
	};
	static constexpr ReserveStates States{};
};

constexpr const char* ReserveStates::Keys[];
constexpr uint16_t ReserveBrand::Mark, ReserveBrand::Charge, ReserveBrand::Flags, ReserveBrand::Reserve, ReserveBrand::Power;
constexpr RegisterRange ReserveBrand::Fingerprint[];
constexpr Block ReserveBrand::Blocks[];
constexpr Sensor ReserveBrand::Sensors[];
constexpr const char* ReserveBrand::OffOn[];
constexpr Setting ReserveBrand::Settings[];
constexpr ReserveStates ReserveBrand::States;

}
