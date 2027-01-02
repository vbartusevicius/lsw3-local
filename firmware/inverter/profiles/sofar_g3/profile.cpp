#include "profile.h"

#include "../../text.h"

namespace inverter {

namespace {

constexpr uint16_t State = 0x0404;
constexpr uint16_t Faults = 0x0405;
constexpr uint16_t FaultRegisters = 12;
constexpr uint16_t SerialNumber = 0x0445;
constexpr uint16_t BatteryVoltage = 0x0604;
constexpr uint16_t Battery2Voltage = 0x060B;
constexpr uint16_t StorageMode = 0x1110;
constexpr uint16_t BatteryAmpereHours = 0x066B;		// what the battery reports; newer inverter software only
constexpr uint16_t BatteryProtocol = 0x1046;
constexpr uint16_t DepthOfDischarge = 0x104D, BackupDepthOfDischarge = 0x104E;
constexpr uint16_t PassiveTimeout = 0x1184;	// and what follows it; for control/battery_control.cpp
constexpr uint16_t ExportLimit = 0x1023;	// on or off, and 100 W; for control/setting_control.cpp
constexpr uint16_t TimingRule = 0x1111, TimeOfUseRule = 0x1120, PeakShaving = 0x1130;	// for control/setting_control.cpp, too
constexpr uint16_t SofarBts = 11;	// raises its voltage to about 400 V, but counts ampere hours at 51.2 V
constexpr double SofarBtsVolts = 51.2;
constexpr uint16_t MostAmpereHours = 10000;
// Pylontech Force-H2, datasheet EN-SD-250121: modules of 37 Ah, "Cycle life > 8,000"
constexpr uint16_t Pylontech = 1;
constexpr uint16_t ForceH2AmpereHours = 37;
constexpr uint16_t ForceH2LeastVoltage = 1500, ForceH2MostVoltage = 5600;	// 0.1 V
constexpr uint16_t ForceH2Cycles = 8000;

const char* const States[] = { "Waiting", "Checking", "On grid", "Emergency power", "Recoverable fault", "Permanent fault",
	"Updating", "Self-charging", "SVG", "PID" };
constexpr uint16_t StateCount = sizeof(States) / sizeof(States[0]);
constexpr uint16_t RecoverableFault = 4, PermanentFault = 5;

const char* const Modes[] = { "Self-use", "Time of use", "Optimized revenue", "Passive", "Peak shaving", "Off grid",
	"Generator", "Export priority" };
constexpr uint16_t ModeCount = sizeof(Modes) / sizeof(Modes[0]);

constexpr RegisterRange Fingerprint[] = {
	{ FunctionCode::ReadHolding, SerialNumber, 8 },
	{ FunctionCode::ReadHolding, State, 1 },
};

constexpr Block Blocks[] = {
	{ { FunctionCode::ReadHolding, 0x0484, 44 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, 0x0584, 6 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, BatteryVoltage, 14 }, Period::Fast, 0 },
	{ { FunctionCode::ReadHolding, State, 40 }, Period::Slow, 23 },
	{ { FunctionCode::ReadHolding, 0x0684, 24 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, StorageMode, 1 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, BatteryAmpereHours, 1 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, BatteryProtocol, 1 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, DepthOfDischarge, 2 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, PassiveTimeout, 2 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, ExportLimit, 2 }, Period::Slow, 0 },
	// Each in one read: the last register tells how saving the others went
	{ { FunctionCode::ReadHolding, TimingRule, 15 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, TimeOfUseRule, 16 }, Period::Slow, 0 },
	{ { FunctionCode::ReadHolding, PeakShaving, 4 }, Period::Slow, 0 },
};

// A model without this battery answers with zeros. Those are not measurements.
template <uint16_t Voltage, Decoder Decode>
bool ifPresent(const RegisterStore& registers, Register source, int32_t& value)
{
	uint16_t voltage;
	return registers.get(holding(Voltage), voltage) && voltage && Decode(registers, source, value);
}
constexpr Decoder BatteryU16 = ifPresent<BatteryVoltage, unsigned16>;
constexpr Decoder BatteryS16 = ifPresent<BatteryVoltage, signed16>;
constexpr Decoder Battery2U16 = ifPresent<Battery2Voltage, unsigned16>;
constexpr Decoder Battery2S16 = ifPresent<Battery2Voltage, signed16>;
constexpr Decoder BatteryU32 = ifPresent<BatteryVoltage, unsigned32HighFirst>;

bool bothPvInputs(const RegisterStore& registers, Register first, int32_t& value)
{
	int32_t second;
	if(!unsigned16(registers, first, value) || !unsigned16(registers, holding(0x0589), second))
		return false;
	value += second;
	return true;
}

constexpr Sensor Sensors[] = {
	{ Metric::PvPower, holding(0x0586), bothPvInputs, 10, 0 },
	{ Metric::LoadPower, holding(0x04AF), signed16, 10, 0 },
	{ Metric::GridPower, holding(0x0488), signed16, 10, 0 },
	{ Metric::BatteryPower, holding(0x0606), BatteryS16, 10, 0 },
	{ Metric::BatteryCharge, holding(0x0608), BatteryU16, 1, 0 },
	{ Metric::InverterPower, holding(0x0485), signed16, 10, 0 },
	{ Metric::SolarToday, holding(0x0684), unsigned32HighFirst, 1, 2 },
	{ Metric::SolarTotal, holding(0x0686), unsigned32HighFirst, 1, 1 },
	{ Metric::LoadToday, holding(0x0688), unsigned32HighFirst, 1, 2 },
	{ Metric::LoadTotal, holding(0x068A), unsigned32HighFirst, 1, 1 },
	{ Metric::ImportToday, holding(0x068C), unsigned32HighFirst, 1, 2 },
	{ Metric::ImportTotal, holding(0x068E), unsigned32HighFirst, 1, 1 },
	{ Metric::ExportToday, holding(0x0690), unsigned32HighFirst, 1, 2 },
	{ Metric::ExportTotal, holding(0x0692), unsigned32HighFirst, 1, 1 },
	{ Metric::ChargeToday, holding(0x0694), BatteryU32, 1, 2 },
	{ Metric::ChargeTotal, holding(0x0696), BatteryU32, 1, 1 },
	{ Metric::DischargeToday, holding(0x0698), BatteryU32, 1, 2 },
	{ Metric::DischargeTotal, holding(0x069A), BatteryU32, 1, 1 },
	{ Metric::Pv1Voltage, holding(0x0584), unsigned16, 1, 1 },
	{ Metric::Pv1Current, holding(0x0585), unsigned16, 1, 2 },
	{ Metric::Pv1Power, holding(0x0586), unsigned16, 10, 0 },
	{ Metric::Pv2Voltage, holding(0x0587), unsigned16, 1, 1 },
	{ Metric::Pv2Current, holding(0x0588), unsigned16, 1, 2 },
	{ Metric::Pv2Power, holding(0x0589), unsigned16, 10, 0 },
	{ Metric::GridFrequency, holding(0x0484), unsigned16, 1, 2 },
	{ Metric::L1Voltage, holding(0x048D), unsigned16, 1, 1 },
	{ Metric::L1Current, holding(0x048E), unsigned16, 1, 2 },
	{ Metric::L1Power, holding(0x0493), signed16, 10, 0 },
	{ Metric::L2Voltage, holding(0x0498), unsigned16, 1, 1 },
	{ Metric::L2Current, holding(0x0499), unsigned16, 1, 2 },
	{ Metric::L2Power, holding(0x049E), signed16, 10, 0 },
	{ Metric::L3Voltage, holding(0x04A3), unsigned16, 1, 1 },
	{ Metric::L3Current, holding(0x04A4), unsigned16, 1, 2 },
	{ Metric::L3Power, holding(0x04A9), signed16, 10, 0 },
	{ Metric::BatteryVoltage, holding(BatteryVoltage), BatteryU16, 1, 1 },
	{ Metric::BatteryCurrent, holding(0x0605), BatteryS16, 1, 2 },
	{ Metric::BatteryTemperature, holding(0x0607), BatteryS16, 1, 0 },
	{ Metric::BatteryHealth, holding(0x0609), BatteryU16, 1, 0 },
	{ Metric::BatteryCycles, holding(0x060A), BatteryU16, 1, 0 },
	{ Metric::Battery2Power, holding(0x060D), Battery2S16, 10, 0 },
	{ Metric::Battery2Charge, holding(0x060F), Battery2U16, 1, 0 },
	{ Metric::InverterTemperature, holding(0x0418), signed16, 1, 0 },
	{ Metric::HeatsinkTemperature, holding(0x041A), signed16, 1, 0 },
	{ Metric::PvInsulation, holding(0x042B), unsigned16, 1, 0 },
};

void readFaults(const RegisterStore& registers, Status& status)
{
	Text list(status.faults, sizeof(status.faults));
	for(uint16_t i = 0; i < FaultRegisters; i++)
	{
		uint16_t bits;
		if(!registers.get(holding(static_cast<uint16_t>(Faults + i)), bits))
			return;
		for(unsigned bit = 0; bit < 16; bit++)
		{
			if(!(bits >> bit & 1))
				continue;
			status.fault = true;
			list.addFormat(list.length() ? " ID%03u" : "ID%03u", i * 16u + bit + 1);
		}
	}
	if(!status.fault)
		list.add("none");
}

}

const char* SofarG3::id() const { return "sofar-g3"; }
const char* SofarG3::name() const { return "Sofar G3 / HYD"; }
Span<RegisterRange> SofarG3::fingerprint() const { return Fingerprint; }
const Definition* SofarG3::definition() const { return findDefinition("sofar-g3hyd"); }
Span<Block> SofarG3::blocks() const { return Blocks; }
Span<Sensor> SofarG3::sensors() const { return Sensors; }

const char* SofarG3::registerName(uint16_t start, uint16_t count) const
{
	struct Name { uint16_t start, count; const char* text; };
	static const Name names[] = {
		{ StorageMode, 1, "Inverter mode" }, { ExportLimit, 2, "Export limit" }, { PeakShaving, 4, "Peak shaving limits" },
		{ TimingRule, 1, "Timing: rule shown" }, { TimingRule, 15, "Timing rule" },
		{ TimeOfUseRule, 1, "Time of use: rule shown" }, { TimeOfUseRule, 16, "Time of use rule" },
		{ PassiveTimeout, 2, "Passive timeout" }, { 0x1187, 6, "Battery window" },
	};
	for(const Name& name : names)
		if(name.start == start && name.count == count)
			return name.text;
	return nullptr;
}

// Serial numbers have 14, 16 or 20 characters. The register range is what tells G3 from older Sofar inverters: their
// serial numbers can start with the same letters.
bool SofarG3::recognise(const RegisterStore& registers, Identity& identity) const
{
	uint16_t state;
	return (readSerial(registers, holding(SerialNumber), 16, identity.serial, sizeof(identity.serial))
		|| readSerial(registers, holding(SerialNumber), 14, identity.serial, sizeof(identity.serial)))
		&& registers.get(holding(State), state) && state < StateCount;
}

void SofarG3::readStatus(const RegisterStore& registers, Status& status) const
{
	uint16_t value;
	if(registers.get(holding(State), value))
	{
		status.state = value < StateCount ? States[value] : "Unknown";
		readFaults(registers, status);
		status.fault = status.fault || value == RecoverableFault || value == PermanentFault;
	}
	if(registers.get(holding(StorageMode), value))
		status.mode = value < ModeCount ? Modes[value] : "Unknown";
}

namespace {

uint16_t ratedCycles(const RegisterStore& registers, uint16_t protocol, uint16_t ampereHours)
{
	uint16_t voltage;
	const bool isForceH2 = protocol == Pylontech && ampereHours % ForceH2AmpereHours == 0
		&& registers.get(holding(BatteryVoltage), voltage) && voltage >= ForceH2LeastVoltage && voltage <= ForceH2MostVoltage;
	return isForceH2 ? ForceH2Cycles : 0;
}

}

// 0x104F has a capacity too, but it is a setting that few owners fill in
bool SofarG3::steersBattery(uint16_t start, uint16_t count) const
{
	constexpr uint16_t StorageMode = 0x1110, PassiveFirst = 0x1187, PassiveLast = 0x118C;
	const uint32_t end = static_cast<uint32_t>(start) + count;
	return (start <= StorageMode && StorageMode < end) || (start <= PassiveLast && PassiveFirst < end);
}

bool SofarG3::readBattery(const RegisterStore& registers, BatteryFacts& battery) const
{
	uint16_t ampereHours, protocol, depth, backupDepth;
	if(!registers.get(holding(BatteryAmpereHours), ampereHours) || !registers.get(holding(BatteryProtocol), protocol)
		|| !registers.get(holding(DepthOfDischarge), depth) || !registers.get(holding(BackupDepthOfDischarge), backupDepth))
		return false;
	if(!ampereHours || ampereHours >= MostAmpereHours || depth > 100 || backupDepth > 100)
		return false;
	battery = { static_cast<double>(ampereHours), protocol == SofarBts ? SofarBtsVolts : 0, 100.0 - depth, 100.0 - backupDepth,
		ratedCycles(registers, protocol, ampereHours) };
	return true;
}

}
