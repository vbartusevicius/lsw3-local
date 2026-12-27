#include "detector.h"

namespace inverter {

void Detector::begin(ProfileList list, BaudRate speed)
{
	chosen = nullptr;
	restart(list, speed);
}

void Detector::beginChosen(const Profile& profile, BaudRate speed)
{
	chosen = &profile;
	restart(ProfileList(&chosen, 1), speed);
}

void Detector::restart(ProfileList list, BaudRate speed)
{
	baud = speed;
	candidates = list;
	match = nullptr;
	matchIdentity = {};
	registers.clear();
	position = step = matches = 0;
	fits = false;
	failures = 0;
	heard = understood = false;
	for(Verdict& verdict : verdicts)
		verdict = Verdict::NotTried;
}

// A profile without a fingerprint can only be chosen by hand. Its first registers show whether anything answers.
Span<RegisterRange> Detector::questions() const
{
	const Profile& profile = *candidates[position];
	const Span<RegisterRange> fingerprint = profile.fingerprint();
	return fingerprint.size() ? fingerprint : Span<RegisterRange>(profile.definition()->runs.begin(), 1);
}

bool Detector::next(Millis, Request& request)
{
	if(finished())
		return false;
	const Profile& profile = *candidates[position];
	request = { baud, profile.unit(), questions()[step] };
	return true;
}

void Detector::done(const Request& request, Outcome outcome, const uint16_t* values)
{
	if(outcome != Outcome::Silent)
		heard = true;
	if(outcome == Outcome::Answered || outcome == Outcome::Refused)
		understood = true;
	switch(outcome)
	{
		case Outcome::Answered:
			failures = 0;
			registers.save(request.range, values);
			if(++step == questions().size())
				judge();
			break;
		case Outcome::Refused:
			if(chosen)
				judge();
			else
				conclude(Verdict::Refused);
			break;
		case Outcome::Garbled:
		case Outcome::Silent:
			if(++failures == Attempts)
				conclude(outcome == Outcome::Silent ? Verdict::Silent : Verdict::Different);
			break;
	}
}

void Detector::judge()
{
	Identity identity = {};
	const Profile& profile = *candidates[position];
	const bool complete = profile.fingerprint().size() && step == profile.fingerprint().size();
	const bool recognised = profile.recognise(registers, identity) && complete;
	if(!recognised && !chosen)
	{
		conclude(Verdict::Different);
		return;
	}
	match = &profile;
	fits = recognised;
	matchIdentity = identity;
	matches++;
	conclude(Verdict::Match);
}

void Detector::conclude(Verdict verdict)
{
	if(position < MaxProfiles)
		verdicts[position] = verdict;
	position++;
	step = 0;
	failures = 0;
	registers.clear();
}

}
