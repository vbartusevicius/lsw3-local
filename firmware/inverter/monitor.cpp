#include "monitor.h"

namespace inverter {

// Seen on a real Sofar HYD over USB, and the usual speed of RS485 and RS232 loggers
const BaudRate Monitor::Speeds[SpeedCount] = { { 115200 }, { 9600 } };

Monitor::Monitor(SerialPort& port, ProfileList detectable)
	: port(port), client(port), list(detectable), activity(&detector)
{
}

void Monitor::start(Millis now, Millis pause)
{
	openBaud = 0;
	state = Link::Silent;
	client.cancel();
	search(now, pause);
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
	speedsTried = 0;
	heard = false;
	for(Verdict& verdict : searchVerdicts)
		verdict = Verdict::NotTried;
	searchAtSpeed();
	activity = &detector;
	waitFrom = now;
	waitFor = pause;
}

void Monitor::searchAtSpeed()
{
	if(chosen)
		detector.beginChosen(*chosen, speed());
	else
		detector.begin(list, speed());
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

// One speed is done. If the answers made sense, the speed is right and there is no need to try another. A new search
// starts with the speed that worked last.
void Monitor::searchFinished(Millis now)
{
	for(size_t i = 0; i < Detector::MaxProfiles; i++)
		if(!chosen && detector.verdict(i) > searchVerdicts[i])
			searchVerdicts[i] = detector.verdict(i);
	heard = heard || detector.heardSomething();
	active = detector.found();
	if(!active && !detector.understoodSomething() && ++speedsTried < SpeedCount)
	{
		speedIndex = (speedIndex + 1) % SpeedCount;
		searchAtSpeed();
		return;
	}
	for(size_t i = 0; i < Detector::MaxProfiles; i++)
		verdicts[i] = searchVerdicts[i];
	if(!active)
	{
		state = heard ? Link::Unknown : Link::Silent;
		search(now, SearchPause);
		return;
	}
	state = Link::Online;
	poller.begin(*active, speed());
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
