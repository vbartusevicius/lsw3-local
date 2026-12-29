#pragma once

#include "control_settings.h"
#include "stopwatch.h"

namespace inverter {

// Whether a window has to be written now: only when it is not in force yet, and later again after a failure.
class WritePolicy
{
public:
	enum class Step : uint8_t
	{
		Nothing,	// it is in force
		Later,		// waiting to try again
		Go,
	};

	static constexpr uint8_t MostTries = 5;
	static constexpr uint8_t MostRefusals = 3;
	static constexpr Millis FirstRetry = 5000;	// doubles every time
	static constexpr Millis MirrorDelay = 600000;

	void tick(Millis now);
	// What is in force has to be found out again: after the start, a lost link, or while something else may have written
	void restart();
	void forgetFailures();
	// Another program wrote something else, which the registers may show only later
	void overwritten(Millis now);

	bool isCompared() const { return compared; }
	// `found` is what the inverter says it holds; nullptr when it did not say
	void compare(const BatteryWindow& wanted, const BatteryWindow* found, Millis now);
	bool isInForce(const BatteryWindow& window) const { return known && window == inForce; }
	bool isRetrying() const { return refusals || misses; }

	// renewal: how often an unchanged window has to be repeated, 0 = never
	Step next(const BatteryWindow& wanted, Millis renewal, Millis now) const;
	void sent(const BatteryWindow& window);
	void confirmed(Millis now);
	void refused(Millis now);
	void unanswered(Millis now);

	bool refusedTooOften() const { return refusals >= MostRefusals; }
	bool unansweredTooOften() const { return misses >= MostTries; }
	const BatteryWindow& lastSent() const { return last; }

private:
	Millis retryDelay() const;

	bool compared = false;
	bool known = false;
	BatteryWindow inForce = {};
	Stopwatch renewed;
	BatteryWindow last = {};	// handed over last, whatever became of it
	BatteryWindow carried = {};	// probably carried out last. The registers that can be read may still show the one before.
	Stopwatch carriedFor;
	uint8_t refusals = 0;
	uint8_t misses = 0;
	Stopwatch failed;
};

}
