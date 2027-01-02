#pragma once

#include "decode.h"
#include "definitions/definitions.h"
#include "field_value.h"
#include "metric.h"
#include "sections.h"
#include "types.h"

namespace inverter {

class BatteryPort;
class BatteryStates;
class ControlWrite;
struct ControlEntity;

enum class Period : uint8_t
{
	Fast,	// power
	Medium,	// everything, for inverters without blocks of their own
	Slow,	// totals, temperatures, state, details
};

struct Block
{
	RegisterRange range;
	Period period;
	uint8_t shorterCount;	// older inverter firmware may refuse the full range; 0 when there is no shorter one
};

struct Sensor
{
	Metric metric;
	Register source;
	Decoder decode;
	int16_t factor;		// raw value to the last shown digit; negative where the inverter's sign is the other way round
	uint8_t decimals;
};

struct Identity
{
	char serial[24];
};

// What is needed to turn a charge level into energy and time
struct BatteryFacts
{
	double ampereHours;		// 0 while unknown
	double ratedVolts;		// 0 when the measured voltage is the one to use
	double reserve;			// lowest charge in % while the grid is there
	double backupReserve;	// and without it
	uint16_t ratedCycles;	// full cycles its maker promises, 0 while unknown
};

struct Status
{
	const char* state;	// nullptr while unknown
	const char* mode;
	bool fault;
	char faults[128];
	bool namesFaults;		// not only their numbers
};

// One inverter family. To support another one, add a class like this and list it in profiles.cpp.
class Profile
{
public:
	virtual const char* id() const = 0;
	virtual const char* name() const = 0;
	virtual UnitAddress unit() const { return { 1 }; }

	// Everything else this family can tell, from the generated tables. nullptr when there are none.
	virtual const Definition* definition() const { return nullptr; }

	// What detection reads, and whether the answers can only come from this family. Be strict: a wrong "yes" publishes
	// wrong numbers, a wrong "no" only means the owner has to choose by hand.
	virtual Span<RegisterRange> fingerprint() const = 0;
	virtual bool recognise(const RegisterStore& registers, Identity& identity) const = 0;

	// What people call registers that are no settings(), for the recorded messages. nullptr when it has no name
	virtual const char* registerName(uint16_t, uint16_t) const { return nullptr; }
	// The same for what such a register can hold
	virtual const char* valueName(uint16_t, uint16_t) const { return nullptr; }

	virtual Span<Block> blocks() const = 0;
	virtual Span<Sensor> sensors() const = 0;
	virtual void readStatus(const RegisterStore& registers, Status& status) const = 0;
	// How it is set, to look at
	virtual Span<Section> sections() const { return {}; }
	// What its owner may change, each on its own
	virtual Span<Setting> settings() const { return {}; }
	// For battery control. nullptr where the battery cannot be told a window
	virtual const BatteryPort* battery() const { return nullptr; }
	// For battery saver on inverters that cannot: it changes some of settings() instead. nullptr where nobody knows which
	virtual const BatteryStates* batteryStates() const { return nullptr; }
	// Whether the write class of this family makes writes like this one. Those of settings() do not come here.
	virtual bool takes(const ControlWrite&) const { return false; }
	// What Home Assistant gets beside the settings and battery control
	virtual Span<ControlEntity> controlEntities() const { return {}; }
	// Whether a write there changes who decides what the battery does. Only registers that are read and written with 3 and 16.
	virtual bool steersBattery(uint16_t, uint16_t) const { return false; }
	// False while unknown
	virtual bool readBattery(const RegisterStore&, BatteryFacts&) const { return false; }
	// How many it has, if it tells. The registers of others can hold anything.
	virtual uint8_t solarInputs(const RegisterStore&) const { return MostSolarInputs; }

protected:
	~Profile() = default;
};

using ProfileList = Span<const Profile* const>;

// Inverters that can be recognised without help
ProfileList detectableProfiles();
// Those, and all that the owner has to choose by name
ProfileList allProfiles();
const Profile* findProfile(ProfileList profiles, const char* id);

bool readSensor(const Sensor& sensor, const RegisterStore& registers, int32_t& value);

}
