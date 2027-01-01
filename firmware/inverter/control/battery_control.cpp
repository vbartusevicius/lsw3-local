#include "battery_control.h"

#include "../derived.h"

namespace inverter {

namespace {

constexpr uint16_t StorageModeRegister = 0x1110;
constexpr uint16_t PassiveTimeoutRegister = 0x1184;

// Both batteries together, where there are two
bool readBatteries(const Readings& readings, Metric first, Metric second, double share, double& value)
{
	double other;
	if(!readings.get(first, value))
		return false;
	if(readings.get(second, other))
		value = (value + other) * share;
	return true;
}

}

const char* describe(ControlReport::Condition condition)
{
	switch(condition)
	{
		case ControlReport::Condition::Off:
			break;
		case ControlReport::Condition::Monitoring:
			return "Monitoring only. Nothing is written. A battery window written before stays in force";
		case ControlReport::Condition::WaitingForInverter:
			return "Waiting for the inverter";
		case ControlReport::Condition::NotSupported:
			return "This inverter cannot be controlled";
		case ControlReport::Condition::NotRecognised:
			return "The inverter does not identify itself as the chosen model, so nothing is written";
		case ControlReport::Condition::NotPassive:
			return "The inverter is not in passive mode, so nothing is written";
		case ControlReport::Condition::Active:
			return "Active";
		case ControlReport::Condition::Stopped:
			return "Stopped. The last battery window stays in force";
	}
	return "Off. A battery window written before stays in force";
}

const char* describe(ControlReport::Reason reason)
{
	switch(reason)
	{
		case ControlReport::Reason::None: break;
		case ControlReport::Reason::Refused: return "The inverter refused the battery window three times";
		case ControlReport::Reason::NoAnswer: return "The inverter did not confirm the battery window after five tries";
		case ControlReport::Reason::TooManyWrites: return "Too many writes, which could wear out the inverter's memory";
	}
	return "";
}

void BatteryControl::apply(const ControlSettings& settings)
{
	noticeOthers();	// what they did until now is older than this
	change(settings);
}

void BatteryControl::change(const ControlSettings& settings)
{
	adopt(settings);
	if(!wanted.writes() && turn.withdraw(WriteTurn::Writer::Battery))
		lastWrite = WriteState::Idle;
}

void BatteryControl::adopt(const ControlSettings& settings)
{
	if(!settings.isValid())
	{
		wanted.enabled = wanted.enabled && settings.enabled;
		if(settings.mode == BatteryMode::Monitor)
			wanted.mode = BatteryMode::Monitor;
		return;
	}
	takenOver = false;
	const bool stopped = reason != Reason::None;
	if(settings == wanted && !stopped)
		return;	// a repeated command must not start anything again
	if(stopped || settings.mode != wanted.mode || settings.enabled != wanted.enabled)
		saver.start();
	saver.settingsChanged();
	policy.forgetFailures();
	reason = Reason::None;
	ordered = !(settings == wanted);	// the same again after a stop is no new order: something may repeat it all the time
	wanted = settings;
}

// The latest order wins, whoever gave it. Two programs that both insist would wear out the inverter's memory.
void BatteryControl::noticeOthers()
{
	if(monitor.takeovers() == seenTakeovers)
		return;
	seenTakeovers = monitor.takeovers();
	overwritten = true;
	hasConfirmed = false;
	if(!wanted.writes())
		return;
	ControlSettings watching = wanted;
	watching.mode = BatteryMode::Monitor;
	change(watching);
	takenOver = true;
}

void BatteryControl::tick(Millis now)
{
	turn.tick(now);
	policy.tick(now);
	takeResult(now);
	noticeOthers();
	if(overwritten)
		policy.overwritten(now);
	overwritten = false;
	condition = judge();
	if(condition != Condition::Active)
	{
		policy.restart();
		saver.linkLost();
		comparing.stop();
		if(reason == Reason::NoAnswer)
			reason = Reason::None;
	}
	if(wanted.writes() && reason != Reason::None)
		condition = Condition::Stopped;
	if(condition != Condition::Active)
		hasWindow = false;
	else if(!isPending())
		decide(now);
}

void BatteryControl::decide(Millis now)
{
	hasWindow = chooseWindow(now);
	if(hasWindow && compareFirst(window, now))
		writeIfNeeded(window, now);
}

BatteryControl::Condition BatteryControl::judge() const
{
	uint16_t mode;
	if(monitor.link() == Link::Online && monitor.profile() && !monitor.profile()->takesControl())
		return Condition::NotSupported;
	if(!wanted.enabled)
		return Condition::Off;
	if(wanted.mode == BatteryMode::Monitor)
		return Condition::Monitoring;
	if(monitor.link() != Link::Online || !monitor.profile())
		return Condition::WaitingForInverter;
	if(!monitor.takesWrites())
		return Condition::NotRecognised;
	if(!monitor.registers().get(holding(StorageModeRegister), mode))
		return Condition::WaitingForInverter;
	return mode == static_cast<uint16_t>(StorageMode::Passive) ? Condition::Active : Condition::NotPassive;
}

void BatteryControl::takeResult(Millis now)
{
	if(!turn.finished(WriteTurn::Writer::Battery, lastWrite))
		return;
	turn.giveBack(WriteTurn::Writer::Battery);
	switch(lastWrite)
	{
		case WriteState::Confirmed:
			policy.confirmed(now);
			hasConfirmed = true;
			confirmed = policy.lastSent();
			break;
		case WriteState::Refused:
			refused(now);
			break;
		default:
			policy.unanswered(now);
			if(policy.unansweredTooOften())
				stop(Reason::NoAnswer);
			break;
	}
}

void BatteryControl::refused(Millis now)
{
	policy.refused(now);
	if(!policy.refusedTooOften())
		return;
	if(wanted.mode == BatteryMode::BatterySaver && saver.useOtherWay(wanted, now))
		policy.forgetFailures();
	else
		stop(Reason::Refused);
}

// False while nothing can be decided. What is in force then stays.
bool BatteryControl::chooseWindow(Millis now)
{
	if(wanted.mode != BatteryMode::BatterySaver)
		return fixedWindow(wanted, window);
	if(!policy.isRetrying())	// first the last decision has to arrive
	{
		saver.setReadingPeriod(monitor.readingPace().seconds * Millis(1000));
		saver.watch(wanted, sample(), policy.isInForce(saver.window(wanted)), !turn.budget().leavesRoom(), now);
	}
	window = saver.window(wanted);
	return saver.isReady(wanted);
}

// The inverter may hold the wanted window already. True when that is settled.
bool BatteryControl::compareFirst(const BatteryWindow& target, Millis now)
{
	if(policy.isCompared())
		return true;
	BatteryWindow found;
	const bool read = findWindow(found);
	if(!read && !comparing.isRunning())
		comparing.start(now);
	if(!read && !comparing.passed(now, CompareWait))
		return false;
	policy.compare(target, read ? &found : nullptr, now);
	return true;
}

// What the inverter holds. Only good before the first write: afterwards it can show the window before for minutes.
bool BatteryControl::findWindow(BatteryWindow& found) const
{
	ControlWrite layout;
	uint16_t values[ControlWrite::MaxRegisters];
	if(!ControlWrite::passiveWindow(0, 0, layout))
		return false;
	for(size_t i = 0; i < layout.size(); i++)
		if(!monitor.registers().get(holding(static_cast<uint16_t>(layout.start() + i)), values[i]))
			return false;
	const auto signed32 = [&values](size_t i) { return static_cast<int32_t>(static_cast<uint32_t>(values[i]) << 16 | values[i + 1]); };
	found = { signed32(2), signed32(4) };
	return true;
}

void BatteryControl::writeIfNeeded(const BatteryWindow& target, Millis now)
{
	ordered = ordered && !policy.isInForce(target);
	const bool idle = wanted.mode == BatteryMode::BatterySaver && saver.isIdle(wanted);
	if(policy.next(target, idle ? 0 : renewal(), now) != WritePolicy::Step::Go || turn.isOf(WriteTurn::Writer::StorageMode))
		return;
	const WriteTurn::Cause cause = ordered ? WriteTurn::Cause::Owner : WriteTurn::Cause::Logger;
	if(cause == WriteTurn::Cause::Logger && !turn.budget().allowsAnother())
	{
		stop(Reason::TooManyWrites);
		condition = Condition::Stopped;
		return;
	}
	ControlWrite order;
	if(!ControlWrite::passiveWindow(target.lowest, target.highest, order))
		return;
	if(turn.submit(WriteTurn::Writer::Battery, order, cause, now))
	{
		ordered = false;
		lastWrite = WriteState::Waiting;
		policy.sent(target);
	}
	else
		turn.giveBack(WriteTurn::Writer::Battery);
}

// How often an unchanged window has to be repeated: twice per passive timeout, never when the inverter has none
Millis BatteryControl::renewal() const
{
	uint16_t seconds;
	if(!monitor.registers().get(holding(PassiveTimeoutRegister), seconds) || !seconds)
		return 0;
	return seconds * Millis(500);
}

BatterySample BatteryControl::sample() const
{
	const Readings readings(*monitor.profile(), monitor.registers());
	BatterySample sample = {};
	double grid, battery;
	sample.powerKnown = readings.get(Metric::GridPower, grid)
		&& readBatteries(readings, Metric::BatteryPower, Metric::Battery2Power, 1, battery);
	if(sample.powerKnown)
	{
		sample.grid = static_cast<int32_t>(grid);
		sample.battery = static_cast<int32_t>(battery);
	}
	sample.chargeKnown = readBatteries(readings, Metric::BatteryCharge, Metric::Battery2Charge, 0.5, sample.charge)
		&& sample.charge <= 100;
	return sample;
}

ControlReport BatteryControl::report() const
{
	ControlReport report = {};
	const bool settled = hasWindow && policy.isInForce(window);
	report.condition = condition == Condition::Active && !settled ? Condition::WaitingForInverter : condition;
	report.reason = condition == Condition::Stopped ? reason : Reason::None;
	report.strategy = hasWindow && wanted.mode == BatteryMode::BatterySaver ? saver.strategy(wanted) : SaverStrategy::None;
	report.takenOver = takenOver;
	report.hasWindow = hasWindow;
	report.window = window;
	report.hasConfirmed = hasConfirmed;
	report.confirmed = confirmed;
	report.lastWrite = lastWrite;
	report.writesLastHour = static_cast<uint32_t>(turn.writes().lastHour());
	report.writesSinceStart = turn.writes().total();
	return report;
}

}
