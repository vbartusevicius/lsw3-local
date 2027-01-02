#include "state_saver.h"

#include "../modbus_client.h"

#include <stdlib.h>
#include <string.h>

namespace inverter {

namespace {

constexpr int StorageVersion = 1;

uint16_t checkOf(const char* text) { return modbusCrc(reinterpret_cast<const uint8_t*>(text), strlen(text)); }
uint16_t mixed(uint16_t mark, int32_t number) { return static_cast<uint16_t>(mark * 31u + static_cast<uint32_t>(number) + (static_cast<uint32_t>(number) >> 16)); }
uint16_t bitOf(size_t index) { return static_cast<uint16_t>(1u << index); }

}

constexpr Millis StateSaver::Pause;

const BatteryStates* StateSaver::states() const { return monitor.profile() ? monitor.profile()->batteryStates() : nullptr; }

const Setting* StateSaver::settingAt(size_t index) const { return findSetting(monitor.profile()->settings(), states()->keys()[index]); }

uint16_t StateSaver::markOf(const Kept& record) const
{
	uint16_t mark = mixed(checkOf(monitor.profile()->id()), checkOf(monitor.identity().serial));
	for(size_t i = 0; i < states()->keys().size() && i < record.count; i++)
	{
		mark = mixed(mark, checkOf(states()->keys()[i]));
		for(const State state : { State::Hold, State::TopUp })
			for(const SaverLimits& limits : { record.limits, record.next })
				mark = mixed(mark, states()->value(state, i, record.before[i], limits));
	}
	return mark;
}

bool StateSaver::isUsable() const { return !damaged && (!kept.count || (kept.count == states()->keys().size() && kept.mark == markOf(kept))); }

bool StateSaver::forget()
{
	if(!damaged && (!kept.count || !states() || !monitor.isRecognised() || isUsable()))
		return false;
	kept = {};
	wasWritten = wasSeen = 0;
	hasAttempted = damaged = false;
	ordered();
	return true;
}

void StateSaver::fail(Reason why)
{
	givesUp = reason != Reason::None || battery.settings().mode != BatteryMode::BatterySaver;
	reason = why;
}

void StateSaver::note(size_t index, int32_t value)
{
	written[index] = value;
	wasWritten = static_cast<uint16_t>(wasWritten | bitOf(index));
	wasSeen = static_cast<uint16_t>(wasSeen | bitOf(index));
}

bool StateSaver::load(int32_t (&present)[BatteryStates::Most]) const
{
	const size_t count = states()->keys().size();
	bool known = count > 0 && count <= BatteryStates::Most;
	for(size_t i = 0; known && i < count; i++)
	{
		const Setting* const setting = settingAt(i);
		uint32_t content = 0;
		known = setting && setting->load(monitor.registers(), content);
		if(known)
			present[i] = setting->value(content);
	}
	return known;
}

void StateSaver::ordered()
{
	isNew = true;
	isFresh = false;
	reason = Reason::None;
	givesUp = false;
	paused.stop();
}

void StateSaver::tick(Millis now, bool ownersTurn)
{
	setting.tick(now);
	linkWasLost = linkWasLost || monitor.link() != Link::Online;
	takeResult(now);
	condition = proceed(now, ownersTurn);
}

void StateSaver::takeResult(Millis now)
{
	if(!isChanging || !setting.isIdle())
		return;
	isChanging = false;
	const ChangeResult result = setting.result();
	if(result == ChangeResult::Done)
	{
		note(latest, attempted);
		return;
	}
	const Setting* const changed = states() ? settingAt(latest) : nullptr;
	isAdjusted = result == ChangeResult::NotShown && changed && !monitor.changedByGuest(seenChanges, changed->address, changed->registers());
	if(result == ChangeResult::Cancelled || linkWasLost)
		paused.start(now);
	else
		fail(result == ChangeResult::Refused ? Reason::SettingRefused : Reason::SettingNotSeen);
}

StateSaver::Condition StateSaver::proceed(Millis now, bool ownersTurn)
{
	const ControlSettings& settings = battery.settings();
	const bool saves = settings.enabled && settings.mode == BatteryMode::BatterySaver;
	if(!saves)
		toppingUp = chargeSeen = false;
	if(!settings.enabled)
		return Condition::Off;
	if(!states())
		return Condition::WaitingForInverter;
	if(!saves && settings.mode != BatteryMode::Monitor)
		return Condition::NotSupported;
	if(!saves && !kept.count && !damaged)
		return Condition::Monitoring;
	if(monitor.link() != Link::Online)
		return Condition::WaitingForInverter;
	if(!monitor.isRecognised())
		return Condition::NotRecognised;
	if(!isUsable())
		return saves ? Condition::Stopped : Condition::Monitoring;
	if(givesUp || (reason != Reason::None && !kept.count))
		return Condition::Stopped;
	const bool goesBack = !saves || reason != Reason::None;
	const Condition under = !goesBack ? Condition::WaitingForInverter : Condition::BringingBack;
	if(isChanging || ownersTurn || (paused.isRunning() && !paused.passed(now, Pause)))
		return under;
	paused.stop();
	if(!isFresh)	// somebody may have changed them on the inverter a moment ago
	{
		for(size_t i = 0; i < states()->keys().size(); i++)
			if(const Setting* const one = settingAt(i))
				monitor.readAgain(one->address, one->registers());
		isFresh = true;
		return under;
	}
	int32_t present[BatteryStates::Most];
	if(!load(present))
		return under;
	if(isAdjusted)	// an inverter may round or limit what it is told
		note(latest, present[latest]);
	isAdjusted = false;
	return goesBack ? bringBack(present) : save(present);
}

StateSaver::Condition StateSaver::save(const int32_t (&present)[BatteryStates::Most])
{
	const size_t count = states()->keys().size();
	if(isNew || !kept.count)
	{
		isNew = false;
		if(!keep(present))
			fail(Reason::CannotBringBack);
		return Condition::WaitingForInverter;
	}
	for(size_t i = 0; i < count; i++)
		if(!isExpected(i, present[i]))	// the latest order wins, also one given on the inverter itself
		{
			battery.yield();
			return Condition::Monitoring;
		}
	// Those of a change that is under way are finished first: only two can be told apart after a restart
	if(kept.limits == kept.next && !(kept.next == battery.settings().saverLimits()))
	{
		kept.next = battery.settings().saverLimits();
		kept.mark = markOf(kept);
		stored = false;
	}
	State state;
	if(!decide(state))
		return Condition::WaitingForInverter;
	for(size_t i = 0; i < count; i++)
	{
		const int32_t target = states()->value(state, i, kept.before[i], kept.next);
		if(present[i] == target)
		{
			note(i, target);
			continue;
		}
		if(!limitsFit())
			fail(Reason::LimitsDoNotFit);
		else if(stored && battery.writeTurn().budget().allowsAnother())
			change(i, present[i], target, WriteTurn::Cause::Logger);
		return Condition::WaitingForInverter;
	}
	if(!(kept.limits == kept.next))
	{
		kept.limits = kept.next;
		kept.mark = markOf(kept);
		stored = false;
	}
	return Condition::Active;
}

StateSaver::Condition StateSaver::bringBack(const int32_t (&present)[BatteryStates::Most])
{
	for(size_t i = kept.count; i-- > 0;)
	{
		if(present[i] == kept.before[i] || !isExpected(i, present[i]))
			continue;
		change(i, present[i], kept.before[i], WriteTurn::Cause::Owner);
		return Condition::BringingBack;
	}
	kept = {};
	wasWritten = wasSeen = 0;
	hasAttempted = false;
	return reason == Reason::None ? Condition::Monitoring : Condition::Stopped;
}

// What the owner has now. False, and nothing changed, when one of them could not be written again like that.
bool StateSaver::keep(const int32_t (&present)[BatteryStates::Most])
{
	const size_t count = states()->keys().size();
	const bool isFirst = !kept.count;
	Kept found = kept;
	uint16_t stillOurs = 0;
	for(size_t i = 0; i < count; i++)
	{
		if(!isFirst && isExpected(i, present[i]))
		{
			stillOurs = static_cast<uint16_t>(stillOurs | bitOf(i));
			continue;
		}
		char text[Setting::LongestValue + 1];
		Text out(text, sizeof(text));
		uint32_t content;
		settingAt(i)->writeNumber(present[i], out);
		if(!settingAt(i)->change(text, 0, content))
			return false;
		found.before[i] = present[i];
	}
	if(isFirst)
	{
		found.count = static_cast<uint8_t>(count);
		found.limits = found.next = battery.settings().saverLimits();
	}
	found.mark = markOf(found);
	const Kept earlier = kept;
	kept = found;
	char line[LongestLine];
	Text out(line, sizeof(line));
	writeKept(out);
	if(!out.fits())
	{
		kept = earlier;
		return false;
	}
	wasWritten = static_cast<uint16_t>(wasWritten & stillOurs);
	wasSeen = static_cast<uint16_t>(wasSeen & stillOurs);
	if(isFirst)
		hasAttempted = false;
	stored = stored && stillOurs == (1u << count) - 1;
	return true;
}

// False until the charge was read
bool StateSaver::decide(State& state)
{
	const ControlSettings& settings = battery.settings();
	const BatterySample sample = battery.sample();
	chargeSeen = chargeSeen || sample.chargeKnown;
	if(settings.chargeFloor && !chargeSeen)
		return false;
	toppingUp = settings.topUpPower > 0 && saver::shouldTopUp(toppingUp, sample.chargeKnown, sample.charge, settings)
		&& (toppingUp || hasRoomToTopUp());
	state = toppingUp ? State::TopUp : State::Hold;
	return true;
}

// Ending it needs as many writes as starting
bool StateSaver::hasRoomToTopUp() const
{
	const WriteBudget& budget = battery.writeTurn().budget();
	size_t needed = 0;
	for(size_t i = 0; i < kept.count; i++)
		needed += 2 * (states()->value(State::Hold, i, kept.before[i], kept.next) != states()->value(State::TopUp, i, kept.before[i], kept.next));
	return budget.leavesRoom() && budget.lastHour() + (needed < WriteBudget::MostPerHour ? needed : WriteBudget::MostPerHour) <= WriteBudget::MostPerHour;
}

// All of them, before the first is changed
bool StateSaver::limitsFit() const
{
	for(size_t i = 0; i < kept.count; i++)
		for(const State state : { State::Hold, State::TopUp })
		{
			char text[Setting::LongestValue + 1];
			Text out(text, sizeof(text));
			uint32_t content;
			settingAt(i)->writeNumber(states()->value(state, i, kept.before[i], kept.next), out);
			if(!settingAt(i)->change(text, 0, content))
				return false;
		}
	return true;
}

void StateSaver::change(size_t index, int32_t from, int32_t to, WriteTurn::Cause cause)
{
	char text[Setting::LongestValue + 1];
	Text out(text, sizeof(text));
	settingAt(index)->writeNumber(to, out);
	isChanging = setting.change(states()->keys()[index], text, &from, cause);
	if(!isChanging)
	{
		fail(Reason::SettingRefused);
		return;
	}
	latest = static_cast<uint8_t>(index);
	attempted = to;
	hasAttempted = true;
	linkWasLost = false;
	seenChanges = monitor.guestChanges();
	wasSeen = static_cast<uint16_t>(wasSeen & ~bitOf(index));
}

bool StateSaver::isOurs(size_t index, int32_t value, const SaverLimits& limits) const
{
	return value == states()->value(State::Hold, index, kept.before[index], limits)
		|| value == states()->value(State::TopUp, index, kept.before[index], limits);
}

bool StateSaver::isExpected(size_t index, int32_t value) const
{
	if(wasSeen & bitOf(index))
		return value == written[index];
	return value == kept.before[index] || (wasWritten & bitOf(index) && value == written[index])
		|| (hasAttempted && latest == index && value == attempted)
		|| isOurs(index, value, kept.limits) || isOurs(index, value, kept.next);
}

void StateSaver::amend(ControlReport& report) const
{
	if(!states())
		return;
	const bool waits = condition == Condition::WaitingForInverter && battery.settings().writes();
	report.condition = condition;
	report.reason = damaged || (kept.count && monitor.isRecognised() && !isUsable()) ? Reason::RecordUnusable
		: condition == Condition::Stopped || condition == Condition::BringingBack ? reason
		: condition == Condition::Off && kept.count ? Reason::StillChanged
		: waits && kept.count && !stored ? Reason::NotStored
		: waits && !battery.writeTurn().budget().allowsAnother() ? Reason::TooManyWrites : Reason::None;
	report.strategy = condition != Condition::Active ? SaverStrategy::None : toppingUp ? SaverStrategy::TopUp : SaverStrategy::Hold;
}

void StateSaver::writeKept(Text& out) const
{
	if(!kept.count)
		return;
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %u", StorageVersion, kept.mark);
	for(const SaverLimits& limits : { kept.limits, kept.next })
		out.addFormat(" %u %u %ld", limits.floor, limits.target, static_cast<long>(limits.topUpPower));
	out.addFormat(" %u", kept.count);
	for(size_t i = 0; i < kept.count; i++)
		out.addFormat(" %ld", static_cast<long>(kept.before[i]));
	endLine(out, start);
}

// The numbers are only read loosely. Writing the result again and comparing is what makes it strict.
bool StateSaver::readKept(const char* line)
{
	kept = {};
	damaged = false;
	if(!line[0])
		return true;
	damaged = true;
	char* rest;
	const auto next = [&rest] { return strtol(rest, &rest, 10); };
	Kept found = {};
	strtol(line, &rest, 10);
	found.mark = static_cast<uint16_t>(next());
	for(SaverLimits* limits : { &found.limits, &found.next })
	{
		limits->floor = static_cast<uint8_t>(next());
		limits->target = static_cast<uint8_t>(next());
		limits->topUpPower = static_cast<int32_t>(next());
	}
	const long count = next();
	if(count < 1 || count > static_cast<long>(BatteryStates::Most))
		return false;
	found.count = static_cast<uint8_t>(count);
	for(size_t i = 0; i < found.count; i++)
		found.before[i] = static_cast<int32_t>(next());
	kept = found;
	char buffer[LongestLine];
	Text again(buffer, sizeof(buffer));
	writeKept(again);
	damaged = !again.fits() || strcmp(buffer, line) != 0;
	if(damaged)
		kept = {};
	return !damaged;
}

}
