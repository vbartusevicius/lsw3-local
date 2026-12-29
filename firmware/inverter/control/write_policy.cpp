#include "write_policy.h"

namespace inverter {

void WritePolicy::tick(Millis now)
{
	if(carriedFor.passed(now, MirrorDelay))
		carriedFor.stop();
}

void WritePolicy::restart()
{
	compared = known = false;
	forgetFailures();
}

void WritePolicy::forgetFailures()
{
	refusals = misses = 0;
	failed.stop();
}

void WritePolicy::overwritten(Millis now)
{
	constexpr BatteryWindow Unknown = { 1, 0 };	// no wanted window is like this, so none counts as carried out
	restart();
	carried = Unknown;
	carriedFor.start(now);
}

void WritePolicy::compare(const BatteryWindow& wanted, const BatteryWindow* found, Millis now)
{
	compared = true;
	const bool outdated = carriedFor.isRunning() && carried != wanted;
	if(!found || *found != wanted || outdated)
		return;
	known = true;
	inForce = wanted;
	renewed.start(now);
}

Millis WritePolicy::retryDelay() const
{
	const unsigned failures = refusals > misses ? refusals : misses;
	return failures ? FirstRetry << (failures - 1) : 0;
}

WritePolicy::Step WritePolicy::next(const BatteryWindow& wanted, Millis renewal, Millis now) const
{
	if(isInForce(wanted) && !(renewal && renewed.passed(now, renewal)))
		return Step::Nothing;
	if(failed.isRunning() && !failed.passed(now, retryDelay()))
		return Step::Later;
	return Step::Go;
}

void WritePolicy::sent(const BatteryWindow& window)
{
	if(window != last)
		refusals = 0;
	last = window;
}

void WritePolicy::confirmed(Millis now)
{
	forgetFailures();
	known = true;
	inForce = carried = last;
	renewed.start(now);
	carriedFor.start(now);
}

// Not carried out, so what was in force still is
void WritePolicy::refused(Millis now)
{
	refusals++;
	failed.start(now);
}

// Carried out or not: nobody knows
void WritePolicy::unanswered(Millis now)
{
	misses++;
	failed.start(now);
	known = false;
	carried = last;
	carriedFor.start(now);
}

}
