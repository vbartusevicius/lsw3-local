#pragma once

#include "activity.h"
#include "profile.h"

namespace inverter {

enum class Verdict : uint8_t
{
	NotTried,
	Silent,
	Refused,
	Different,
	Match,
};

// Reads the fingerprint of every profile. The answer counts only if exactly one profile recognises the inverter.
class Detector : public Activity
{
public:
	void begin(ProfileList candidates, BaudRate baud);
	// The owner chose this profile, so it only has to answer
	void beginChosen(const Profile& profile, BaudRate baud);

	bool finished() const { return position == candidates.size(); }
	const Profile* found() const { return finished() && matches == 1 ? match : nullptr; }
	const Identity& identity() const { return matchIdentity; }
	// The whole fingerprint was read and fits. Otherwise found() is only what the owner chose.
	bool recognised() const { return found() && fits; }
	bool heardSomething() const { return heard; }
	// A valid answer arrived, even if only a refusal
	bool understoodSomething() const { return understood; }
	Verdict verdict(size_t index) const { return index < MaxProfiles ? verdicts[index] : Verdict::NotTried; }

	bool next(Millis now, Request& request) override;
	void done(const Request& request, Outcome outcome, const uint16_t* values) override;

	static constexpr size_t MaxProfiles = 16;

private:
	static constexpr uint8_t Attempts = 2;

	void restart(ProfileList list, BaudRate baud);
	Span<RegisterRange> questions() const;
	void judge();
	void conclude(Verdict verdict);

	ProfileList candidates;
	BaudRate baud = {};
	const Profile* chosen = nullptr;
	const Profile* match = nullptr;
	Identity matchIdentity = {};
	SizedRegisterStore<4, 64> registers;
	Verdict verdicts[MaxProfiles] = {};
	size_t position = 0;
	size_t step = 0;
	size_t matches = 0;
	bool fits = false;
	uint8_t failures = 0;
	bool heard = false;
	bool understood = false;
};

}
