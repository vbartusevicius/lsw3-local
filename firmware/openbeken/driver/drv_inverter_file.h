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

// The same for a line that must not get lost. OpenBeken removes a file before it writes it again, so there are two copies, written one after
// the other and read back: a power cut or a failure leaves one of them.
class SafeFile
{
public:
	SafeFile(const char* first, const char* second) : names{ first, second } {}

	// Gives `take` the newest copy, and the other one if that is not taken. False when there is a line, but none was taken.
	bool load(bool (*take)(const char* line));
	// Call once a second with the present line, which can be empty. Stores it at once when it is another one
	void everySecond(const char* line);
	// In both copies
	bool holds(const char* line) const { return isKnown && !strcmp(line, saved); }

private:
	static constexpr inverter::Millis Pause = 10000;
	static constexpr uint8_t MostFailures = 3;

	static bool store(const char* name, const char* text);

	const char* names[2];
	char saved[inverter::LongestLine] = {};
	char tried[inverter::LongestLine] = {};
	bool isKnown = false;	// both copies are `saved`
	inverter::Stopwatch failed;
	uint8_t failures = 0;
};

#endif
