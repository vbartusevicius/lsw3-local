#include "storage_mode_control.h"

namespace inverter {

namespace {

constexpr uint16_t StorageModeRegister = 0x1110;
constexpr WriteTurn::Writer Us = WriteTurn::Writer::StorageMode;

}

const char* resultName(StorageResult result)
{
	switch(result)
	{
		case StorageResult::None: break;
		case StorageResult::Waiting: return "waiting";
		case StorageResult::Done: return "done";
		case StorageResult::Refused: return "refused";
		case StorageResult::NoAnswer: return "no_answer";
		case StorageResult::Cancelled: return "cancelled";
		case StorageResult::TooManyWrites: return "too_many_writes";
	}
	return nullptr;
}

bool StorageModeControl::current(uint16_t& mode) const
{
	return monitor.registers().get(holding(StorageModeRegister), mode);
}

bool StorageModeControl::isAllowed() const
{
	uint16_t mode;
	return battery.settings().enabled && monitor.takesWrites() && current(mode);
}

bool StorageModeControl::request(StorageMode mode)
{
	ControlWrite order;
	uint16_t now;
	if(!ControlWrite::storageMode(mode, order) || !isAllowed() || !current(now))
		return false;
	if(phase != Phase::Idle && phase != Phase::Settling)
		return mode == wanted;
	if(phase == Phase::Settling)	// the registers lag behind
		now = static_cast<uint16_t>(wanted);
	if(now == static_cast<uint16_t>(mode))
	{
		last = StorageResult::Done;
		return true;
	}
	wanted = mode;
	before = now;
	retried = false;
	last = StorageResult::Waiting;
	phase = Phase::Queued;
	return true;
}

void StorageModeControl::finish(StorageResult result)
{
	last = result;
	phase = Phase::Idle;
	turn.giveBack(Us);
}

void StorageModeControl::cancel()
{
	retried = true;		// whatever happens now, it is not tried again
	if(phase == Phase::Queued || phase == Phase::Checking || (phase == Phase::Sent && turn.withdraw(Us)))
		finish(StorageResult::Cancelled);
}

void StorageModeControl::tick(Millis now)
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

void StorageModeControl::queued(Millis now)
{
	ControlWrite order;
	if(!isAllowed() || !ControlWrite::storageMode(wanted, order))
		finish(StorageResult::Cancelled);
	else if(!turn.budget().allowsAnother())
		finish(StorageResult::TooManyWrites);
	else if(turn.submit(Us, order, now))
		phase = Phase::Sent;
}

void StorageModeControl::sent(Millis now)
{
	WriteState result;
	if(!turn.finished(Us, result))
		return;
	since.start(now);
	wasOffline = false;
	if(result == WriteState::Confirmed)
	{
		last = StorageResult::Done;
		phase = Phase::Settling;
	}
	else if(result == WriteState::Refused)
		finish(StorageResult::Refused);
	else if(retried)
		finish(StorageResult::NoAnswer);
	else
		phase = Phase::Checking;
}

// Keeps the turn, so that no battery window is written for a storage mode that is gone
void StorageModeControl::settling(Millis now)
{
	uint16_t mode;
	if(monitor.link() != Link::Online || since.passed(now, ReadAgain) || (current(mode) && mode == static_cast<uint16_t>(wanted)))
		finish(StorageResult::Done);
}

void StorageModeControl::checking(Millis now)
{
	uint16_t mode;
	wasOffline = wasOffline || monitor.link() != Link::Online;	// which clears the registers
	if(current(mode) && mode == static_cast<uint16_t>(wanted))
		finish(StorageResult::Done);
	else if(since.passed(now, GiveUp) || (current(mode) && mode != before))	// or somebody else changed it
		finish(StorageResult::NoAnswer);
	else if(current(mode) && (wasOffline || since.passed(now, ReadAgain)))
	{
		retried = true;
		phase = Phase::Queued;
	}
}

}
