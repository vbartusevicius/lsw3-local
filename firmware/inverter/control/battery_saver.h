#pragma once

#include "control_settings.h"
#include "stopwatch.h"

namespace inverter {

// What the saver decides from. Grid power is positive while exporting, battery power while charging.
struct BatterySample
{
	bool powerKnown;
	int32_t grid;
	int32_t battery;
	bool chargeKnown;
	double charge;	// %
};

enum class SaverStrategy : uint8_t
{
	None,
	Window,	// 0 to the maximum: the inverter itself follows the sun, and nothing more has to be written
	Loop,	// for inverters that do not respect that window: a fixed power, adjusted from the measured grid power
	Hold,	// for inverters without a window: they are set to charge from the sun and not to discharge
	TopUp,	// charge fell to the floor: charging, also from the grid, up to the target
};
const char* strategyName(SaverStrategy strategy);

// The decisions, without any state
namespace saver {

constexpr int32_t LeastChange = 100;	// W
constexpr int32_t Tolerance = 300;		// W
constexpr double NearlyFull = 95;		// %; from here the battery itself limits charging
constexpr uint8_t MostViolations = 10;

// Topping up starts at the floor and ends at the target
bool shouldTopUp(bool toppingUp, bool chargeKnown, double charge, const ControlSettings& settings);
// The battery does something that the window 0 to `most` forbids, or leaves out what it asks for
bool ignoresWindow(const BatterySample& sample, int32_t most);
// The charging power that would bring the grid power to 0
int32_t followSurplus(int32_t charging, int32_t grid, int32_t most);
bool isWorthWriting(int32_t power, int32_t before);
// Not when the battery is full, cold, or not obeying at all
bool takes(int32_t ordered, int32_t battery);

}

// Battery saver: keeps the battery for an outage. Charges from the sun and never discharges.
class BatterySaver
{
public:
	static constexpr Millis SamplePeriod = 5000;	// at least this long between two looks at the power values
	static constexpr Millis LoopGap = 60000;		// between two changes of the loop
	static constexpr Millis IdleLapse = 600000;		// then 0 W is not repeated any more, all night

	void start();
	// How often the power values are read
	void setReadingPeriod(Millis period) { samplePeriod = period > SamplePeriod ? period : SamplePeriod; }
	void linkLost();
	void settingsChanged() { fixedTopUp = false; }

	// inForce: the inverter has confirmed window(). sparing: too few writes are left for anything but stopping.
	void watch(const ControlSettings& settings, const BatterySample& sample, bool inForce, bool sparing, Millis now);
	// The inverter refuses window(). False when there is no other way to try.
	bool useOtherWay(const ControlSettings& settings, Millis now);

	// False until what the decision needs has been read
	bool isReady(const ControlSettings& settings) const;
	BatteryWindow window(const ControlSettings& settings) const;
	SaverStrategy strategy(const ControlSettings& settings) const;
	// At 0 W for so long that repeating it is pointless
	bool isIdle(const ControlSettings& settings) const { return idle && strategy(settings) == SaverStrategy::Loop; }

private:
	bool isToppingUp(const ControlSettings& settings) const { return low && settings.topUpPower > 0; }
	bool isNewSample(const BatterySample& sample, Millis now);
	void beginLoop(const ControlSettings& settings, Millis now);
	void stepLoop(const ControlSettings& settings, const BatterySample& sample, bool sparing, Millis now);
	void noteIdle(int32_t power, Millis now);

	bool low = false;	// charge fell to the floor, and is not back at the target
	bool toppingUp = false;	// when it was last watched
	bool chargeSeen = false;
	bool fixedTopUp = false;
	bool looping = false;
	uint8_t violations = 0;
	BatterySample last = {};
	Millis samplePeriod = SamplePeriod;
	Stopwatch sampled;
	int32_t loopPower = 0;
	Stopwatch changed;
	Stopwatch atZero;
	bool idle = false;
};

}
