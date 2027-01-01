#include "profile.h"

#include "../../text.h"

namespace inverter {

namespace {

constexpr uint16_t DeviceType = 0;
constexpr uint16_t Protocol = 2;
constexpr uint16_t SerialNumber = 3;
constexpr uint16_t SolarInputsAndPhases = 22;	// a byte each
constexpr uint16_t State = 500;

// The first register of each family. Newer inverters use the first form, the published protocol the second.
constexpr uint16_t StringTypes[] = { 0x0002, 0x0200 };
constexpr uint16_t OnePhaseTypes[] = { 0x0003, 0x0300, 0x0103, 0x0104 };
constexpr uint16_t MicroTypes[] = { 0x0004, 0x0400 };
constexpr uint16_t LowVoltageTypes[] = { 0x0005, 0x0500 };
constexpr uint16_t HighVoltageTypes[] = { 0x0006, 0x0007, 0x0008, 0x0600, 0x0601 };

// Read with the details
constexpr uint16_t BatteryManagedBy = 111, ByCharge = 1, NoBattery = 2;
constexpr uint16_t ShutdownCharge = 115;
constexpr uint16_t WorkMode = 142, TimeOfUse = 146;
constexpr uint16_t BmsVoltage = 215;
constexpr uint16_t Warnings = 553, WarningRegisters = 2;
constexpr uint16_t Faults = 555, FaultRegisters = 4;

const char* const States[] = { "Standby", "Checking", "On grid", "Alarm", "Fault" };
constexpr uint16_t StateCount = sizeof(States) / sizeof(States[0]);
constexpr uint16_t AlarmState = 3, FaultState = 4;

const char* const Modes[][2] = {
	{ "Export first", "Export first, time of use" },
	{ "Zero export to load", "Zero export to load, time of use" },
	{ "Zero export to CT", "Zero export to CT, time of use" },
};
constexpr uint16_t ModeCount = sizeof(Modes) / sizeof(Modes[0]);

struct Code
{
	uint8_t number;
	const char* name;
};

// Deye's "MODBUS RTU three-phase energy storage" V104.1, chapter 5.5. Later versions only refer to another document.
constexpr Code WarningCodes[] = {
	{ 2, "Fan" }, { 3, "Grid phases in wrong order" }, { 4, "Meter does not answer" }, { 31, "Battery lost" }, { 32, "Poor link between inverters" },
};
constexpr Code FaultCodes[] = {
	{ 7, "DC/DC soft start" }, { 10, "Auxiliary power supply" }, { 13, "Working mode changed" }, { 18, "AC overcurrent" }, { 20, "DC overcurrent" },
	{ 22, "Emergency stop" }, { 23, "Leakage current" }, { 24, "Low solar insulation" }, { 26, "DC bus unbalanced" }, { 29, "No link between inverters" },
	{ 35, "No grid" }, { 41, "Parallel system stopped" }, { 42, "Grid voltage low" }, { 46, "Battery" }, { 47, "Grid frequency high" },
	{ 48, "Grid frequency low" }, { 49, "Battery" }, { 56, "DC bus voltage low" }, { 58, "Battery does not communicate" }, { 62, "DRM" },
	{ 63, "Solar arc" }, { 64, "Heatsink too hot" },
};

constexpr RegisterRange Fingerprint[] = {
	{ FunctionCode::ReadHolding, DeviceType, 8 },
};

constexpr Block Blocks[] = {
	{ { FunctionCode::ReadHolding, 586, 15 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, 609, 17 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, 690, 5 }, Period::Fast, 0 },		// high words of the powers, may not exist
	{ { FunctionCode::ReadHolding, 636, 18 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, 659, 1 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, 672, 8 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, State, 1 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, 514, 28 }, Period::Slow, 0 },
};

// Stored as tenths of a degree plus 1000
bool temperature(const RegisterStore& registers, Register source, int32_t& value)
{
	if(!unsigned16(registers, source, value) || !value)
		return false;
	value -= 1000;
	return true;
}

// What the battery itself reports. Zeros mean something only while it does.
template <Decoder Decode>
bool fromBms(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t voltage;
	return registers.get(holding(BmsVoltage), voltage) && voltage && Decode(registers, source, value);
}

// Without a battery it counts 0 %, which would look like an empty one
bool charge(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t managedBy;
	return !(registers.get(holding(BatteryManagedBy), managedBy) && managedBy == NoBattery) && unsigned16(registers, source, value);
}

bool percent(const RegisterStore& registers, Register source, int32_t& value)
{
	return unsigned16(registers, source, value) && value > 0 && value <= 100;
}

bool withNext(const RegisterStore& registers, Register source, int32_t& value)
{
	int32_t second;
	const Register next = { source.function, static_cast<uint16_t>(source.address + 1) };
	if(!unsigned16(registers, source, value) || !unsigned16(registers, next, second))
		return false;
	value += second;
	return true;
}

// Protocol 1.04 added the high words of the powers, far from the low ones. Before that, the low word is the whole number.
template <uint16_t High>
bool power32(const RegisterStore& registers, Register source, int32_t& value)
{
	constexpr uint16_t FirstWithHighWords = 0x0104;
	// shortcut: 48 V inverters stay far below this, raise it for a family that does not
	constexpr int32_t MostWatts = 50000;
	uint16_t protocol, high, low;
	if(!registers.get(holding(Protocol), protocol) || protocol < FirstWithHighWords || !registers.get(holding(High), high))
		return signed16(registers, source, value);
	if(!registers.get(source, low))
		return false;
	value = static_cast<int32_t>(static_cast<uint32_t>(high) << 16 | low);
	// The words are read one after the other. If the sign changed in between, they do not belong together and are 65,536 off.
	return (value >= -MostWatts && value <= MostWatts) || signed16(registers, source, value);
}

// Deye counts discharging and importing as positive, so those get a negative factor
constexpr Sensor Sensors[] = {
	{ Metric::PvPower, holding(672), withNext, 1, 0 },
	{ Metric::LoadPower, holding(653), power32<659>, 1, 0 },
	{ Metric::GridPower, holding(625), power32<690>, -1, 0 },
	{ Metric::BatteryPower, holding(590), signed16, -1, 0 },
	{ Metric::BatteryCharge, holding(588), charge, 1, 0 },
	{ Metric::InverterPower, holding(636), power32<694>, 1, 0 },
	{ Metric::SolarToday, holding(529), unsigned16, 1, 1 },
	{ Metric::SolarTotal, holding(534), unsigned32LowFirst, 1, 1 },
	{ Metric::LoadToday, holding(526), unsigned16, 1, 1 },
	{ Metric::LoadTotal, holding(527), unsigned32LowFirst, 1, 1 },
	{ Metric::ImportToday, holding(520), unsigned16, 1, 1 },
	{ Metric::ImportTotal, holding(522), unsigned32LowFirst, 1, 1 },
	{ Metric::ExportToday, holding(521), unsigned16, 1, 1 },
	{ Metric::ExportTotal, holding(524), unsigned32LowFirst, 1, 1 },
	{ Metric::ChargeToday, holding(514), unsigned16, 1, 1 },
	{ Metric::ChargeTotal, holding(516), unsigned32LowFirst, 1, 1 },
	{ Metric::DischargeToday, holding(515), unsigned16, 1, 1 },
	{ Metric::DischargeTotal, holding(518), unsigned32LowFirst, 1, 1 },
	{ Metric::Pv1Voltage, holding(676), unsigned16, 1, 1 },
	{ Metric::Pv1Current, holding(677), unsigned16, 1, 1 },
	{ Metric::Pv1Power, holding(672), unsigned16, 1, 0 },
	{ Metric::Pv2Voltage, holding(678), unsigned16, 1, 1 },
	{ Metric::Pv2Current, holding(679), unsigned16, 1, 1 },
	{ Metric::Pv2Power, holding(673), unsigned16, 1, 0 },
	{ Metric::GridFrequency, holding(609), unsigned16, 1, 2 },
	{ Metric::L1Voltage, holding(598), unsigned16, 1, 1 },
	{ Metric::L2Voltage, holding(599), unsigned16, 1, 1 },
	{ Metric::L3Voltage, holding(600), unsigned16, 1, 1 },
	{ Metric::BatteryVoltage, holding(587), unsigned16, 1, 2 },
	{ Metric::BatteryCurrent, holding(591), signed16, -1, 2 },
	{ Metric::BatteryTemperature, holding(586), temperature, 1, 1 },
	{ Metric::BatteryHealth, holding(224), fromBms<percent>, 1, 0 },
	{ Metric::BatteryChargeLimit, holding(212), fromBms<unsigned16>, 1, 0 },
	{ Metric::BatteryDischargeLimit, holding(213), fromBms<unsigned16>, 1, 0 },
	{ Metric::HeatsinkTemperature, holding(541), temperature, 1, 1 },
};

// False when the registers were not read
template <size_t Count>
bool listCodes(const RegisterStore& registers, uint16_t first, uint16_t words, char letter, const Code (&codes)[Count], Text& list)
{
	constexpr size_t LongestCode = 40;
	for(uint16_t i = 0; i < words; i++)
	{
		uint16_t bits;
		if(!registers.get(holding(static_cast<uint16_t>(first + i)), bits))
			return false;
		for(unsigned bit = 0; bit < 16; bit++)
		{
			if(!(bits >> bit & 1))
				continue;
			if(list.room() < LongestCode)
			{
				list.add(" ...");
				return true;
			}
			const unsigned number = i * 16u + bit + 1;
			list.addFormat("%s%c%02u", list.length() ? ", " : "", letter, number);
			for(const Code& code : codes)
				if(code.number == number)
					list.addFormat(" %s", code.name);
		}
	}
	return true;
}

void readFaults(const RegisterStore& registers, uint16_t state, Status& status)
{
	char buffer[sizeof(status.faults)] = "";
	Text list(buffer, sizeof(buffer));
	// Outside the fault state their meaning is not known to be current
	if(state == FaultState && !listCodes(registers, Faults, FaultRegisters, 'F', FaultCodes, list))
		return;
	if(!listCodes(registers, Warnings, WarningRegisters, 'W', WarningCodes, list))
		return;
	if(!list.length() && state == AlarmState)
		list.add("Alarm without a code");
	status.namesFaults = list.length() > 0;
	Text(status.faults, sizeof(status.faults)).add(list.length() ? buffer : state == FaultState ? "" : "none");
}

constexpr Deye Family[] = {
	{ "deye-string", "Deye string inverter (untested)", StringTypes, "deye-string", {}, {} },
	{ "deye-1p-hybrid", "Deye single-phase hybrid (untested)", OnePhaseTypes, "deye-hybrid", {}, {} },
	{ "deye-micro", "Deye microinverter (untested)", MicroTypes, "deye-micro", {}, {} },
	{ "deye-3p-lv", "Deye three-phase hybrid, 48 V battery", LowVoltageTypes, "deye-p3", Blocks, Sensors },
	{ "deye-3p-hv", "Deye three-phase hybrid, high-voltage battery (untested)", HighVoltageTypes, "deye-p3-v2", {}, {} },
};

}

Span<Deye> deyeProfiles() { return Family; }

Span<RegisterRange> Deye::fingerprint() const { return Fingerprint; }

bool Deye::recognise(const RegisterStore& registers, Identity& identity) const
{
	uint16_t type;
	if(!registers.get(holding(DeviceType), type)
		|| !readSerial(registers, holding(SerialNumber), 10, identity.serial, sizeof(identity.serial)))
		return false;
	for(const uint16_t known : types)
		if(type == known)
			return true;
	return false;
}

uint8_t Deye::solarInputs(const RegisterStore& registers) const
{
	uint16_t value;
	const bool known = ownSensors.size() && registers.get(holding(SolarInputsAndPhases), value) && value >> 8 && value >> 8 <= MostSolarInputs;
	return known ? static_cast<uint8_t>(value >> 8) : MostSolarInputs;
}

void Deye::readStatus(const RegisterStore& registers, Status& status) const
{
	uint16_t value;
	if(!ownSensors.size() || !registers.get(holding(State), value))
		return;
	status.state = value < StateCount ? States[value] : "Unknown";
	status.fault = value == FaultState;
	readFaults(registers, value, status);
	uint16_t mode, timeOfUse;
	if(registers.get(holding(WorkMode), mode) && registers.get(holding(TimeOfUse), timeOfUse))
		status.mode = mode < ModeCount ? Modes[mode][timeOfUse & 1] : "Unknown";
}

bool Deye::readBattery(const RegisterStore& registers, BatteryFacts& battery) const
{
	uint16_t managedBy;
	int32_t shutdown;
	if(!ownSensors.size() || !registers.get(holding(BatteryManagedBy), managedBy) || managedBy != ByCharge
		|| !percent(registers, holding(ShutdownCharge), shutdown))
		return false;
	// Its capacity is a setting, and with time of use the lowest charge depends on the hour: so no times are calculated
	battery = { 0, 0, static_cast<double>(shutdown), static_cast<double>(shutdown), 0 };
	return true;
}

}
