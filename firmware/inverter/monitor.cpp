#include "monitor.h"

namespace inverter {

Monitor::Monitor(SerialPort& port, ProfileList detectable)
	: port(port), client(port), list(detectable), activity(&detector)
{
}

void Monitor::start(Millis now)
{
	openBaud = 0;
	state = Link::Silent;
	search(now, 0);
}

void Monitor::choose(const Profile* profile, Millis now)
{
	chosen = profile;
	start(now);
}

void Monitor::search(Millis now, Millis pause)
{
	active = nullptr;
	poller.end();
	extra.begin(nullptr);
	if(chosen)
		detector.beginChosen(*chosen);
	else
		detector.begin(list);
	activity = &detector;
	waitFrom = now;
	waitFor = pause;
}

void Monitor::tick(Millis now)
{
	if(!client.busy())
	{
		ask(now);
		return;
	}
	Outcome outcome;
	if(!client.finished(now, outcome))
		return;
	(outcome == Outcome::Answered ? answered : failed)++;
	activity->done(request, outcome, client.values());
	if(activity == &poller && outcome == Outcome::Answered)
		extra.observe(poller.registers());
	if(activity == &detector && detector.finished())
		searchFinished(now);
	else if(activity == &poller && poller.lost())
	{
		state = Link::Silent;
		search(now, 0);
	}
}

void Monitor::ask(Millis now)
{
	if(now - waitFrom < waitFor || !client.readyToAsk(now) || !activity->next(now, request))
		return;
	waitFor = 0;
	if(request.baud.value != openBaud)
	{
		openBaud = request.baud.value;
		port.open(request.baud);
	}
	client.ask(request, now);
}

void Monitor::searchFinished(Millis now)
{
	for(size_t i = 0; i < Detector::MaxProfiles; i++)
		verdicts[i] = chosen ? Verdict::NotTried : detector.verdict(i);
	active = detector.found();
	if(!active)
	{
		state = detector.heardSomething() ? Link::Unknown : Link::Silent;
		search(now, SearchPause);
		return;
	}
	state = Link::Online;
	poller.begin(*active);
	extra.begin(active);
	activity = &poller;
}

Status Monitor::status() const
{
	Status status = {};
	if(active)
		active->readStatus(poller.registers(), status);
	return status;
}

}
