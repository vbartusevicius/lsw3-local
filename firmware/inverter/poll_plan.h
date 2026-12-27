#pragma once

#include "profile.h"

namespace inverter {

struct PlannedRead
{
	RegisterRange range;
	Period period;
	uint8_t shorterCount;
	bool joined;	// covers gaps with registers nobody asked for
};

// Which ranges to read for a profile: its own blocks first, then what its definition needs beyond them
class PollPlan
{
public:
	void build(const Profile& profile);
	void clear() { count = 0; }

	size_t size() const { return count; }
	PlannedRead& operator[](size_t index) { return reads[index]; }
	const PlannedRead& operator[](size_t index) const { return reads[index]; }

	// Some inverters refuse a range when one register in it does not exist. Replaces a joined read by exact ones and
	// returns how many were added.
	size_t split(size_t index);

	static constexpr size_t MaxReads = 128;

private:
	bool add(const PlannedRead& read);
	void addDefinition();
	// What is left of a run after the registers the profile's own blocks already read. Can be empty.
	RegisterRange remainder(RegisterRange run) const;

	const Definition* definition = nullptr;
	PlannedRead reads[MaxReads] = {};
	size_t count = 0;
	size_t ownBlocks = 0;
};

}
