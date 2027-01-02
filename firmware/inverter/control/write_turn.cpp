#include "write_turn.h"

namespace inverter {

bool WriteTurn::take(Writer who)
{
	if(owner == Writer::Nobody)
		owner = who;
	return owner == who;
}

void WriteTurn::giveBack(Writer who)
{
	if(owner == who && !waiting)
		owner = Writer::Nobody;
}

bool WriteTurn::submit(Writer who, const ControlWrite& order, Cause cause, Origin by, Millis now)
{
	if(waiting || (cause == Cause::Logger && !own.allowsAnother()) || monitor.writeState() == WriteState::Waiting || !take(who))
		return false;
	if(!monitor.requestWrite(order, by))
		return false;
	waiting = true;
	all.count(now);
	if(cause == Cause::Logger)
		own.count(now);
	return true;
}

bool WriteTurn::finished(Writer who, WriteState& result)
{
	if(owner != who || !waiting || monitor.writeState() == WriteState::Waiting)
		return false;
	waiting = false;
	result = monitor.writeState();
	monitor.forgetWrite();
	if(result == WriteState::Idle)	// somebody else took the result away
		result = WriteState::Unconfirmed;
	return true;
}

bool WriteTurn::withdraw(Writer who)
{
	if(owner != who || !waiting || !monitor.cancelWrite())
		return false;
	waiting = false;
	owner = Writer::Nobody;
	return true;
}

}
