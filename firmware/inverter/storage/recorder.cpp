#include "recorder.h"

#include "snapshot.h"

namespace inverter {

void Recorder::begin()
{
	if(current == State::Off)
		current = State::Starting;	// a restart does not stop an erase, so the chip may still be busy
}

void Recorder::mount()
{
	steps.mount();
	snapshots.mount();
	const uint32_t a = steps.newestBoot(), b = snapshots.newestBoot();
	boot = (a > b ? a : b) + 1;
	stepWithoutTime = steps.startOf(steps.current());
	snapshotWithoutTime = snapshots.startOf(snapshots.current());
	timesMissing = true;
	taken = false;
	sentCount = 0;
	replaying = false;
	cursor = snapshots.begin();
	sweeping = 0;
	sweptBefore = 0;
	current = State::Working;
}

void Recorder::clear()
{
	if(current == State::Off || current == State::Starting || chip.busy())
		return;
	chip.beginEraseAll();
	current = State::Clearing;
}

void Recorder::everySecond(const Monitor& monitor, History& history, const Surroundings& around)
{
	if(current == State::Off || current == State::Failed)
		return;
	lastSecond = around.uptime;
	followConnection(around);
	busyFor = chip.busy() ? busyFor + 1 : 0;
	if(busyFor && busyFor < MostBusy)
		return;
	if(!busyFor && current != State::Working)
		mount();
	if(busyFor || steps.isBroken() || snapshots.isBroken())
	{
		current = State::Failed;
		replaying = behind = false;
		return;
	}
	steps.tick();
	snapshots.tick();
	if(chip.busy())
		return;
	addTimes(around);
	restoreHistory(history, around);
	saveSteps(history, around);
	saveSnapshot(monitor, around);
	confirm(around);
	findUndelivered(around);
}

// Nothing that is on its way can be trusted to arrive
void Recorder::sendAgain()
{
	const auto goBackTo = [this](const Place& place)
	{
		if(place.sequence < cursor.sequence || (place.sequence == cursor.sequence && place.offset < cursor.offset))
			cursor = place;
	};
	for(size_t i = 0; i < sentCount; i++)
		goBackTo(sent[i].place);
	if(replaying)
		goBackTo(replayed);
	sentCount = 0;
	replaying = false;
}

// A new connection, or an unconfirmed message
void Recorder::followConnection(const Surroundings& around)
{
	if(!connected && !around.mqttConnected)
		return;
	const bool same = connected && connections == around.mqttConnections && errors == around.mqttErrors;
	if(around.mqttConnected && same)
		return;
	if(connected && !around.mqttConnected)
		lostConnection = true;
	if(!connected || connections != around.mqttConnections)
		connectedAt = around.uptime;
	connected = around.mqttConnected;
	connections = around.mqttConnections;
	errors = around.mqttErrors;
	sendAgain();
}

void Recorder::addTimes(const Surroundings& around)
{
	if(!timesMissing || !around.time)
		return;
	const bool stepsDone = addTimes(steps, stepWithoutTime, around);
	timesMissing = !(addTimes(snapshots, snapshotWithoutTime, around) && stepsDone);
}

bool Recorder::addTimes(RecordLog& log, Place& place, const Surroundings& around)
{
	Record record;
	for(int i = 0; i < 20; i++)
	{
		if(!log.find(place, record))
			return true;
		if(record.boot == boot && !record.time)
			log.setTime(place, around.time - around.uptime + record.uptime);
		place = RecordLog::after(place, record);
	}
	return false;
}

void Recorder::restoreHistory(History& history, const Surroundings& around)
{
	if(historyRestored || !around.time)
		return;
	historyRestored = true;
	const uint32_t newestEnd = around.time - history.newestAge(around.now) / 1000;
	constexpr uint32_t StepSeconds = History::StepTime / 1000, SectorsOfADay = 5;
	// The last sectors hold more than a day
	Place place = steps.startOf(steps.current() > SectorsOfADay ? steps.current() - SectorsOfADay : 1);
	Record record;
	for(; steps.find(place, record); place = RecordLog::after(place, record))
	{
		History::Step step;
		if(record.boot == boot || !record.time || record.time > newestEnd || record.length != sizeof(step)
			|| !steps.readBody(place, record, &step))
			continue;
		savedSteps += history.restore((newestEnd - record.time + StepSeconds / 2) / StepSeconds, step);
	}
}

void Recorder::saveSteps(const History& history, const Surroundings& around)
{
	if(savedSteps < history.begin())
		savedSteps = history.begin();
	for(int i = 0; i < 4 && savedSteps < history.end(); i++, savedSteps++)
	{
		const History::Step step = history.stepAt(savedSteps);
		if(step.isEmpty())
			continue;
		const uint32_t age = history.newestAge(around.now) / 1000 + (history.end() - 1 - savedSteps) * (History::StepTime / 1000);
		const Record record = { boot, around.uptime - age, around.time ? around.time - age : 0, sizeof(step), 0, true };
		Place place;
		if(!steps.append(record, &step, place))
			return;
	}
}

void Recorder::saveSnapshot(const Monitor& monitor, const Surroundings& around)
{
	if(monitor.link() != Link::Online || !monitor.profile())
	{
		isOnline = false;
		return;
	}
	if(!isOnline)
	{
		isOnline = true;
		onlineSince = around.uptime;
	}
	const uint32_t interval = around.mqttWanted && !connected ? IntervalWithoutMqtt : Interval;
	if(around.uptime - onlineSince < Settle || (taken && !lostConnection && around.uptime - takenAt < interval))
		return;
	const size_t length = packSnapshot(*monitor.profile(), monitor.registers(), body, sizeof(body));
	const Record record = { boot, around.uptime, around.time, static_cast<uint16_t>(length), 0, !around.mqttWanted };
	Place place;
	if(length && !snapshots.append(record, body, place))
		return;
	taken = true;
	takenAt = around.uptime;
	lostConnection = false;
	// Its values were sent live, too
	if(length && around.mqttWanted && connected && sentCount < MostSent)
		sent[sentCount++] = { place, around.uptime, true };
}

bool Recorder::isSent(const Place& place) const
{
	for(size_t i = 0; i < sentCount; i++)
		if(sent[i].place == place)
			return true;
	return false;
}

void Recorder::confirm(const Surroundings& around)
{
	size_t left = 0;
	for(size_t i = 0; i < sentCount; i++)
	{
		const uint32_t age = around.uptime - sent[i].at;
		if(age >= ConfirmTime || (age && around.mqttIdle && !sent[i].live))
			snapshots.setDelivered(sent[i].place);
		else
			sent[left++] = sent[i];
	}
	sentCount = left;
}

void Recorder::findUndelivered(const Surroundings& around)
{
	if(replaying)
		return;
	Record record;
	Place place = cursor;
	for(int i = 0; i < 30; i++)
	{
		if(!snapshots.find(place, record, true))
		{
			cursor = place;
			behind = false;
			if(!sentCount)
				sweep();
			return;
		}
		const Place next = RecordLog::after(place, record);
		if(record.delivered || isSent(place))
		{
			cursor = place = next;
			continue;
		}
		behind = true;
		// Live values first; and the time may be known soon, which is better than none. One seat stays free for a live one.
		if(!connected || around.uptime - connectedAt < 10 || (!around.time && around.uptime < 180) || sentCount + 1 >= MostSent)
			return;
		// Read twice before it is given up
		const bool good = snapshots.readBody(place, record, body) || snapshots.readBody(place, record, body);
		const Profile* profile = good ? unpackSnapshot(body, record.length, registers) : nullptr;
		cursor = next;
		if(!profile)	// damaged, or of a model this firmware does not know
		{
			snapshots.setDelivered(place);
			place = next;
			continue;
		}
		if(profile != replayedProfile)
			details.begin(profile);
		replayedProfile = profile;
		details.observe(registers);
		replayed = place;
		replayedRecord = record;
		message = 0;
		replaying = true;
		return;
	}
}

// Marks whole sectors, so that a start does not have to look at every record. A few at a time.
void Recorder::sweep()
{
	if(sweptBefore == snapshots.current())
		return;
	if(sweeping < snapshots.begin().sequence)
		sweeping = snapshots.begin().sequence;
	for(int i = 0; i < 4 && sweeping < snapshots.current(); i++, sweeping++)
	{
		if(!snapshots.allDelivered(sweeping))
			return;
		snapshots.setFinished(sweeping);
	}
	if(sweeping >= snapshots.current())
		sweptBefore = snapshots.current();
}

bool Recorder::nextMessage(const Surroundings& around, Text& topic, Text& text)
{
	if(current != State::Working || !replaying || !connected)
		return false;
	const Record& record = replayedRecord;
	PastState past = { replayedProfile, &registers, &details, record.time, false, 0 };
	if(record.boot == boot)
	{
		past.ageKnown = true;
		past.age = around.uptime - record.uptime;
		if(!past.time && around.time)
			past.time = around.time - past.age;
	}
	else if(record.time && around.time >= record.time)
	{
		past.ageKnown = true;
		past.age = around.time - record.time;
	}
	if(!writePast(past, message, text) || !text.fits())
	{
		messageSent();
		return false;	// an empty one: the next comes with the next call
	}
	topic.add("inverter/history");
	if(message)
		topic.addFormat("/%u", static_cast<unsigned>(message - 1));
	return true;
}

void Recorder::messageSent()
{
	if(!replaying || ++message < 1 + (details.count() + DetailsPerMessage - 1) / DetailsPerMessage)
		return;
	replaying = false;
	if(sentCount < MostSent)
		sent[sentCount++] = { replayed, lastSecond, false };
}

}
