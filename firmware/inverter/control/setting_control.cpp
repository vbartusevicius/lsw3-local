#include "setting_control.h"

#include <string.h>

namespace inverter {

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
	return battery.settings().enabled && monitor.takes(wanted) && current(wanted, values);
}

bool SettingControl::request(const ControlWrite& order, WriteTurn::Cause cause, Origin by)
{
	uint16_t now[ControlWrite::MaxRegisters];
	if(!battery.settings().enabled || !monitor.takes(order) || !latest(order, now))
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
	wasConfirmed = false;
	if(same)
	{
		last = ChangeResult::Done;
		return true;
	}
	repeated = order == wanted && us != WriteTurn::Writer::Saver;	// which limits itself, and must be able to end what it began
	wantedBy = cause;
	orderedFrom = by;
	wanted = order;
	seenChanges = monitor.guestChanges();
	retried = false;
	refusals = 0;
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
	if(phase == Phase::Queued || phase == Phase::Checking || phase == Phase::Refused || (phase == Phase::Sent && turn.withdraw(us)))
		finish(ChangeResult::Cancelled);
}

void SettingControl::tick(Millis now)
{
	turn.tick(now);
	if(!battery.settings().enabled)
		cancel();
	// The later order wins. One that is sent already is looked at when it is finished.
	if((phase == Phase::Queued || phase == Phase::Checking || phase == Phase::Refused) && isOvertaken())
		finish(ChangeResult::Cancelled);
	if(phase == Phase::Settling && isOvertaken())
		finish(hasToShow() ? ChangeResult::NotShown : ChangeResult::Done);
	switch(phase)
	{
		case Phase::Idle: unsure = unsure && !since.passed(now, ReadAgain); break;
		case Phase::Queued: queued(now); break;
		case Phase::Sent: sent(now); break;
		case Phase::Settling: settling(now); break;
		case Phase::Checking: checking(now); break;
		case Phase::Refused:
			if(since.passed(now, refusals * RefusalPause))
				phase = Phase::Queued;
			break;
	}
}

void SettingControl::queued(Millis now)
{
	if(!isAllowed())
		finish(ChangeResult::Cancelled);
	else if(us == WriteTurn::Writer::Saver && wantedBy == WriteTurn::Cause::Logger && !turn.budget().allowsAnother())	// or it would hold up what must not wait
		finish(ChangeResult::Cancelled);
	else if(repeated && !turn.budget().leavesRoom())	// the rest is for the battery, so that charging can always be ended
		finish(retried ? ChangeResult::NoAnswer : ChangeResult::Cancelled);
	else if(turn.submit(us, wanted, repeated ? WriteTurn::Cause::Logger : wantedBy, orderedFrom, now))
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
	wasConfirmed = result == WriteState::Confirmed;
	if(wasConfirmed)
	{
		if(!hasToShow())
			last = ChangeResult::Done;
		phase = Phase::Settling;
	}
	else if(result == WriteState::Refused && mayAskAgain())
	{
		refusals++;
		phase = Phase::Refused;
	}
	else if(result == WriteState::Refused)
		finish(ChangeResult::Refused);
	else if(retried)
		finish(ChangeResult::NoAnswer);
	else
		phase = Phase::Checking;
}

bool SettingControl::mayAskAgain() const
{
	return !retried && refusals + 1 < MostRefusals && (wanted.isRuleChoice() || monitor.refusedAsBusy());
}

// Keeps the turn, so that no battery window is written for a setting that is gone
void SettingControl::settling(Millis now)
{
	const bool isOver = monitor.link() != Link::Online || since.passed(now, ReadAgain);
	ChangeResult result = ChangeResult::Done;
	if(wanted.hasResult() ? saved(result) : isThere())
		finish(result);
	else if(isOver)		// the inverter took it, but the registers do not show it, perhaps only not yet
		finish(hasToShow() ? ChangeResult::NotShown : ChangeResult::Done);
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

bool InverterSettingControl::change(const char* key, const char* value, const int32_t* expected, WriteTurn::Cause cause)
{
	const Setting* setting = monitor.profile() ? findSetting(monitor.profile()->settings(), key) : nullptr;
	uint32_t before;
	ControlWrite like;
	if(!setting || !isOn() || !isIdle() || next || strlen(value) > Setting::LongestValue || !setting->load(monitor.registers(), before)
		|| !ControlWrite::setting(*setting, value, before, like) || !monitor.takes(like))
		return false;
	strcpy(nextValue, value);
	next = setting;
	nextCause = cause;
	nextOrigin = cause == WriteTurn::Cause::Owner ? origin() : Origin::Logger;
	isConditional = expected;
	expectedValue = expected ? *expected : 0;
	latestKey = setting->key;
	asked.stop();
	tell(ChangeResult::Waiting);
	monitor.readAgain(setting->address, setting->registers());
	return true;
}

void InverterSettingControl::order()
{
	uint32_t before;
	ControlWrite write;
	if(!next->load(monitor.registers(), before))
		return;
	if((isConditional && next->value(before) != expectedValue) || !ControlWrite::setting(*next, nextValue, before, write) || !request(write, nextCause, nextOrigin))
		tell(ChangeResult::Cancelled);
	next = nullptr;
}

void InverterSettingControl::cancel()
{
	if(next)
		tell(ChangeResult::Cancelled);
	next = nullptr;
	SettingControl::cancel();
}

void InverterSettingControl::tick(Millis now)
{
	if(next && !isOn())
		cancel();
	if(next && !asked.isRunning())
		asked.start(now);
	if(next)
		order();
	if(next && asked.passed(now, LongestRead))
	{
		next = nullptr;
		tell(ChangeResult::NoAnswer);
	}
	SettingControl::tick(now);
}

}
