#include "battery_control.h"

#include "../derived.h"
#include "battery_port.h"

namespace inverter {

namespace {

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
			return "Monitoring only. Nothing is written";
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
		case ControlReport::Condition::BringingBack:
			return "The inverter gets back the settings from before battery saver";
		case ControlReport::Condition::Stopped:
			return "Stopped";
	}
	return "Off";
}

const char* describeRest(const ControlReport& report)
{
	const bool isStopped = report.condition == ControlReport::Condition::Stopped;
	if(report.withoutWindow)
		return isStopped && !report.hasRecord ? ". The inverter has its settings from before battery saver" : "";
	if(isStopped)
		return ". The last battery window stays in force";
	return report.condition == ControlReport::Condition::Off || report.condition == ControlReport::Condition::Monitoring
		? ". A battery window written before stays in force" : "";
}

const char* describe(ControlReport::Reason reason)
{
	switch(reason)
	{
		case ControlReport::Reason::None: break;
		case ControlReport::Reason::Refused: return "The inverter refused the battery window three times";
		case ControlReport::Reason::NoAnswer: return "The inverter did not confirm the battery window after five tries";
		case ControlReport::Reason::TooManyWrites: return "Too many writes, which could wear out the inverter's memory";
		case ControlReport::Reason::SettingRefused: return "The inverter refused one of the settings that battery saver changes";
		case ControlReport::Reason::SettingNotSeen: return "The inverter does not show a setting that battery saver changed";
		case ControlReport::Reason::CannotBringBack: return "One of the inverter's settings could not be brought back later, so battery saver does not start";
		case ControlReport::Reason::LimitsDoNotFit: return "The inverter does not take the top-up power or the charge levels that are set here";
		case ControlReport::Reason::RecordUnusable:
			return "The settings from before battery saver are damaged, or of another inverter or version. Set them by hand, then send forget_before yes";
		case ControlReport::Reason::NotStored: return "The logger has to store the inverter's settings first";
		case ControlReport::Reason::StillChanged: return "What battery saver changed stays. To get your settings back, turn control on with the mode monitor";
		case ControlReport::Reason::ChangedMeanwhile:
			return "Some settings were changed while the logger did not control the inverter. Keep those and bring back only the rest (forget_before yes), or bring back all from before battery saver (mode monitor)?";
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
	orderedFrom = turn.origin();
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
	if(wanted.writes())
		yield();
}

void BatteryControl::yield()
{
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
	if(monitor.link() == Link::Online && monitor.profile() && !monitor.profile()->battery())
		return Condition::NotSupported;
	if(!wanted.enabled)
		return Condition::Off;
	if(wanted.mode == BatteryMode::Monitor)
		return Condition::Monitoring;
	if(monitor.link() != Link::Online || !monitor.profile())
		return Condition::WaitingForInverter;
	if(!monitor.isRecognised())
		return Condition::NotRecognised;
	switch(monitor.profile()->battery()->readiness(monitor.registers()))
	{
		case BatteryPort::Readiness::Unknown: break;
		case BatteryPort::Readiness::OtherMode: return Condition::NotPassive;
		case BatteryPort::Readiness::Ready: return Condition::Active;
	}
	return Condition::WaitingForInverter;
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
	const bool read = monitor.profile()->battery()->find(monitor.registers(), found);
	if(!read && !comparing.isRunning())
		comparing.start(now);
	if(!read && !comparing.passed(now, CompareWait))
		return false;
	policy.compare(target, read ? &found : nullptr, now);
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
	if(!monitor.profile()->battery()->order(target, order))
		return;
	if(turn.submit(WriteTurn::Writer::Battery, order, cause, ordered ? orderedFrom : Origin::Logger, now))
	{
		ordered = false;
		lastWrite = WriteState::Waiting;
		policy.sent(target);
	}
	else
		turn.giveBack(WriteTurn::Writer::Battery);
}

// How often an unchanged window has to be repeated: twice in the time the inverter keeps it, never when that is for good
Millis BatteryControl::renewal() const
{
	return monitor.profile()->battery()->keepsFor(monitor.registers()) * Millis(500);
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
