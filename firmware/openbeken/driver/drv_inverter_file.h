#ifndef DRV_INVERTER_FILE_H
#define DRV_INVERTER_FILE_H

#include "inverter/control/stopwatch.h"
#include "inverter/stored_line.h"

// One line of text in OpenBeken's file system, for what the owner set. The file system is only touched after a change: a
// logger whose owner never changed anything does not even get one.
class InverterFile
{
public:
	explicit InverterFile(const char* name) : name(name) {}

	// The line as it is in the file. Empty without a file or a file system; neither is created by asking.
	const char* load();
	// What the file stands for, which is also what it does without a file or with a damaged one
	void standsFor(const char* line);
	// Call once a second with the present line. Stores it when it is another one, at most every ten seconds unless it is
	// urgent, never during an update, and stops trying after three failures. True when it was stored.
	bool everySecond(const char* line, bool urgent);

private:
	static constexpr inverter::Millis Pause = 10000;
	static constexpr uint8_t MostFailures = 3;

	const char* name;
	char saved[inverter::LongestLine] = {};
	char tried[inverter::LongestLine] = {};
	inverter::Stopwatch attempted;
	uint8_t failures = 0;
};

#endif
