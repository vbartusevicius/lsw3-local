#include "history.h"

#include <math.h>
#include <string.h>

namespace inverter {

namespace {

struct Source
{
	const char* name;
	Metric metric;
};

constexpr Source Sources[] = {
	{ "pv", Metric::PvPower },
	{ "load", Metric::LoadPower },
	{ "grid", Metric::GridPower },
	{ "battery", Metric::BatteryPower },
	{ "soc", Metric::BatteryCharge },
};
static_assert(sizeof(Sources) / sizeof(Sources[0]) == static_cast<size_t>(History::Series::Count), "one source for each series");

bool isPercent(size_t series) { return series == static_cast<size_t>(History::Series::Charge); }

}

void History::sample(const Readings* readings, Millis now)
{
	if(!started)
	{
		started = true;
		stepStart = now;
	}
	while(now - stepStart >= StepTime)
	{
		finishStep();
		stepStart += StepTime;
	}
	if(!readings)
		return;
	for(size_t i = 0; i < SeriesCount; i++)
	{
		double value;
		if(!readings->get(Sources[i].metric, value))
			continue;
		sums[i] += value;
		counts[i]++;
	}
}

void History::finishStep()
{
	for(size_t i = 0; i < SeriesCount; i++)
	{
		int16_t& slot = values[i][written % Steps];
		slot = Unknown;
		if(counts[i])
			slot = static_cast<int16_t>(lround(sums[i] / counts[i] / (isPercent(i) ? 1 : WattsPerUnit)));
		sums[i] = 0;
		counts[i] = 0;
	}
	written++;
}

bool History::get(Series series, uint32_t step, int32_t& value) const
{
	const size_t index = static_cast<size_t>(series);
	if(step < begin() || step >= end() || values[index][step % Steps] == Unknown)
		return false;
	value = values[index][step % Steps] * (isPercent(index) ? 1 : WattsPerUnit);
	return true;
}

bool History::Step::isEmpty() const
{
	for(const int16_t value : values)
		if(value != Unknown)
			return false;
	return true;
}

History::Step History::stepAt(uint32_t step) const
{
	Step result;
	for(size_t i = 0; i < SeriesCount; i++)
		result.values[i] = step >= begin() && step < end() ? values[i][step % Steps] : Unknown;
	return result;
}

uint32_t History::restore(uint32_t ago, const Step& step)
{
	if(ago >= Steps || (written > Steps && ago >= written))
		return 0;
	const uint32_t room = ago < written ? 0 : ago + 1 - written;
	for(size_t i = 0; i < SeriesCount; i++)
	{
		if(room)
		{
			memmove(values[i] + room, values[i], written * sizeof(values[i][0]));
			for(uint32_t k = 0; k < room; k++)
				values[i][k] = Unknown;
		}
		int16_t& slot = values[i][(written + room - 1 - ago) % Steps];
		if(slot == Unknown)
			slot = step.values[i];
	}
	written += room;
	return room;
}

const char* nameOf(History::Series series) { return Sources[static_cast<size_t>(series)].name; }

void writeHistory(const History& history, History::Series series, uint32_t first, uint32_t from, uint32_t to, Text& out)
{
	for(uint32_t step = from; step < to; step++)
	{
		int32_t value;
		out.add(step == first ? "" : ",");
		if(history.get(series, step, value))
			out.addFormat("%ld", static_cast<long>(value));
		else
			out.add("null");
	}
}

}
