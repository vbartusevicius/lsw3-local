#include "state_saver.h"

#include "../modbus_client.h"
#include "../sections.h"
#include "control_commands.h"

#include <stdlib.h>
#include <string.h>

namespace inverter {

namespace {

constexpr int StorageVersion = 1;

uint16_t checkOf(const char* text) { return modbusCrc(reinterpret_cast<const uint8_t*>(text), strlen(text)); }
uint16_t mixed(uint16_t mark, int32_t number) { return static_cast<uint16_t>(mark * 31u + static_cast<uint32_t>(number) + (static_cast<uint32_t>(number) >> 16)); }
bool isBetween(int32_t value, int32_t one, int32_t other) { return (one <= value && value <= other) || (other <= value && value <= one); }
uint16_t bitOf(size_t index) { return static_cast<uint16_t>(1u << index); }

}

constexpr Millis StateSaver::Pause, StateSaver::Doubt, StateSaver::LowFor;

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
	if(reason == Reason::ChangedMeanwhile)
	{
		// At once, because after a restart one that is just what battery saver sets would look like its own. Unless they moved on since the question
		int32_t present[BatteryStates::Most];
		if(states() && isUsable() && load(present) && !memcmp(present, seen, kept.count * sizeof(seen[0])))
			keep(present);
		isUnwatched = false;
		ordered(false);
		return true;
	}
	if(!damaged && (!kept.count || !states() || !monitor.isRecognised() || isUsable()))
		return false;
	kept = {};
	wasWritten = wasSeen = 0;
	hasAttempted = damaged = isUnwatched = false;
	limited = 0;
	ordered(false);
	return true;
}

void StateSaver::fail(Reason why)
{
	if(battery.settings().mode == BatteryMode::BatterySaver)	// or the owner has turned it off meanwhile, and all is brought back anyway
		reason = why;
}

void StateSaver::claim(size_t index, int32_t value)
{
	written[index] = value;
	wasWritten = static_cast<uint16_t>(wasWritten | bitOf(index));
	wasSeen = static_cast<uint16_t>(wasSeen & ~bitOf(index));
}

void StateSaver::confirm(size_t index, int32_t value)
{
	claim(index, value);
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

void StateSaver::ordered(bool wantsAllBack)
{
	takesAll = wantsAllBack && (takesAll || reason == Reason::ChangedMeanwhile);
	isNew = true;
	isFresh = false;
	reason = Reason::None;
	givesUp = false;
	theirs = failed = 0;
	tries = 0;
	paused.stop();
	looked.stop();
}

void StateSaver::tick(Millis now, bool ownersTurn)
{
	setting.tick(now);
	judge(now);
	linkWasLost = linkWasLost || monitor.link() != Link::Online;
	takeResult(now);
	condition = proceed(now, ownersTurn);
}

void StateSaver::judge(Millis now)
{
	int32_t present[BatteryStates::Most];
	bool suits = false;
	const bool isKnown = states() && monitor.isRecognised() && load(present) && states()->judge(monitor.registers(), suits);
	if(isKnown)
	{
		unknown.stop();
		isPossible = suits && battery.sample().chargeKnown;
	}
	else if(!unknown.isRunning())
		unknown.start(now);
	else if(unknown.passed(now, Doubt))	// until then it may only be read again
		isPossible = false;
}

void StateSaver::takeResult(Millis now)
{
	if(!isChanging || !setting.isIdle())
		return;
	isChanging = false;
	const ChangeResult result = setting.result();
	if(result == ChangeResult::Done)
	{
		limited = static_cast<uint16_t>(limited & ~bitOf(latest));
		if(setting.isConfirmed())
			confirm(latest, attempted);
		else
			claim(latest, attempted);
		return;
	}
	if(result != ChangeResult::Cancelled)	// or nothing was written, and what it showed before is still what counts
		wasSeen = static_cast<uint16_t>(wasSeen & ~bitOf(latest));
	const Setting* const changed = states() ? settingAt(latest) : nullptr;
	isAdjusted = (result == ChangeResult::NotShown || result == ChangeResult::NoAnswer) && changed
		&& !monitor.changedByGuest(seenChanges, changed->address, changed->registers());
	wasConfirmed = result == ChangeResult::NotShown;
	const Reason why = result == ChangeResult::Refused ? Reason::SettingRefused : Reason::SettingNotSeen;
	if(result != ChangeResult::Cancelled && linkWasLost && isBringingBack)	// an inverter that is gone after each write
		limited = static_cast<uint16_t>(limited | bitOf(latest));
	if(result == ChangeResult::Cancelled || linkWasLost)
		paused.start(now);
	else if(isBringingBack)
		notBroughtBack(why);
	else
		fail(why);
}

void StateSaver::notBroughtBack(Reason why)
{
	failed = static_cast<uint16_t>(failed | bitOf(latest));
	failure = why;
}

StateSaver::Condition StateSaver::proceed(Millis now, bool ownersTurn)
{
	const ControlSettings& settings = battery.settings();
	const bool saves = settings.enabled && settings.mode == BatteryMode::BatterySaver && (!states() || offersStates(*monitor.profile(), settings));
	if(!saves)
	{
		toppingUp = chargeSeen = hasDecided = false;
		low.stop();
	}
	if(!settings.enabled)
	{
		isUnwatched = kept.count > 0;
		takesAll = false;
		return Condition::Off;
	}
	const bool isAsleep = !states() || monitor.link() != Link::Online;
	if(isAsleep)
		looked.stop();	// nothing was seen meanwhile
	if(isAsleep && (saves || (!kept.count && !damaged)))
		return states() && !saves ? Condition::Monitoring : Condition::WaitingForInverter;
	if(isAsleep)
		return Condition::BringingBack;
	if(!saves && settings.mode != BatteryMode::Monitor && !kept.count && !damaged)
		return Condition::NotSupported;
	if(!saves && !kept.count && !damaged)
		return Condition::Monitoring;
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
	// An inverter may round or limit what it is told. Without its answer, a value beyond both may also be somebody else's
	if(isAdjusted && (wasConfirmed || isBetween(present[latest], replaced, attempted)))
		claim(latest, present[latest]);
	isAdjusted = false;
	// Also when nobody waited for the result
	if(hasAttempted && present[latest] == attempted && !(wasSeen & bitOf(latest) && written[latest] == attempted))
		claim(latest, attempted);
	const uint16_t odd = doubts(present);
	if(takesAll)
	{
		if(!isCertain(present, odd, now))
			return under;
		for(size_t i = 0; i < kept.count; i++)
			confirm(i, present[i]);
		takesAll = isUnwatched = false;
	}
	else if(isUnwatched && odd)
	{
		if(!isCertain(present, odd, now))
			return under;
		reason = Reason::ChangedMeanwhile;
		givesUp = true;
		return Condition::Stopped;
	}
	isUnwatched = false;
	return goesBack ? bringBack(present, now) : save(present, now);
}

uint16_t StateSaver::doubts(const int32_t (&present)[BatteryStates::Most])
{
	const uint16_t odd = static_cast<uint16_t>(unexpected(present) & ~theirs);
	if(odd != doubted)
		looked.stop();
	doubted = odd;
	return odd;
}

bool StateSaver::isCertain(const int32_t (&present)[BatteryStates::Most], uint16_t moving, Millis now)
{
	const size_t count = states()->keys().size();
	bool isSame = looked.isRunning();
	for(size_t i = 0; i < count; i++)
	{
		isSame = isSame && (seen[i] == present[i] || (moving | theirs) & bitOf(i));
		seen[i] = present[i];
	}
	if(!isSame)
	{
		looked.start(now);
		isLastLook = false;
	}
	if(!looked.passed(now, Doubt))
		return false;
	if(!isLastLook)
	{
		isLastLook = true;
		isFresh = false;
		return false;
	}
	looked.stop();
	return true;
}

uint16_t StateSaver::unexpected(const int32_t (&present)[BatteryStates::Most]) const
{
	uint16_t found = 0;
	for(size_t i = 0; i < kept.count; i++)
		if(!isExpected(i, present[i]))
			found = static_cast<uint16_t>(found | bitOf(i));
	return found;
}

// First what stops charging from the grid, then the levels, and last what starts it. `stuck` are those that may not be what they should:
// while charging cannot be stopped no level is raised, and while a level cannot be changed no charging is started.
size_t StateSaver::nextOf(const int32_t (&present)[BatteryStates::Most], const int32_t (&wanted)[BatteryStates::Most], uint16_t skipped, uint16_t stuck) const
{
	enum Step { Stops, Levels, Starts, None };
	Step first = None;
	size_t next = kept.count;
	bool mayCharge = false, isHigh = false;
	for(size_t i = 0; i < kept.count; i++)
	{
		const int32_t hold = states()->value(State::Hold, i, kept.before[i], kept.next);
		const bool isSource = i < states()->sources(), holds = wanted[i] == hold;
		const bool isLevel = !isSource && hold != states()->value(State::TopUp, i, kept.before[i], kept.next);
		if(stuck & bitOf(i))
		{
			mayCharge = mayCharge || isSource;
			isHigh = isHigh || isLevel;
		}
		if(present[i] == wanted[i] || skipped & bitOf(i) || (isLevel && mayCharge && wanted[i] > present[i]))
			continue;
		const Step step = !isSource ? Levels : holds ? Stops : Starts;
		if(step < first)
		{
			first = step;
			next = i;
		}
	}
	return first == Starts && isHigh ? kept.count : next;
}

StateSaver::Condition StateSaver::save(const int32_t (&present)[BatteryStates::Most], Millis now)
{
	const size_t count = states()->keys().size();
	const uint16_t odd = doubts(present);
	if((odd || !kept.count) && !isCertain(present, isNew ? 0 : odd, now))	// what the owner has there now must be one value
		return Condition::WaitingForInverter;
	if(isNew || !kept.count)
	{
		isNew = false;
		if(!keep(present))
			fail(Reason::CannotBringBack);
		return Condition::WaitingForInverter;
	}
	if(odd)	// the latest order wins, also one given on the inverter itself
	{
		theirs = odd;
		battery.yield();
		return Condition::Monitoring;
	}
	// Those of a change that is under way are finished first: only two can be told apart after a restart
	if(kept.limits == kept.next && !(kept.next == battery.settings().saverLimits()))
	{
		Kept found = kept;
		found.limits = found.next = battery.settings().saverLimits();
		const bool fitsLater = fits(found);
		found.limits = kept.limits;
		if(!fitsLater || !fits(found))
		{
			fail(Reason::LimitsDoNotFit);
			return Condition::WaitingForInverter;
		}
		kept = found;
		kept.mark = markOf(kept);
		stored = false;
	}
	State state;
	if(!decide(state, now))
		return Condition::WaitingForInverter;
	int32_t wanted[BatteryStates::Most];
	for(size_t i = 0; i < count; i++)
		wanted[i] = states()->value(state, i, kept.before[i], kept.next);
	const size_t next = nextOf(present, wanted, 0, 0);
	if(next < count)
	{
		looked.stop();
		const bool ends = endings && state == State::Hold && present[next] == states()->value(State::TopUp, next, kept.before[next], kept.next);
		const bool isInLimit = battery.writeTurn().budget().allowsAnother();
		if(!limitsFit())
			fail(Reason::LimitsDoNotFit);
		else if(stored && (isInLimit || ends))
		{
			if(!isInLimit)
				endings--;
			change(next, present[next], wanted[next], isInLimit ? WriteTurn::Cause::Logger : WriteTurn::Cause::Ending, false);
		}
		return Condition::WaitingForInverter;
	}
	if(!(kept.limits == kept.next))
	{
		kept.limits = kept.next;
		kept.mark = markOf(kept);
		stored = false;
	}
	if(wasSeen != (1u << count) - 1 && isCertain(present, 0, now))
		for(size_t i = 0; i < count; i++)
			confirm(i, present[i]);
	return Condition::Active;
}

StateSaver::Condition StateSaver::bringBack(const int32_t (&present)[BatteryStates::Most], Millis now)
{
	if(isUntouched)	// nothing to look at. A record that could not be stored gets another try that way
	{
		kept = {};
		isUntouched = false;
		return reason == Reason::None ? Condition::Monitoring : Condition::Stopped;
	}
	const uint16_t odd = doubts(present);
	const uint16_t waiting = battery.writeTurn().budget().allowsAnother() ? 0 : limited;
	const uint16_t stuck = static_cast<uint16_t>(odd | failed | waiting);
	const size_t next = nextOf(present, kept.before, static_cast<uint16_t>(theirs | stuck), stuck);
	if(next < kept.count)
	{
		looked.stop();
		change(next, present[next], kept.before[next], limited & bitOf(next) ? WriteTurn::Cause::Logger : WriteTurn::Cause::Owner, true);
		return Condition::BringingBack;
	}
	if(!failed && nextOf(present, kept.before, static_cast<uint16_t>(theirs | odd), odd) < kept.count)	// until the limit has room
		return Condition::BringingBack;
	if(failed && !odd)
	{
		const uint16_t again = failed;
		failed = 0;
		paused.start(now);
		if(++tries < MostTries)
			return Condition::BringingBack;
		givesUp = true;
		limited = static_cast<uint16_t>(limited | again);
		reason = failure;
		return Condition::Stopped;
	}
	if(!isCertain(present, odd, now))	// also when all is back: the record is the only one
		return Condition::BringingBack;
	if(odd)
	{
		theirs = static_cast<uint16_t>(theirs | odd);
		return Condition::BringingBack;
	}
	limited = 0;
	kept = {};
	wasWritten = wasSeen = 0;
	hasAttempted = false;
	return reason == Reason::None ? Condition::Monitoring : Condition::Stopped;
}

bool StateSaver::fits(Kept record)
{
	record.mark = UINT16_MAX;	// the longest
	char line[LongestLine];
	Text out(line, sizeof(line));
	writeLine(record, out);
	return out.fits();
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
	if(!fits(found))
		return false;
	kept = found;
	kept.mark = markOf(kept);
	wasWritten = static_cast<uint16_t>(wasWritten & stillOurs);
	wasSeen = static_cast<uint16_t>(wasSeen & stillOurs);
	if(isFirst)
	{
		hasAttempted = false;
		isUntouched = true;
	}
	stored = stored && stillOurs == (1u << count) - 1;
	return true;
}

// False until that is known
bool StateSaver::decide(State& state, Millis now)
{
	const ControlSettings& settings = battery.settings();
	const BatterySample sample = battery.sample();
	chargeSeen = chargeSeen || sample.chargeKnown;
	if(settings.chargeFloor && !chargeSeen)
		return false;
	bool suits = true;
	const bool isKnown = states()->judge(monitor.registers(), suits);	// otherwise it would not end by itself
	const bool isWanted = suits && (isKnown || toppingUp) && (settings.topUpPower > 0 || !states()->limitsPower()) && saver::shouldTopUp(toppingUp, sample.chargeKnown, sample.charge, settings);
	if(!isWanted)
		low.stop();
	else if(!low.isRunning())
		low.start(now);
	const bool isLow = isWanted && low.passed(now, LowFor);
	if(isWanted && !isLow && !toppingUp && !hasDecided)	// not first to the one and a minute later to the other
		return false;
	hasDecided = true;
	if(isLow && !toppingUp && hasRoomToTopUp())
	{
		toppingUp = true;
		endings = kept.count;
	}
	toppingUp = toppingUp && isWanted;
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

void StateSaver::change(size_t index, int32_t from, int32_t to, WriteTurn::Cause cause, bool bringsBack)
{
	char text[Setting::LongestValue + 1];
	Text out(text, sizeof(text));
	settingAt(index)->writeNumber(to, out);
	latest = static_cast<uint8_t>(index);
	isBringingBack = bringsBack;
	isChanging = setting.change(states()->keys()[index], text, &from, cause);
	if(!isChanging)
	{
		if(isBringingBack)
			notBroughtBack(Reason::SettingRefused);
		else
			fail(Reason::SettingRefused);
		return;
	}
	replaced = from;
	attempted = to;
	hasAttempted = true;
	isUntouched = false;
	linkWasLost = false;
	seenChanges = monitor.guestChanges();
}

bool StateSaver::isOurs(size_t index, int32_t value, const SaverLimits& limits) const
{
	return value == states()->value(State::Hold, index, kept.before[index], limits)
		|| value == states()->value(State::TopUp, index, kept.before[index], limits);
}

bool StateSaver::isExpected(size_t index, int32_t value) const
{
	if(hasAttempted && latest == index && value == attempted)
		return true;
	if(wasSeen & bitOf(index))
		return value == written[index];
	return value == kept.before[index] || (wasWritten & bitOf(index) && value == written[index])
		|| isOurs(index, value, kept.limits) || isOurs(index, value, kept.next);
}

void StateSaver::amend(ControlReport& report) const
{
	using Experiment = ControlReport::Experiment;
	if(!states() && (monitor.profile() || (!kept.count && !damaged)))
		return;
	report.withoutWindow = true;
	report.hasRecord = kept.count || damaged;
	if(states() && !states()->isTried())
		report.experiment = offersStates(*monitor.profile(), battery.settings()) ? Experiment::On : isPossible || report.hasRecord ? Experiment::Offered : Experiment::None;
	const bool waits = (condition == Condition::WaitingForInverter && battery.settings().writes()) || (condition == Condition::BringingBack && limited);
	report.condition = condition;
	report.reason = damaged || (kept.count && monitor.isRecognised() && !isUsable()) ? Reason::RecordUnusable
		: condition == Condition::Stopped || (condition == Condition::BringingBack && !limited) ? reason
		: condition == Condition::Off && kept.count ? Reason::StillChanged
		: waits && kept.count && !stored ? Reason::NotStored
		: waits && !battery.writeTurn().budget().allowsAnother() ? Reason::TooManyWrites : Reason::None;
	report.strategy = condition != Condition::Active ? SaverStrategy::None : toppingUp ? SaverStrategy::TopUp : SaverStrategy::Hold;
}

static void writeReadable(const char* key, const Setting& setting, int32_t value, Text& out)
{
	out.addFormat(",\"%s\":\"", key);
	if(setting.kind == Setting::Kind::Days)
		out.add(weekdays(static_cast<uint8_t>(value)).text);
	else
		setting.writeNumber(value, out);
	if(setting.kind == Setting::Kind::Number)
		out.addFormat(" %s", setting.unit);
	out.add("\"");
}

bool StateSaver::writePlan(size_t index, const char* separator, Text& out) const
{
	if(!states() || !monitor.isRecognised() || index >= states()->keys().size())
		return false;
	const Setting& setting = *settingAt(index);
	const bool isKept = kept.count && isUsable();
	const SaverLimits limits = battery.settings().saverLimits();
	uint32_t content = 0;
	const bool isKnown = setting.load(monitor.registers(), content);
	out.addFormat("%s{\"name\":\"%s\"", separator, setting.name);
	if(isKnown)
		writeReadable("now", setting, setting.value(content), out);
	if(isKept)
		writeReadable("had", setting, kept.before[index], out);
	if(isKnown || isKept)
	{
		const int32_t before = isKept ? kept.before[index] : setting.value(content);
		writeReadable("hold", setting, states()->value(State::Hold, index, before, limits), out);
		writeReadable("topup", setting, states()->value(State::TopUp, index, before, limits), out);
	}
	out.add("}");
	return true;
}

void StateSaver::writeKept(Text& out) const
{
	if(kept.count)
		writeLine(kept, out);
}

void StateSaver::writeLine(const Kept& record, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %u", StorageVersion, record.mark);
	for(const SaverLimits& limits : { record.limits, record.next })
		out.addFormat(" %u %u %ld", limits.floor, limits.target, static_cast<long>(limits.topUpPower));
	out.addFormat(" %u", record.count);
	for(size_t i = 0; i < record.count; i++)
		out.addFormat(" %ld", static_cast<long>(record.before[i]));
	endLine(out, start);
}

// The numbers are only read loosely. Writing the result again and comparing is what makes it strict.
bool StateSaver::readKept(const char* line)
{
	kept = {};
	damaged = isUnwatched = isUntouched = false;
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
	isUnwatched = !damaged;
	return !damaged;
}

}
