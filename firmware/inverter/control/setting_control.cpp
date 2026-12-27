#include "setting_control.h"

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
		case ChangeResult::TooManyWrites: return "too_many_writes";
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
	for(size_t i = 0; i < like.size() && phase == Phase::Settling; i++)
		values[i] = wanted.value(i);
	return true;
}

bool SettingControl::isThere() const
{
	uint16_t values[ControlWrite::MaxRegisters];
	bool same = current(wanted, values);
	for(size_t i = 0; i < wanted.size(); i++)
		same = same && values[i] == wanted.value(i);
	return same;
}

bool SettingControl::isUnchanged() const
{
	uint16_t values[ControlWrite::MaxRegisters];
	bool same = current(wanted, values);
	for(size_t i = 0; i < wanted.size(); i++)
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
	bool same = true;
	for(size_t i = 0; i < order.size(); i++)
	{
		same = same && now[i] == order.value(i);
		before[i] = now[i];
	}
	if(same)
	{
		last = ChangeResult::Done;
		return true;
	}
	wanted = order;
	retried = false;
	last = ChangeResult::Waiting;
	phase = Phase::Queued;
	return true;
}

void SettingControl::finish(ChangeResult result)
{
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
	switch(phase)
	{
		case Phase::Idle: break;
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
	if(monitor.link() != Link::Online || since.passed(now, ReadAgain) || isThere())
		finish(ChangeResult::Done);
}

void SettingControl::checking(Millis now)
{
	uint16_t values[ControlWrite::MaxRegisters];
	const bool known = current(wanted, values);
	wasOffline = wasOffline || monitor.link() != Link::Online;	// which clears the registers
	if(isThere())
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
	ControlWrite order;
	return ControlWrite::storageMode(mode, order) && SettingControl::request(order);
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
