#pragma once

#include "activity.h"
#include "poll_plan.h"
#include "reading_pace.h"

namespace inverter {

// Keeps the values of one inverter up to date
class Poller : public Activity
{
public:
	void begin(const Profile& profile, BaudRate baud);
	void end();

	// At any time, also for the next inverter
	void setPace(ReadingPace wanted) { pace = wanted; }
	ReadingPace readingPace() const { return pace; }

	// Several questions in a row stayed without an answer
	bool lost() const { return missesInARow >= MaxMisses; }
	const RegisterStore& registers() const { return store; }

	// Somebody changes these: they are unknown until they have been read again, which is soon
	void readAgain(uint16_t start, uint16_t count);

	bool next(Millis now, Request& request) override;
	void done(const Request& request, Outcome outcome, const uint16_t* values) override;

	static constexpr Millis MediumPeriod = 10000;
	static constexpr Millis SlowPeriod = 30000;

private:
	static constexpr uint8_t MaxMisses = 3;

	struct Progress
	{
		Millis askedAt;
		bool asked;
		bool shorter;
		uint8_t misses;
		uint8_t refusals;
	};

	Millis periodOf(size_t index) const;
	// How late a read is, in 1/256 of its period. Below 256 it is not due yet.
	uint32_t lateness(size_t index, Millis now) const;
	RegisterRange rangeOf(size_t index) const;
	void refused(size_t index);
	void missed(size_t index);

	const Profile* profile = nullptr;
	BaudRate baud = {};
	ReadingPace pace;
	PollPlan plan;
	SizedRegisterStore<PollPlan::MaxReads, 1536> store;
	Progress progress[PollPlan::MaxReads] = {};
	size_t current = 0;
	uint8_t missesInARow = 0;
};

}
