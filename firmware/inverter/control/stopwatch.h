#pragma once

#include "../types.h"

namespace inverter {

// Survives the clock wrapping. "Not running" is a flag of its own, because 0 is a real time.
class Stopwatch
{
public:
	void start(Millis now) { running = true; from = now; }
	void stop() { running = false; }
	bool isRunning() const { return running; }
	bool passed(Millis now, Millis time) const { return running && now - from >= time; }

private:
	bool running = false;
	Millis from = 0;
};

}
