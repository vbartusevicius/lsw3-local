#include "poller.h"

namespace inverter {

void Poller::begin(const Profile& newProfile, BaudRate speed)
{
	end();
	baud = speed;
	profile = &newProfile;
	plan.build(newProfile);
}

void Poller::end()
{
	profile = nullptr;
	plan.clear();
	store.clear();
	for(Progress& entry : progress)
		entry = {};
	missesInARow = 0;
}

RegisterRange Poller::rangeOf(size_t index) const
{
	RegisterRange range = plan[index].range;
	if(progress[index].shorter)
		range.count = plan[index].shorterCount;
	return range;
}

Millis Poller::periodOf(size_t index) const
{
	switch(plan[index].period)
	{
		case Period::Fast: return pace.seconds * Millis(1000);
		case Period::Medium: return MediumPeriod;
		case Period::Slow: break;
	}
	return SlowPeriod;
}

uint32_t Poller::lateness(size_t index, Millis now) const
{
	const Progress& entry = progress[index];
	if(entry.refusals >= MaxMisses)
		return 0;
	if(!entry.asked)
		return UINT32_MAX;
	const Millis period = periodOf(index), passed = now - entry.askedAt;
	return passed / period * 256 + passed % period * 256 / period;
}

// The latest one first, so a long list of details never holds up the power values, or the other way round
bool Poller::next(Millis now, Request& request)
{
	uint32_t latest = 255;
	for(size_t i = 0; i < plan.size(); i++)
	{
		const uint32_t late = lateness(i, now);
		if(late <= latest)
			continue;
		latest = late;
		current = i;
	}
	if(latest == 255)
		return false;
	progress[current].asked = true;
	progress[current].askedAt = now;
	request = { baud, profile->unit(), rangeOf(current) };
	return true;
}

void Poller::done(const Request& request, Outcome outcome, const uint16_t* values)
{
	switch(outcome)
	{
		case Outcome::Answered:
			store.save(request.range, values);
			progress[current].misses = progress[current].refusals = 0;
			missesInARow = 0;
			break;
		case Outcome::Refused:
			refused(current);
			missesInARow = 0;
			break;
		case Outcome::Garbled:
		case Outcome::Silent:
			missed(current);
			break;
	}
}

void Poller::readAgain(uint16_t start, uint16_t count)
{
	for(size_t i = 0; i < plan.size(); i++)
	{
		const RegisterRange range = rangeOf(i);
		if(range.function == FunctionCode::ReadHolding && range.start < start + count && start < range.start + range.count)
		{
			store.forget(range);
			progress[i].asked = false;
			progress[i].refusals = 0;
		}
	}
}

// Inverter firmwares differ. A block this one does not have is dropped, and everything else keeps working.
void Poller::refused(size_t index)
{
	Progress& entry = progress[index];
	if(!entry.shorter && plan[index].shorterCount)
	{
		entry.shorter = true;
		entry.asked = false;
		return;
	}
	if(plan[index].joined)
	{
		store.forget(rangeOf(index));	// or it would hide what the smaller reads bring
		plan.split(index);
		entry = {};
		return;
	}
	if(++entry.refusals >= MaxMisses)
		store.forget(rangeOf(index));
}

// One lost answer keeps the last value. Several do not, so old numbers never look like new ones.
void Poller::missed(size_t index)
{
	missesInARow++;
	if(progress[index].misses < MaxMisses && ++progress[index].misses == MaxMisses)
		store.forget(rangeOf(index));
}

}
