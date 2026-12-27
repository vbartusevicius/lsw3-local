#pragma once

#include "derived.h"
#include "text.h"

namespace inverter {

// The last 24 hours in steps of 5 minutes. In memory; storage/recorder.h keeps the steps over a restart.
class History
{
public:
	enum class Series : uint8_t { Solar, Home, Grid, Battery, Charge, Count };

	static constexpr uint32_t Steps = 288;
	static constexpr Millis StepTime = 5 * 60 * 1000;

	// Call about once a second. nullptr while there is no inverter: the step stays empty unless others filled it.
	void sample(const Readings* readings, Millis now);

	// Steps are numbered from the start, so that a reader can continue after new ones arrived
	uint32_t end() const { return written; }
	uint32_t begin() const { return written > Steps ? written - Steps : 0; }
	bool get(Series series, uint32_t step, int32_t& value) const;
	Millis newestAge(Millis now) const { return now - stepStart; }

	static constexpr size_t SeriesCount = static_cast<size_t>(Series::Count);
	// One step as it is stored: in units of 10 W, or in %
	struct Step
	{
		int16_t values[SeriesCount];
		bool isEmpty() const;
	};
	Step stepAt(uint32_t step) const;
	// Puts back a step from before the restart, `ago` steps before the newest one. Returns by how much the numbers of all
	// steps grew to make room for it.
	uint32_t restore(uint32_t ago, const Step& step);

private:
	static constexpr int16_t Unknown = INT16_MIN;
	static constexpr int32_t WattsPerUnit = 10;		// so that 327 kW fit

	void finishStep();

	bool started = false;
	Millis stepStart = 0;
	uint32_t written = 0;
	double sums[SeriesCount] = {};
	uint16_t counts[SeriesCount] = {};
	int16_t values[SeriesCount][Steps] = {};
};

const char* nameOf(History::Series series);
// The steps [from, to) with a comma before each one except `first`
void writeHistory(const History& history, History::Series series, uint32_t first, uint32_t from, uint32_t to, Text& out);

}
