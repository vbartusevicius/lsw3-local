#include "battery_saver.h"

namespace inverter {

const char* strategyName(SaverStrategy strategy)
{
	switch(strategy)
	{
		case SaverStrategy::None: break;
		case SaverStrategy::Window: return "window";
		case SaverStrategy::Loop: return "loop";
		case SaverStrategy::Hold: return "hold";
		case SaverStrategy::TopUp: return "topup";
	}
	return "none";
}

namespace saver {

bool shouldTopUp(bool toppingUp, bool chargeKnown, double charge, const ControlSettings& settings)
{
	if(!settings.chargeFloor)
		return false;
	if(!chargeKnown)
		return toppingUp;
	return toppingUp ? charge < settings.chargeTarget : charge <= settings.chargeFloor;
}

bool ignoresWindow(const BatterySample& sample, int32_t most)
{
	if(sample.battery < -Tolerance)
		return true;
	return most >= Tolerance && sample.grid > Tolerance && sample.chargeKnown && sample.charge < NearlyFull && sample.battery < 100;
}

int32_t followSurplus(int32_t charging, int32_t grid, int32_t most)
{
	const int32_t power = charging + grid;
	return power < 0 ? 0 : power > most ? most : power;
}

// Starting and stopping always matters
bool isWorthWriting(int32_t power, int32_t before)
{
	const int32_t change = power - before;
	return change >= LeastChange || change <= -LeastChange || (power == 0) != (before == 0);
}

bool takes(int32_t ordered, int32_t battery)
{
	const int32_t share = ordered / 10;
	return battery >= ordered - (share > Tolerance ? share : Tolerance);
}

}

void BatterySaver::start()
{
	*this = BatterySaver();
}

void BatterySaver::linkLost()
{
	chargeSeen = false;
	violations = 0;
	last = {};
	sampled.stop();
}

bool BatterySaver::isReady(const ControlSettings& settings) const
{
	return (chargeSeen || !settings.chargeFloor) && (strategy(settings) != SaverStrategy::Loop || last.powerKnown);
}

BatteryWindow BatterySaver::window(const ControlSettings& settings) const
{
	switch(strategy(settings))
	{
		case SaverStrategy::TopUp:
			return { settings.topUpPower, fixedTopUp ? settings.topUpPower : settings.saverMaxPower };
		case SaverStrategy::Loop:
		{
			const int32_t power = saver::followSurplus(loopPower, 0, settings.saverMaxPower);
			return { power, power };
		}
		default:
			return { 0, settings.saverMaxPower };
	}
}

SaverStrategy BatterySaver::strategy(const ControlSettings& settings) const
{
	return isToppingUp(settings) ? SaverStrategy::TopUp : looping ? SaverStrategy::Loop : SaverStrategy::Window;
}

// The monitor does not count its readings, so this looks at the values as often as they are read.
bool BatterySaver::isNewSample(const BatterySample& sample, Millis now)
{
	if(!sample.powerKnown || (sampled.isRunning() && !sampled.passed(now, samplePeriod)))
		return false;
	sampled.start(now);
	return true;
}

void BatterySaver::watch(const ControlSettings& settings, const BatterySample& sample, bool inForce, bool sparing, Millis now)
{
	last = sample;
	chargeSeen = chargeSeen || sample.chargeKnown;
	const bool wasToppingUp = toppingUp;
	low = saver::shouldTopUp(low, sample.chargeKnown, sample.charge, settings);
	toppingUp = isToppingUp(settings);
	const bool fresh = isNewSample(sample, now);
	if(toppingUp)
	{
		fixedTopUp = fixedTopUp && wasToppingUp;	// a new top-up tries the window again
		return;
	}
	if(wasToppingUp)
	{
		violations = 0;
		if(looping)
			beginLoop(settings, now);
		return;
	}
	if(looping)
	{
		if(fresh)
			stepLoop(settings, sample, sparing, now);
		if(atZero.passed(now, IdleLapse))
			idle = true;
		return;
	}
	if(!fresh || !inForce)
		return;
	if(!saver::ignoresWindow(sample, settings.saverMaxPower))
		violations = 0;
	else if(++violations >= saver::MostViolations)
		beginLoop(settings, now);
}

bool BatterySaver::useOtherWay(const ControlSettings& settings, Millis now)
{
	if(isToppingUp(settings))
	{
		if(fixedTopUp || settings.topUpPower == settings.saverMaxPower)
			return false;
		fixedTopUp = true;
		return true;
	}
	if(looping)
		return false;
	beginLoop(settings, now);
	return true;
}

void BatterySaver::beginLoop(const ControlSettings& settings, Millis now)
{
	looping = true;
	violations = 0;
	loopPower = last.powerKnown ? saver::followSurplus(0, last.grid, settings.saverMaxPower) : 0;
	changed.start(now);
	atZero.stop();
	idle = false;
	noteIdle(loopPower, now);
}

// Each step starts from the power that is in force, not from the step before: between two writes the inverter has not
// heard about the steps, and adding them up would overshoot.
void BatterySaver::stepLoop(const ControlSettings& settings, const BatterySample& sample, bool sparing, Millis now)
{
	if(!changed.passed(now, 2 * samplePeriod))	// until then the values may be older than the change
		return;
	// Ordering more than the battery takes would only add up, and be charged from the grid once it takes it
	const bool takesAll = saver::takes(loopPower, sample.battery);
	if(!takesAll && sample.grid >= 0)
		return;
	const int32_t charging = takesAll ? loopPower : sample.battery > 0 ? sample.battery : 0;
	int32_t power = saver::followSurplus(charging, sample.grid, settings.saverMaxPower);
	if(sparing && power < loopPower)
		power = 0;
	noteIdle(power, now);
	if(!saver::isWorthWriting(power, loopPower))
		return;
	// Stopping cannot wait: until then the battery is charged from the grid
	if(power && (sparing || !changed.passed(now, LoopGap)))
		return;
	loopPower = power;
	changed.start(now);
}

void BatterySaver::noteIdle(int32_t power, Millis now)
{
	if(power)
	{
		atZero.stop();
		idle = false;
	}
	else if(!atZero.isRunning())
		atZero.start(now);
}

}
