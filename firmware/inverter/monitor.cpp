#include "monitor.h"

#include <string.h>

namespace inverter {

// Seen on a real Sofar HYD over USB, then the usual speed of RS485 and RS232 loggers, then what other inverters may use
const BaudRate Monitor::Speeds[SpeedCount] = { { 115200 }, { 9600 }, { 19200 }, { 38400 }, { 57600 }, { 4800 } };

namespace {

constexpr uint8_t AnyUnit = 0, NoUnit = 255;	// clients use these when there is only one device
constexpr uint8_t StillWorking = 5, Busy = 6;	// Modbus exceptions

WriteState writeStateOf(Outcome outcome)
{
	return outcome == Outcome::Answered ? WriteState::Confirmed : outcome == Outcome::Refused ? WriteState::Refused
		: WriteState::Unconfirmed;
}

}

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
	guestWriteDone(WriteState::Unconfirmed, now);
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

void Monitor::allowGuests(const GuestAccess& newAccess)
{
	access = newAccess;
	const bool isSent = asker == Asker::Guest;
	if(guestState == GuestState::Waiting && !isSent && changesInverter(guestPdu[0]) && !access.mayWrite(guestFrom))
		failGuest();
}

Seat Monitor::seatGuest(const GuestRequest& guest)
{
	if(!(changesInverter(guest.pdu[0]) ? access.mayWrite(guest.from) : access.mayRead()))
		return Seat::Forbidden;
	if(state != Link::Online || guestState != GuestState::Empty || guest.length > sizeof(guestPdu))
		return Seat::Busy;
	guestUnit = guest.unit.value == AnyUnit || guest.unit.value == NoUnit ? active->unit() : guest.unit;
	guestFrom = guest.from;
	guestLength = guest.length;
	memcpy(guestPdu, guest.pdu, guest.length);
	guestState = GuestState::Waiting;
	guestRefusalCode = 0;
	return Seat::Taken;
}

void Monitor::dismissGuest()
{
	if(asker == Asker::Guest)
		asker = Asker::Nobody;	// its answer may still come, and belongs to nobody now
	guestState = GuestState::Empty;
}

bool Monitor::takes(const ControlWrite& write) const
{
	if(write.isEmpty() || !isRecognised())
		return false;
	if(!write.ofSetting())
		return active->takes(write);
	for(const Setting& setting : active->settings())
		if(&setting == write.ofSetting())
			return true;
	return false;
}

bool Monitor::requestWrite(const ControlWrite& write, Origin by)
{
	// What another program is just writing may change what this one was meant for
	if(!takes(write) || writing == WriteState::Waiting || guestWriteIsOut)
		return false;
	wantedWrite = write;
	writer = by;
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

bool Monitor::refusedAsBusy() const { return refusedWith == Busy; }

void Monitor::search(Millis now, Millis pause)
{
	active = nullptr;
	recognised = false;
	poller.end();
	extra.begin(nullptr);
	speedsTried = 0;
	speedIndex = workingSpeed;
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
	guestBudget.tick(now);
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
	guestWriteDone(writeStateOf(outcome), now);
	if(who == Asker::Guest)
		guestDone(outcome);
	if(who == Asker::Writer)
	{
		writing = writeStateOf(outcome);
		if(outcome == Outcome::Refused)
			refusedWith = client.refusal();
		if(outcome == Outcome::Refused && refusedWith == StillWorking)	// it took the write, and needs longer than the answer may take
			writing = WriteState::Unconfirmed;
		if(wantedWrite.isAboutRules() && writing == WriteState::Confirmed)
			poller.readAgain(wantedWrite.start(), wantedWrite.size());
		if(wantedWrite.ofSetting())	// the next change to the same register must not bring back the other bits it had before
			poller.readAgain(wantedWrite.start(), wantedWrite.size());
	}
	if(who != Asker::Own)	// the poller and the detector never see what was not theirs
		return;
	(outcome == Outcome::Answered ? answered : failed)++;
	// "Busy" is no verdict about the registers: it comes while the inverter is still saving something
	const bool isBusy = outcome == Outcome::Refused && (client.refusal() == StillWorking || client.refusal() == Busy);
	activity->done(request, isBusy && activity == &poller ? Outcome::Garbled : outcome, client.values());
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
			guestLength = client.answerLength();
			memcpy(guestPdu, client.answer(), guestLength);
			break;
		case Outcome::Refused:
			guestState = GuestState::Refused;
			guestRefusalCode = client.refusal();
			break;
		default:
			guestState = GuestState::Failed;
			break;
	}
}

void Monitor::noteGuestWrite(Millis now)
{
	const WrittenRange range = writtenRange(guestPdu);
	guestWriteIsOut = true;
	guestWrite = { now, guestFrom, guestPdu[0], range, WriteState::Waiting };
	guestBudget.count(now);
	if(!range.registers || guestUnit.value != active->unit().value)
		return;
	changes[changeCount++ % KeptChanges] = range;
	poller.readAgain(range.start, range.count);
	if(active->steersBattery(range.start, range.count))
		takeoverCount++;
}

void Monitor::guestWriteDone(WriteState result, Millis now)
{
	if(!guestWriteIsOut)
		return;
	guestWriteIsOut = false;
	guestWrite.result = result;
	if(result != WriteState::Unconfirmed)
		return;
	waitFrom = now;
	waitFor = LateAnswerPause;
}

bool Monitor::changedByGuest(uint32_t since, uint16_t start, uint16_t count) const
{
	if(changeCount - since > KeptChanges)
		return true;
	for(uint32_t i = since; i != changeCount; i++)
	{
		const WrittenRange& range = changes[i % KeptChanges];
		if(range.start < start + count && start < range.start + range.count)
			return true;
	}
	return false;
}

void Monitor::ask(Millis now)
{
	if(now - waitFrom < waitFor || !client.readyToAsk(now))
		return;
	if(writing == WriteState::Waiting)
	{
		asker = Asker::Writer;
		writeCount++;
		client.askFor(writer, 0);
		client.ask(wantedWrite, active->unit(), now);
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
		openAt(request.baud);
		client.askFor(Origin::Logger, 0);
		client.ask(request, now);
	}
	else if(guestWaits)
		askForGuest(now);
}

void Monitor::askForGuest(Millis now)
{
	asker = Asker::Guest;
	guestWentLast = true;
	if(changesInverter(guestPdu[0]))
		noteGuestWrite(now);
	else
		guestCount++;
	openAt(speed());
	client.askFor(Origin::Program, guestFrom);
	client.ask(guestUnit, guestPdu, guestLength, now);
}

void Monitor::openAt(BaudRate baud)
{
	if(baud.value == openBaud)
		return;
	openBaud = baud.value;
	port.open(baud);
}

// One speed is done. If the answers made sense, the speed is right and there is no need to try another. A new search
// starts with the speed that worked last. Trying all of them every time would find an inverter too late in the morning.
void Monitor::searchFinished(Millis now)
{
	for(size_t i = 0; i < Detector::MaxProfiles; i++)
		if(!chosen && detector.verdict(i) > searchVerdicts[i])
			searchVerdicts[i] = detector.verdict(i);
	heard = heard || detector.heardSomething();
	active = detector.found();
	recognised = detector.recognised();
	if(detector.understoodSomething())
	{
		workingSpeed = speedIndex;
		speedKnown = true;
	}
	else if(++speedsTried < (speedKnown ? SpeedsOnceKnown : SpeedCount))
	{
		otherSpeed = otherSpeed % (SpeedCount - 1) + 1;
		speedIndex = (workingSpeed + otherSpeed) % SpeedCount;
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
