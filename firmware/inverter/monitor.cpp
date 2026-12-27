#include "monitor.h"

#include <string.h>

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
	failWrite();
	lastAnswer = now;
	asker = Asker::Nobody;
	failGuest();
	search(now, pause);
}

void Monitor::choose(const Profile* profile, Millis now)
{
	chosen = profile;
	start(now);
}

bool Monitor::seatGuest(const GuestRead& read)
{
	if(state != Link::Online || guestState != GuestState::Empty)
		return false;
	guestRequest = read;
	guestState = GuestState::Waiting;
	guestRefusalCode = 0;
	return true;
}

void Monitor::dismissGuest()
{
	if(asker == Asker::Guest)
		asker = Asker::Nobody;	// its answer may still come, and belongs to nobody now
	guestState = GuestState::Empty;
}

bool Monitor::requestWrite(const ControlWrite& write)
{
	if(!takesWrites() || write.isEmpty() || writing == WriteState::Waiting)
		return false;
	wantedWrite = write;
	writing = WriteState::Waiting;
	return true;
}

bool Monitor::cancelWrite()
{
	if(writing != WriteState::Waiting || asker == Asker::Writer)
		return false;
	writing = WriteState::Idle;
	return true;
}

void Monitor::forgetWrite()
{
	if(writing != WriteState::Waiting)
		writing = WriteState::Idle;
}

void Monitor::failWrite()
{
	if(writing == WriteState::Waiting)
		writing = WriteState::Unconfirmed;
	if(asker == Asker::Writer)
		asker = Asker::Nobody;
}

void Monitor::failGuest()
{
	if(guestState != GuestState::Waiting)
		return;
	dismissGuest();
	guestState = GuestState::Failed;
}

void Monitor::search(Millis now, Millis pause)
{
	active = nullptr;
	recognised = false;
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
	if(outcome == Outcome::Answered)
		lastAnswer = now;
	const Asker who = asker;
	asker = Asker::Nobody;
	if(who == Asker::Guest)
		guestDone(outcome);
	if(who == Asker::Writer)
		writing = outcome == Outcome::Answered ? WriteState::Confirmed : outcome == Outcome::Refused ? WriteState::Refused
			: WriteState::Unconfirmed;
	if(who != Asker::Own)	// the poller and the detector never see what was not theirs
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
		failGuest();
		failWrite();
		search(now, 0);
	}
}

void Monitor::guestDone(Outcome outcome)
{
	switch(outcome)
	{
		case Outcome::Answered:
			guestState = GuestState::Answered;
			memcpy(guestRegisters, client.values(), sizeof(guestRegisters));
			break;
		case Outcome::Refused:
			guestState = GuestState::Refused;
			guestRefusalCode = client.refusal();
			break;
		default:
			guestState = GuestState::Failed;
			break;
	}
	guestCount++;
}

void Monitor::ask(Millis now)
{
	if(now - waitFrom < waitFor || !client.readyToAsk(now))
		return;
	if(writing == WriteState::Waiting)
	{
		asker = Asker::Writer;
		writeCount++;
		client.ask(wantedWrite, speed(), active->unit(), now);
		return;
	}
	// Own reads and guests take turns, and whoever has nothing to ask gives the turn away. next() marks a read as asked, so
	// it is only called when that read will be sent.
	const bool guestWaits = guestState == GuestState::Waiting;
	if(!(guestWaits && !guestWentLast) && activity->next(now, request))
	{
		waitFor = 0;
		asker = Asker::Own;
		guestWentLast = false;
		openAndAsk(request, now);
	}
	else if(guestWaits)
	{
		asker = Asker::Guest;
		guestWentLast = true;
		openAndAsk({ speed(), guestRequest.unit, guestRequest.range }, now);
	}
}

void Monitor::openAndAsk(const Request& question, Millis now)
{
	if(question.baud.value != openBaud)
	{
		openBaud = question.baud.value;
		port.open(question.baud);
	}
	client.ask(question, now);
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
	recognised = detector.recognised();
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
