#include "setting_control.h"

namespace inverter {

namespace {

int32_t read32(const uint16_t* values) { return static_cast<int32_t>(static_cast<uint32_t>(values[0]) << 16 | values[1]); }
ClockTime timeOf(uint16_t value) { return { static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 0xFF) }; }
DayOfYear dayOf(uint16_t value) { return { static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value & 0xFF) }; }

bool areZero(const uint16_t* values, size_t count)
{
	bool zero = true;
	for(size_t i = 0; i < count; i++)
		zero = zero && !values[i];
	return zero;
}

}

const char* resultName(ChangeResult result)
{
	switch(result)
	{
		case ChangeResult::None: break;
		case ChangeResult::Waiting: return "waiting";
		case ChangeResult::Done: return "done";
		case ChangeResult::Refused: return "refused";
		case ChangeResult::NoAnswer: return "no_answer";
		case ChangeResult::Cancelled: return "cancelled";
		case ChangeResult::TooManyWrites: return "too_many_writes";
		case ChangeResult::NotShown: return "not_shown";
	}
	return nullptr;
}

bool SettingControl::current(const ControlWrite& like, uint16_t (&values)[ControlWrite::MaxRegisters]) const
{
	bool known = !like.isEmpty();
	for(size_t i = 0; i < like.size(); i++)
		known = known && monitor.registers().get(holding(static_cast<uint16_t>(like.start() + i)), values[i]);
	return known;
}

bool SettingControl::latest(const ControlWrite& like, uint16_t (&values)[ControlWrite::MaxRegisters]) const
{
	if(!current(like, values))
		return false;
	for(size_t i = 0; i < like.size() && phase == Phase::Settling && !isOvertaken(); i++)
		values[i] = wanted.value(i);
	return true;
}

bool SettingControl::isOvertaken() const { return monitor.changedByGuest(seenChanges, wanted.start(), wanted.size()); }

bool SettingControl::isThere() const
{
	uint16_t values[ControlWrite::MaxRegisters];
	bool same = current(wanted, values);
	for(size_t i = 0; i < wanted.kept(); i++)
		same = same && values[i] == wanted.value(i);
	return same;
}

bool SettingControl::isUnchanged() const
{
	uint16_t values[ControlWrite::MaxRegisters];
	bool same = current(wanted, values);
	for(size_t i = 0; i < wanted.kept(); i++)
		same = same && values[i] == before[i];
	return same;
}

bool SettingControl::isAllowed() const
{
	uint16_t values[ControlWrite::MaxRegisters];
	return battery.settings().enabled && monitor.takesWrites() && current(wanted, values);
}

bool SettingControl::request(const ControlWrite& order)
{
	uint16_t now[ControlWrite::MaxRegisters];
	if(!battery.settings().enabled || !monitor.takesWrites() || !latest(order, now))
		return false;
	if(phase != Phase::Idle && phase != Phase::Settling)
		return order == wanted;
	// A rule that is there, but could not be saved, is not done
	// After another program's write the registers may show for a while what was there before, so they are not trusted
	bool same = !unsure && !monitor.changedByGuest(seenChanges, order.start(), order.size()) && (!order.hasResult() || now[order.kept()] == 0);
	for(size_t i = 0; i < order.size(); i++)
	{
		same = same && (i >= order.kept() || now[i] == order.value(i));
		before[i] = now[i];
	}
	if(same)
	{
		last = ChangeResult::Done;
		return true;
	}
	wanted = order;
	seenChanges = monitor.guestChanges();
	retried = false;
	last = ChangeResult::Waiting;
	phase = Phase::Queued;
	return true;
}

void SettingControl::finish(ChangeResult result)
{
	// Refused or done is certain. After anything else the registers have to be read again first.
	if(result == ChangeResult::Done || result == ChangeResult::Refused)
		unsure = false;
	else if(result == ChangeResult::NoAnswer || result == ChangeResult::NotShown || phase == Phase::Checking)
		unsure = true;
	last = result;
	phase = Phase::Idle;
	turn.giveBack(us);
}

void SettingControl::cancel()
{
	retried = true;		// whatever happens now, it is not tried again
	if(phase == Phase::Queued || phase == Phase::Checking || (phase == Phase::Sent && turn.withdraw(us)))
		finish(ChangeResult::Cancelled);
}

void SettingControl::tick(Millis now)
{
	turn.tick(now);
	if(!battery.settings().enabled)
		cancel();
	// The later order wins. One that is sent already is looked at when it is finished.
	if((phase == Phase::Queued || phase == Phase::Checking) && isOvertaken())
		finish(ChangeResult::Cancelled);
	if(phase == Phase::Settling && isOvertaken())
		finish(us == WriteTurn::Writer::Schedule ? ChangeResult::NotShown : ChangeResult::Done);
	switch(phase)
	{
		case Phase::Idle: unsure = unsure && !since.passed(now, ReadAgain); break;
		case Phase::Queued: queued(now); break;
		case Phase::Sent: sent(now); break;
		case Phase::Settling: settling(now); break;
		case Phase::Checking: checking(now); break;
	}
}

void SettingControl::queued(Millis now)
{
	if(!isAllowed())
		finish(ChangeResult::Cancelled);
	else if(!turn.budget().leavesRoom())
		finish(ChangeResult::TooManyWrites);
	else if(turn.submit(us, wanted, now))
		phase = Phase::Sent;
}

void SettingControl::sent(Millis now)
{
	WriteState result;
	if(!turn.finished(us, result))
		return;
	if(us != WriteTurn::Writer::StorageMode)
		turn.giveBack(us);
	since.start(now);
	wasOffline = false;
	if(result == WriteState::Confirmed)
	{
		if(us != WriteTurn::Writer::Schedule)	// a schedule is only done once it is shown
			last = ChangeResult::Done;
		phase = Phase::Settling;
	}
	else if(result == WriteState::Refused)
		finish(ChangeResult::Refused);
	else if(retried)
		finish(ChangeResult::NoAnswer);
	else
		phase = Phase::Checking;
}

// Keeps the turn, so that no battery window is written for a setting that is gone
void SettingControl::settling(Millis now)
{
	const bool isOver = monitor.link() != Link::Online || since.passed(now, ReadAgain);
	ChangeResult result = ChangeResult::Done;
	if(wanted.hasResult() ? saved(result) : isThere())
		finish(result);
	else if(isOver)		// the inverter took it, but the registers do not show it, perhaps only not yet
		finish(us == WriteTurn::Writer::Schedule ? ChangeResult::NotShown : ChangeResult::Done);
}

// The result was read together with the rule, so it is a new one when the rule is
bool SettingControl::saved(ChangeResult& result) const
{
	constexpr uint16_t Saved = 0, Saving = 1;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!isThere() || !current(wanted, values) || values[wanted.kept()] == Saving)
		return false;
	result = values[wanted.kept()] == Saved ? ChangeResult::Done : ChangeResult::Refused;
	return true;
}

void SettingControl::checking(Millis now)
{
	uint16_t values[ControlWrite::MaxRegisters];
	const bool known = current(wanted, values);
	wasOffline = wasOffline || monitor.link() != Link::Online;	// which clears the registers
	if(isThere() && wanted.hasResult())
	{
		since.start(now);
		phase = Phase::Settling;
	}
	else if(isThere())
		finish(ChangeResult::Done);
	else if(since.passed(now, GiveUp) || (known && !isUnchanged()))	// or somebody else changed it
		finish(ChangeResult::NoAnswer);
	else if(known && (wasOffline || since.passed(now, ReadAgain)))
	{
		retried = true;
		phase = Phase::Queued;
	}
}

bool StorageModeControl::request(StorageMode mode)
{
	ControlWrite order, like;
	if(mode == StorageMode::PeakShaving)
	{
		PeakShaving limits = { PeakShaving::LeastWatts, PeakShaving::LeastWatts };
		uint16_t values[ControlWrite::MaxRegisters];
		if(!ControlWrite::peakShaving(limits, like) || !current(like, values))
			return false;
		limits = { read32(values), read32(values + 2) };
		if(!limits.isValid())
			return false;
	}
	return ControlWrite::storageMode(mode, order) && SettingControl::request(order);
}

bool ScheduleControl::stored(PeakShaving& limits) const
{
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!monitor.takesWrites() || !ControlWrite::peakShaving({ PeakShaving::LeastWatts, PeakShaving::LeastWatts }, like) || !current(like, values))
		return false;
	limits = { read32(values), read32(values + 2) };
	return limits.buy >= 0 && limits.sell >= 0;
}

bool ScheduleControl::stored(TimingRule& rule) const
{
	const TimingRule::Part any = { false, { 0, 0 }, { 0, 0 }, 0 };
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!monitor.takesWrites() || !ControlWrite::timingRule({ 0, any, any }, like) || !current(like, values) || values[0] >= TimingRule::Slots
		|| values[1] > 3 || !areZero(values + 10, 4))
		return false;
	rule.slot = static_cast<uint8_t>(values[0]);
	rule.charge = { (values[1] & 1) != 0, timeOf(values[2]), timeOf(values[3]), read32(values + 6) };
	rule.discharge = { (values[1] & 2) != 0, timeOf(values[4]), timeOf(values[5]), read32(values + 8) };
	return true;
}

bool ScheduleControl::stored(TimeOfUseRule& rule) const
{
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!monitor.takesWrites() || !ControlWrite::timeOfUseRule({ 0, false, { 0, 0 }, { 0, 0 }, 100, TimingRule::LeastWatts, { 1, 1 }, { 1, 1 }, 1 }, like)
		|| !current(like, values) || values[0] >= TimeOfUseRule::Slots || values[1] > 1 || values[4] > 100 || values[9] > TimeOfUseRule::EveryDay
		|| !areZero(values + 10, 5))
		return false;
	rule.slot = static_cast<uint8_t>(values[0]);
	rule.on = values[1] != 0;
	rule.from = timeOf(values[2]);
	rule.to = timeOf(values[3]);
	rule.target = static_cast<uint8_t>(values[4]);
	rule.watts = read32(values + 5);
	rule.first = dayOf(values[7]);
	rule.last = dayOf(values[8]);
	rule.weekdays = static_cast<uint8_t>(values[9]);
	return true;
}

bool ScheduleControl::change(const PeakShaving& limits)
{
	ControlWrite order;
	PeakShaving before;
	return stored(before) && ask(ControlWrite::peakShaving(limits, order), order);
}

bool ScheduleControl::change(const TimingRule& rule)
{
	ControlWrite order;
	TimingRule before;
	return stored(before) && before.slot == rule.slot && ask(ControlWrite::timingRule(rule, order), order);
}

bool ScheduleControl::change(const TimeOfUseRule& rule)
{
	ControlWrite order;
	TimeOfUseRule before;
	return stored(before) && before.slot == rule.slot && ask(ControlWrite::timeOfUseRule(rule, order), order);
}

bool ScheduleControl::showTiming(uint8_t slot)
{
	ControlWrite order;
	return ask(ControlWrite::timingSlot(slot, order), order);
}

bool ScheduleControl::showTimeOfUse(uint8_t slot)
{
	ControlWrite order;
	return ask(ControlWrite::timeOfUseSlot(slot, order), order);
}

bool ExportLimitControl::stored(bool& enabled, int32_t& watts) const
{
	ControlWrite like;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!monitor.takesWrites() || !ControlWrite::exportLimit(true, 0, like) || !latest(like, values) || values[0] > 1)
		return false;
	enabled = values[0] != 0;
	watts = values[1] * ControlWrite::ExportLimitStep;
	return true;
}

bool ExportLimitControl::limit(int32_t watts)
{
	ControlWrite order;
	bool enabled;
	int32_t before;
	return stored(enabled, before) && ControlWrite::exportLimit(true, watts, order) && request(order);
}

bool ExportLimitControl::turn(bool on)
{
	ControlWrite order;
	bool enabled;
	int32_t watts;
	return stored(enabled, watts) && (!on || enabled || watts) && ControlWrite::exportLimit(on, watts, order) && request(order);
}

}
