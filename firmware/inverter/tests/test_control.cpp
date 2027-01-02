// Runs the real monitor and battery control against a simulated Sofar that takes writes. Exit code 0 means every check passed.
#include "../control/battery_port.h"
#include "../controls.h"
#include "../control/control_commands.h"
#include "../control/control_entities.h"
#include "../model_choice.h"
#include "../profiles/sofar_g3/profile.h"
#include "../publish.h"
#include "../web.h"
#include "simulated_sofar.h"
#include "invented_brand.h"

#include <memory>
#include <random>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace inverter;

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

using Condition = ControlReport::Condition;
using Reason = ControlReport::Reason;

static SimulatedInverter deye()
{
	SimulatedInverter i;
	i.set(0, { 0x0500, 1, 0x0104 });
	putText(i, 3, "2301234567");
	i.set(500, { 2 });
	i.set(0x1110, { 3 });	// even with a register that looks like passive mode
	i.isDeye = true;
	return i;
}

struct Bench
{
	explicit Bench(SimulatedInverter& inverter, Millis start = 0, ProfileList profiles = detectableProfiles())
		: inverter(inverter), now(start), monitor(inverter, profiles), all(monitor)
	{
		monitor.start(now);
	}
	void run(Millis time)
	{
		for(Millis passed = 0; passed < time; passed += 25, now += 25)
		{
			inverter.advance(25);
			monitor.tick(now);
			if(inverter.time() % Second == 0)
			{
				all.tick(now);
			}
		}
	}
	size_t writes() const { return inverter.writes.size(); }
	const RecordedWrite& last() const { return inverter.writes.back(); }
	Condition condition() const { return control.report().condition; }
	SaverStrategy strategy() const { return control.report().strategy; }

	SimulatedInverter& inverter;
	Millis now;
	Monitor monitor;
	Controls all;
	BatteryControl& control = all.battery;
	StorageModeControl& storage = all.sofar.storage;
	ExportLimitControl& exportLimit = all.sofar.exportLimit;
	ScheduleControl& schedule = all.sofar.schedule;
	InverterSettingControl& setting = all.setting;
};

static ControlSettings settingsFor(BatteryMode mode)
{
	ControlSettings settings;
	settings.enabled = true;
	settings.mode = mode;
	return settings;
}

static ControlSettings charging(int32_t power)
{
	ControlSettings settings = settingsFor(BatteryMode::Charge);
	settings.chargePower = power;
	return settings;
}

// Battery saver without topping up
static ControlSettings saverOnly()
{
	ControlSettings settings = settingsFor(BatteryMode::BatterySaver);
	settings.chargeFloor = 0;
	return settings;
}

// ---- What is sent

class CapturePort : public SerialPort
{
public:
	Bytes sent;
	void open(BaudRate) override {}
	void discardInput() override {}
	void transmit(const uint8_t* data, size_t length) override { sent.assign(data, data + length); }
	size_t received(uint8_t*, size_t) override { return 0; }
};

static Bytes frameOf(const ControlWrite& order)
{
	CapturePort port;
	ModbusClient client(port);
	client.ask(order, { 1 }, 0);
	return port.sent;
}

// The checksums were calculated with another program
static void framesAreExact()
{
	ControlWrite order;
	CHECK(SofarG3Write::passiveWindow(0, 0, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x87, 0x00, 0x06, 0x0C, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x75, 0x10 }));
	CHECK(SofarG3Write::passiveWindow(-16384, 16384, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x87, 0x00, 0x06, 0x0C, 0, 0, 0, 0, 0xFF, 0xFF, 0xC0, 0x00, 0x00, 0x00, 0x40, 0x00,
		0x15, 0xDB }));
	CHECK(SofarG3Write::passiveWindow(0, 20000, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x87, 0x00, 0x06, 0x0C, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x00, 0x4E, 0x20, 0x41, 0x68 }));
	CHECK(SofarG3Write::passiveWindow(-20000, -20000, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x87, 0x00, 0x06, 0x0C, 0, 0, 0, 0, 0xFF, 0xFF, 0xB1, 0xE0, 0xFF, 0xFF, 0xB1, 0xE0,
		0xDA, 0xD0 }));
	CHECK(SofarG3Write::passiveWindow(300, 300, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x87, 0x00, 0x06, 0x0C, 0, 0, 0, 0, 0x00, 0x00, 0x01, 0x2C, 0x00, 0x00, 0x01, 0x2C,
		0xE5, 0x4A }));
	CHECK(SofarG3Write::storageMode(StorageMode::Passive, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x10, 0x00, 0x01, 0x02, 0x00, 0x03, 0xE5, 0xC0 }));
	CHECK(SofarG3Write::storageMode(StorageMode::SelfUse, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x10, 0x00, 0x01, 0x02, 0x00, 0x00, 0xA5, 0xC1 }));
	CHECK(SofarG3Write::passiveTimeout(300, TimeoutAction::PreviousMode, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x84, 0x00, 0x02, 0x04, 0x01, 0x2C, 0x00, 0x01, 0x3B, 0x99 }));
	CHECK(SofarG3Write::passiveTimeout(0, TimeoutAction::Standby, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x84, 0x00, 0x02, 0x04, 0, 0, 0, 0, 0x3A, 0x6C }));
	CHECK(SofarG3Write::passiveTimeout(21600, TimeoutAction::Standby, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x11, 0x84, 0x00, 0x02, 0x04, 0x54, 0x60, 0, 0, 0x2A, 0x42 }));
	CHECK(SofarG3Write::exportLimit(true, 20000, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x10, 0x23, 0x00, 0x02, 0x04, 0x00, 0x01, 0x00, 0xC8, 0x2C, 0x34 }));
	CHECK(SofarG3Write::exportLimit(false, 0, order));
	CHECK(frameOf(order) == Bytes({ 0x01, 0x10, 0x10, 0x23, 0x00, 0x02, 0x04, 0, 0, 0, 0, 0x7C, 0x62 }));
}

static void writesHaveLimits()
{
	ControlWrite order;
	CHECK(order.isEmpty());
	CHECK(!SofarG3Write::passiveWindow(-20001, 0, order) && !SofarG3Write::passiveWindow(0, 20001, order));
	CHECK(!SofarG3Write::passiveWindow(1, 0, order) && !SofarG3Write::passiveWindow(INT32_MIN, INT32_MAX, order));
	CHECK(!SofarG3Write::passiveWindow(20001, 20001, order) && !SofarG3Write::passiveWindow(-20001, -20001, order));
	for(int mode = 0; mode < 256; mode++)
	{
		const bool allowed = mode <= 4 || mode == 7;	// never off-grid or generator
		ControlWrite made;
		CHECK(SofarG3Write::storageMode(static_cast<StorageMode>(mode), made) == allowed && made.isEmpty() == !allowed);
	}
	CHECK(!SofarG3Write::passiveTimeout(1, TimeoutAction::Standby, order) && !SofarG3Write::passiveTimeout(299, TimeoutAction::Standby, order));
	CHECK(!SofarG3Write::passiveTimeout(21601, TimeoutAction::Standby, order) && !SofarG3Write::passiveTimeout(65535, TimeoutAction::Standby, order));
	CHECK(!SofarG3Write::passiveTimeout(300, static_cast<TimeoutAction>(2), order));
	CHECK(!SofarG3Write::exportLimit(true, -100, order) && !SofarG3Write::exportLimit(true, 20100, order));
	CHECK(!SofarG3Write::exportLimit(true, 150, order) && !SofarG3Write::exportLimit(true, 99, order));
	CHECK(order.isEmpty());	// a refused value changes nothing
	CHECK(SofarG3Write::passiveWindow(-20000, 20000, order) && order.start() == 0x1187 && order.size() == 6);
}

// The other tests rely on the simulated inverter being strict
static void simulatorIsStrict()
{
	SimulatedInverter inverter = sofar();
	CHECK(inverter.answerWrite(withCrc({ 1, 0x10, 0x11, 0x87, 0, 4, 8, 0, 0, 0, 0, 0, 0, 0, 0 }))[1] == 0x90);
	CHECK(inverter.answerWrite(withCrc({ 1, 0x10, 0x11, 0x04, 0, 1, 2, 0, 0 }))[1] == 0x90);
	CHECK(inverter.answerWrite(withCrc({ 1, 0x10, 0x11, 0x10, 0, 1, 2, 0, 0 }))[1] == 0x10);
	CHECK(inverter.answerWrite({ 1, 0x10, 0x11, 0x10, 0, 1, 2, 0, 0, 0, 0 }).empty());	// wrong checksum
}

// ---- Decisions, mostly the original test cases

static void modesAndSettings()
{
	const BatteryMode modes[] = { BatteryMode::Monitor, BatteryMode::Auto, BatteryMode::BatterySaver, BatteryMode::Charge, BatteryMode::Standby };
	for(const BatteryMode mode : modes)
	{
		BatteryMode back = BatteryMode::Monitor;
		CHECK(parseMode(modeName(mode), back) && back == mode);
	}
	BatteryMode mode = BatteryMode::Charge;
	for(const char* wrong : { "chargeX", "stop", "au", "", "Auto", " auto", "auto " })
		CHECK(!parseMode(wrong, mode));
	CHECK(!parseMode(nullptr, mode) && mode == BatteryMode::Charge);

	BatteryWindow window = { 7, 7 };
	ControlSettings settings = charging(3500);
	settings.autoLimit = 8000;
	CHECK(fixedWindow(settings, window) && window == (BatteryWindow{ 3500, 3500 }));
	settings.mode = BatteryMode::Standby;
	CHECK(fixedWindow(settings, window) && window == (BatteryWindow{ 0, 0 }));
	settings.mode = BatteryMode::Auto;
	CHECK(fixedWindow(settings, window) && window == (BatteryWindow{ -8000, 8000 }));
	settings.mode = BatteryMode::BatterySaver;
	CHECK(!fixedWindow(settings, window));
	settings.mode = BatteryMode::Monitor;
	CHECK(!fixedWindow(settings, window));
}

static void settingsHaveLimits()
{
	CHECK(ControlSettings().isValid() && !ControlSettings().enabled && ControlSettings().mode == BatteryMode::Monitor);
	const auto valid = [](const std::function<void(ControlSettings&)>& change)
	{
		ControlSettings settings;
		change(settings);
		return settings.isValid();
	};
	CHECK(valid([](ControlSettings& s) { s.chargePower = 20000; }) && !valid([](ControlSettings& s) { s.chargePower = 20001; }));
	CHECK(valid([](ControlSettings& s) { s.chargePower = -20000; }) && !valid([](ControlSettings& s) { s.chargePower = -20001; }));
	CHECK(valid([](ControlSettings& s) { s.autoLimit = 100; }) && !valid([](ControlSettings& s) { s.autoLimit = 99; }));
	CHECK(valid([](ControlSettings& s) { s.autoLimit = 20000; }) && !valid([](ControlSettings& s) { s.autoLimit = 20001; }));
	CHECK(valid([](ControlSettings& s) { s.saverMaxPower = 2000; }) && !valid([](ControlSettings& s) { s.saverMaxPower = 20001; }));
	CHECK(!valid([](ControlSettings& s) { s.saverMaxPower = -1; }) && !valid([](ControlSettings& s) { s.saverMaxPower = 1999; }));
	CHECK(valid([](ControlSettings& s) { s.topUpPower = 0; }) && !valid([](ControlSettings& s) { s.topUpPower = -1; }));
	CHECK(!valid([](ControlSettings& s) { s.topUpPower = 20001; }));
	CHECK(valid([](ControlSettings& s) { s.chargeFloor = 95; s.chargeTarget = 100; }));
	CHECK(!valid([](ControlSettings& s) { s.chargeFloor = 96; s.chargeTarget = 100; }));
	CHECK(!valid([](ControlSettings& s) { s.chargeTarget = 101; }) && !valid([](ControlSettings& s) { s.chargeTarget = 64; }));
	CHECK(valid([](ControlSettings& s) { s.chargeTarget = 65; }) && valid([](ControlSettings& s) { s.chargeFloor = 0; }));
	CHECK(!valid([](ControlSettings& s) { s.mode = static_cast<BatteryMode>(5); }));
}

static void saverRules()
{
	CHECK(saver::followSurplus(500, -800, 20000) == 0 && saver::followSurplus(19900, 500, 20000) == 20000);
	CHECK(saver::followSurplus(1000, 250, 20000) == 1250);

	CHECK(!saver::isWorthWriting(1050, 1000) && saver::isWorthWriting(1150, 1000) && saver::isWorthWriting(850, 1000));
	CHECK(saver::isWorthWriting(0, 50) && saver::isWorthWriting(50, 0) && !saver::isWorthWriting(0, 0) && !saver::isWorthWriting(1000, 1000));

	const auto sample = [](int32_t grid, int32_t battery, double charge) { return BatterySample{ true, grid, battery, true, charge }; };
	CHECK(!saver::ignoresWindow(sample(40, 1500, 60), 20000) && saver::ignoresWindow(sample(0, -450, 60), 20000));
	CHECK(saver::ignoresWindow(sample(600, 0, 60), 20000) && !saver::ignoresWindow(sample(600, 0, 96), 20000));
	CHECK(!saver::ignoresWindow(sample(300, 0, 60), 20000) && !saver::ignoresWindow(sample(0, -300, 60), 20000));
	CHECK(!saver::ignoresWindow({ true, 600, 0, false, 0 }, 20000));	// perhaps it is full
	CHECK(!saver::ignoresWindow(sample(600, 0, 60), 200));

	const ControlSettings settings = settingsFor(BatteryMode::BatterySaver);
	bool low = false;
	const struct { double charge; bool expected; } steps[] = { { 75, false }, { 61, false }, { 60.5, false }, { 60, true }, { 61, true },
		{ 84, true }, { 85, false }, { 84, false }, { 59, true } };
	for(const auto& step : steps)
	{
		low = saver::shouldTopUp(low, true, step.charge, settings);
		CHECK(low == step.expected);
	}
	CHECK(!saver::shouldTopUp(false, false, 0, settings) && saver::shouldTopUp(true, false, 100, settings));
	CHECK(!saver::shouldTopUp(true, true, 50, saverOnly()));
	CHECK(saver::takes(0, 0) && saver::takes(1000, 700) && !saver::takes(1000, 690) && saver::takes(10000, 9000) && !saver::takes(10000, 8900));
}

static void saverNeedsTenViolations()
{
	const ControlSettings settings = saverOnly();
	const BatterySample bad = { true, 600, 0, true, 60 }, good = { true, 0, 600, true, 60 };
	for(const Millis start : { Millis(0), Millis(0) - 20000 })
	{
		BatterySaver saver;
		Millis now = start;
		const auto look = [&](const BatterySample& sample, int seconds)
		{
			for(int i = 0; i < seconds; i++, now += Second)
				saver.watch(settings, sample, true, false, now);
		};
		for(int i = 0; i < 100; i++, now += Second)	// the inverter does not have the window yet
			saver.watch(settings, bad, false, false, now);
		look(bad, 45);
		look(good, 5);
		look(bad, 45);	// nine new ones, each seen five times
		CHECK(saver.strategy(settings) == SaverStrategy::Window);
		look(bad, 1);
		CHECK(saver.strategy(settings) == SaverStrategy::Loop && saver.window(settings) == (BatteryWindow{ 600, 600 }));
		look({ true, 600, 0, true, 60 }, 30);		// more is pointless while the battery does not take it
		look({ true, 600, 600, true, 60 }, 29);	// and the same surplus is not added again and again
		CHECK(saver.window(settings) == (BatteryWindow{ 600, 600 }));
		look({ true, 600, 600, true, 60 }, 1);
		CHECK(saver.window(settings) == (BatteryWindow{ 1200, 1200 }));
		look({ true, -1500, 1200, true, 60 }, 9);
		CHECK(saver.window(settings) == (BatteryWindow{ 1200, 1200 }));	// not settled yet
		look({ true, -1500, 1200, true, 60 }, 6);
		CHECK(saver.window(settings) == (BatteryWindow{ 0, 0 }));		// stopping does not wait for the gap
		look({ true, -300, 0, true, 60 }, 590);
		CHECK(!saver.isIdle(settings));
		look({ true, -300, 0, true, 60 }, 20);
		CHECK(saver.isIdle(settings));
		look(bad, 5);
		CHECK(!saver.isIdle(settings) && saver.window(settings) == (BatteryWindow{ 600, 600 }));
	}
}

static void loopSparesWrites()
{
	const ControlSettings settings = saverOnly();
	BatterySaver saver;
	Millis now = 0;
	const auto look = [&](int32_t grid, bool sparing)
	{
		for(int i = 0; i < 70; i++, now += Second)
			saver.watch(settings, { true, grid, saver.window(settings).highest, true, 60 }, true, sparing, now);
		return saver.window(settings).highest;
	};
	saver.watch(settings, { true, 3000, 0, true, 60 }, true, false, now);	// what the loop will start from
	CHECK(saver.useOtherWay(settings, now) && !saver.useOtherWay(settings, now));
	CHECK(look(0, true) == 3000);
	CHECK(look(500, true) == 3000);		// more has to wait
	CHECK(look(-500, true) == 0);		// less means stopping
	CHECK(look(5000, true) == 0);
	CHECK(look(500, false) == 1000);	// two steps, a minute apart
}

// With a slow reading interval the values stay longer what they were before the last change
static void loopWaitsForSlowReadings()
{
	const ControlSettings settings = saverOnly();
	BatterySaver saver;
	saver.setReadingPeriod(10 * Second);
	Millis now = 0;
	const BatterySample before = { true, -2000, 3000, true, 60 };
	saver.watch(settings, { true, 1000, 0, true, 60 }, true, false, now);
	CHECK(saver.useOtherWay(settings, now));
	for(; now < 20 * Second; now += Second)
		saver.watch(settings, before, true, false, now);
	CHECK(saver.window(settings) == (BatteryWindow{ 1000, 1000 }));
	for(; now < 31 * Second; now += Second)
		saver.watch(settings, before, true, false, now);
	CHECK(saver.window(settings) == (BatteryWindow{ 0, 0 }));
}

using Step = WritePolicy::Step;

static void writesOnlyOnChange()
{
	const BatteryWindow a = { 1000, 1000 }, b = { -3000, 5000 }, c = { -5000, 5000 };
	WritePolicy policy;
	policy.tick(1000);
	CHECK(policy.next(a, 0, 1000) == Step::Go);
	policy.sent(a);
	policy.confirmed(1000);
	CHECK(policy.next(a, 45000, 5000) == Step::Nothing && policy.next(a, 45000, 46000) == Step::Go);
	CHECK(policy.next(c, 45000, 2000) == Step::Go);
	policy.sent(c);
	policy.confirmed(2000);
	CHECK(policy.next(b, 0, 2000) == Step::Go);		// one side is enough
	// Without a passive timeout the same window is never repeated
	for(const Millis now : { Millis(2001), 24 * Hour, UINT32_MAX })
		CHECK(policy.next(c, 0, now) == Step::Nothing);
	WritePolicy wrapping;
	wrapping.tick(UINT32_MAX - 10);
	wrapping.sent(a);
	wrapping.confirmed(UINT32_MAX - 10);
	CHECK(wrapping.next(a, 45000, 5) == Step::Nothing && wrapping.next(a, 45000, 45000) == Step::Go);
}

static void refusalsCountPerWindow()
{
	const BatteryWindow a = { 1000, 1000 }, b = { 0, 0 };
	WritePolicy policy;
	policy.tick(0);
	for(const BatteryWindow& window : { a, a, b, b })
	{
		policy.sent(window);
		policy.refused(0);
		CHECK(!policy.refusedTooOften());
	}
	CHECK(policy.next(b, 0, 9999) == Step::Later && policy.next(b, 0, 10000) == Step::Go);
	policy.sent(b);
	policy.refused(0);
	CHECK(policy.refusedTooOften());
}

static void readableCopyMayLag()
{
	const BatteryWindow a = { 1000, 1000 }, b = { 0, 0 };
	WritePolicy policy;
	policy.tick(0);
	policy.compare(a, &a, 0);
	CHECK(policy.isInForce(a));
	policy.sent(b);
	policy.confirmed(0);
	policy.restart();
	policy.compare(a, &a, 60000);	// the inverter still shows what was there before b
	CHECK(!policy.isInForce(a));
	policy.restart();
	policy.tick(WritePolicy::MirrorDelay);
	policy.compare(a, &a, WritePolicy::MirrorDelay);
	CHECK(policy.isInForce(a));
}

static void whatOthersWroteIsNotCompared()
{
	const BatteryWindow a = { 1000, 1000 };
	WritePolicy policy;
	policy.compare(a, &a, 0);
	CHECK(policy.isInForce(a));
	policy.overwritten(0);
	CHECK(!policy.isInForce(a) && !policy.isCompared());
	policy.compare(a, &a, 60000);	// the inverter still shows what was there before
	CHECK(!policy.isInForce(a));
	policy.restart();
	policy.tick(WritePolicy::MirrorDelay);
	policy.compare(a, &a, WritePolicy::MirrorDelay);
	CHECK(policy.isInForce(a));
}

static void budgetCounts()
{
	for(const Millis start : { Millis(0), Millis(0) - Hour / 2, Millis(0) - 12 * Hour })
	{
		WriteBudget budget;
		Millis now = start;
		budget.tick(now);
		for(size_t i = 0; i < WriteBudget::MostPerHour; i++, now += Minute)
		{
			CHECK(budget.allowsAnother());
			budget.count(now);
		}
		CHECK(!budget.allowsAnother() && budget.lastHour() == 20);
		budget.tick(start + Hour - 1);
		CHECK(!budget.allowsAnother());
		budget.tick(start + Hour);
		CHECK(budget.allowsAnother() && budget.lastHour() == 19);
		for(now = start + Hour + 20 * Minute; budget.lastDay() < 200; now += 5 * Minute)
		{
			budget.tick(now);
			CHECK(budget.allowsAnother());
			budget.count(now);
		}
		CHECK(!budget.allowsAnother() && budget.lastHour() <= 12 && budget.total() == 200);
		budget.tick(start + 24 * Hour - 1);
		CHECK(!budget.allowsAnother());		// all of them are less than a day old
		budget.tick(start + 26 * Hour);
		CHECK(budget.allowsAnother());
	}
}

static void budgetKeepsTheLatest()
{
	WriteBudget budget;
	for(Millis now = 0; now < 40 * Minute; now += Minute)	// by the owner, so more than the limit
		budget.count(now);
	budget.tick(Hour + 30 * Minute);
	CHECK(budget.lastHour() == 9 && budget.total() == 40);
}

// ---- The whole chain

static void neverWritesByDefault()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	for(int hour = 0; hour < 24; hour++)
	{
		ControlSettings settings;
		settings.chargePower = hour * 500 - 6000;
		settings.autoLimit = 1000 + hour * 100;
		settings.saverMaxPower = 5000 + hour * 100;
		settings.chargeFloor = static_cast<uint8_t>(hour * 3);
		settings.topUpPower = hour * 100;
		if(hour % 2)
			settings.enabled = true;	// but monitoring
		else
			settings.mode = static_cast<BatteryMode>(hour / 2 % 5);	// but off
		CHECK(settings.isValid());
		bench.control.apply(settings);
		inverter.setCharge(hour * 4);
		inverter.setPower(hour % 3 * 1000 - 1000, hour % 5 * 1000 - 2000);
		bench.run(Hour);
		CHECK(bench.condition() == (hour % 2 ? Condition::Monitoring : Condition::Off));
	}
	CHECK(bench.monitor.link() == Link::Online);
	CHECK(bench.writes() == 0 && bench.monitor.writes() == 0 && bench.control.report().writesSinceStart == 0);
	SimulatedInverter untouched = sofar();
	Bench second(untouched);	// and without any call of apply()
	second.run(10 * Minute);
	CHECK(second.writes() == 0 && second.condition() == Condition::Off);
}

static void eachModeWritesOnce()
{
	ControlSettings limited = settingsFor(BatteryMode::Auto);
	limited.autoLimit = 8000;
	const struct { ControlSettings settings; int32_t lowest, highest; } cases[] = {
		{ settingsFor(BatteryMode::Auto), -16384, 16384 }, { limited, -8000, 8000 }, { settingsFor(BatteryMode::Standby), 0, 0 },
		{ charging(2500), 2500, 2500 }, { charging(-3000), -3000, -3000 }, { settingsFor(BatteryMode::BatterySaver), 0, 20000 },
		{ saverOnly(), 0, 20000 } };
	for(const auto& item : cases)
	{
		SimulatedInverter inverter = sofar();
		inverter.mirrorDelay = 5 * Minute;
		Bench bench(inverter);
		bench.control.apply(item.settings);
		CHECK(bench.writes() == 0);
		bench.run(2 * Hour);
		CHECK(bench.writes() == 1 && bench.last().is(item.lowest, item.highest) && bench.condition() == Condition::Active);
		const ControlReport report = bench.control.report();
		CHECK(report.hasWindow && report.window == (BatteryWindow{ item.lowest, item.highest }) && report.hasConfirmed);
		CHECK(report.lastWrite == WriteState::Confirmed && report.writesSinceStart == 1 && report.writesLastHour == 0);

		// The same command again and again, as a retained MQTT message does
		for(int i = 0; i < 50; i++)
		{
			bench.control.apply(item.settings);
			bench.run(3 * Second);
		}
		CHECK(bench.writes() == 1);

		// A restarted logger finds it in the inverter
		Bench again(inverter);
		again.control.apply(item.settings);
		again.run(Hour);
		CHECK(again.writes() == 1 && again.condition() == Condition::Active && !again.control.report().hasConfirmed);
	}
}

static void turningOffWritesNothing()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	for(const bool enabled : { false, true })
	{
		ControlSettings settings = settingsFor(BatteryMode::Monitor);
		settings.enabled = enabled;
		bench.control.apply(settings);
		bench.run(Hour);
		const ControlReport report = bench.control.report();
		CHECK(bench.writes() == 1 && !report.hasWindow && report.hasConfirmed && report.confirmed == (BatteryWindow{ 0, 0 }));
		CHECK(strstr(describeRest(report), "stays in force"));
	}
	bench.control.apply(settingsFor(BatteryMode::Standby));	// still there
	bench.run(Minute);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::Active);
	// Something else took over while this was off
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	inverter.setWindow(-5000, 5000);
	bench.run(Minute);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.writes() == 2 && bench.last().is(0, 0));
}

static void turningOffTakesBackAnUnsentWrite()
{
	SimulatedInverter inverter = sofar();
	Monitor monitor(inverter, detectableProfiles());
	Millis now = 0;
	monitor.start(now);
	for(; now < 60000; now += 25)
		monitor.tick(now);
	CHECK(monitor.link() == Link::Online && !monitor.cancelWrite());
	ControlWrite write;
	CHECK(SofarG3Write::passiveWindow(0, 0, write) && monitor.requestWrite(write));
	CHECK(monitor.cancelWrite() && monitor.writeState() == WriteState::Idle);
	const uint32_t before = monitor.writes();
	for(const Millis end = now + 5000; now < end; now += 25)
		monitor.tick(now);
	CHECK(monitor.writes() == before);
}

static void wrongSettingsAreRefused()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(charging(20001));
	CHECK(!bench.control.settings().enabled);
	bench.control.apply(charging(1000));
	bench.run(Minute);
	bench.control.apply(charging(-99999));
	CHECK(bench.control.settings().chargePower == 1000);
	bench.run(10 * Minute);
	CHECK(bench.writes() == 1 && bench.last().is(1000, 1000));
	ControlSettings off = charging(99999);	// "off" counts, whatever the numbers next to it
	off.enabled = false;
	bench.control.apply(off);
	CHECK(!bench.control.settings().enabled && bench.control.settings().chargePower == 1000);
	bench.run(Minute);
	CHECK(bench.condition() == Condition::Off && bench.writes() == 1);
}

static void onlyInPassiveMode()
{
	for(const uint16_t mode : std::vector<uint16_t>{ 0, 1, 2, 4, 5, 6, 7, 9 })
	{
		SimulatedInverter inverter = sofar();
		inverter.set(0x1110, { mode });
		Bench bench(inverter);
		for(const BatteryMode wanted : { BatteryMode::Auto, BatteryMode::Standby, BatteryMode::BatterySaver })
		{
			bench.control.apply(settingsFor(wanted));
			bench.run(5 * Minute);
			CHECK(bench.writes() == 0 && bench.condition() == Condition::NotPassive && !bench.control.report().hasWindow);
		}
	}
	SimulatedInverter inverter = sofar();
	inverter.refusedReads = { 0x1110 };
	Bench unknown(inverter);
	unknown.control.apply(settingsFor(BatteryMode::Standby));
	unknown.run(10 * Minute);
	CHECK(unknown.writes() == 0 && unknown.condition() == Condition::WaitingForInverter);

	inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	inverter.set(0x1110, { 0 });	// the owner changed it in the inverter's menu
	bench.run(Minute);
	bench.control.apply(charging(500));
	bench.run(10 * Minute);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::NotPassive);
	inverter.set(0x1110, { 3 });
	bench.run(Minute);
	CHECK(bench.writes() == 2 && bench.last().is(500, 500) && bench.condition() == Condition::Active);
}

static void onlyForRecognisedSofars()
{
	SimulatedInverter other = deye(), silent = sofar(), strange = sofar();
	silent.on = false;
	strange.set(0x0404, { 77 });
	const struct { SimulatedInverter* inverter; Condition condition; } cases[] = {
		{ &other, Condition::NotSupported }, { &silent, Condition::WaitingForInverter }, { &strange, Condition::WaitingForInverter } };
	for(const auto& item : cases)
		for(const BatteryMode mode : { BatteryMode::Auto, BatteryMode::Standby, BatteryMode::BatterySaver, BatteryMode::Charge })
		{
			Bench bench(*item.inverter);
			bench.control.apply(settingsFor(mode));
			bench.run(5 * Minute);
			CHECK(bench.writes() == 0 && bench.monitor.writes() == 0 && bench.condition() == item.condition);
		}
	Bench bench(other);
	bench.run(Minute);
	CHECK(bench.monitor.link() == Link::Online && !strcmp(bench.monitor.profile()->id(), "deye-3p-lv"));
	CHECK(bench.condition() == Condition::NotSupported);	// also while control is off: the page hides its settings by this
}

// The owner fixed the model. Reading goes by that, but writing needs an inverter that looks like it.
static void modelFixedByHand()
{
	const Profile* const g3 = findProfile(allProfiles(), "sofar-g3");
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.monitor.choose(g3, bench.now);
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(Minute);
		CHECK(bench.monitor.isRecognised() && bench.writes() == 1 && bench.condition() == Condition::Active);
		// Another inverter on the same plug
		inverter.on = false;
		bench.run(Minute);
		CHECK(!bench.monitor.isRecognised() && bench.monitor.choice() == g3);
		inverter.registers = deye().registers;
		inverter.on = true;
		bench.control.apply(charging(500));
		bench.run(Hour);
		CHECK(bench.monitor.link() == Link::Online && bench.writes() == 1 && bench.condition() == Condition::NotRecognised);
	}
	SimulatedInverter other = deye(), noSerial = sofar(), noState = sofar(), strange = sofar();
	noSerial.set(0x0445, std::vector<uint16_t>(8, 0));
	noState.refusedReads = { 0x0404 };	// only half of the fingerprint
	strange.set(0x0404, { 77 });
	for(SimulatedInverter* inverter : { &other, &noSerial, &noState, &strange })
	{
		Bench bench(*inverter);
		bench.monitor.choose(g3, bench.now);
		ControlWrite order;
		for(const BatteryMode mode : { BatteryMode::Auto, BatteryMode::Charge, BatteryMode::Standby, BatteryMode::BatterySaver })
		{
			bench.control.apply(settingsFor(mode));
			bench.run(10 * Minute);
			CHECK(bench.monitor.link() == Link::Online && !bench.monitor.isRecognised() && bench.condition() == Condition::NotRecognised);
			CHECK(!bench.storage.request(StorageMode::SelfUse));
			CHECK(SofarG3Write::passiveWindow(0, 0, order) && !bench.monitor.requestWrite(order));	// not even directly
		}
		CHECK(bench.writes() == 0 && bench.monitor.writes() == 0);
	}
}

static void fixedModelStaysFixed()
{
	const Profile* const g3 = findProfile(allProfiles(), "sofar-g3");
	SimulatedInverter inverter = deye();
	inverter.on = false;
	Bench bench(inverter);
	bench.monitor.choose(g3, bench.now);
	bench.run(3 * Hour);
	CHECK(bench.monitor.link() == Link::Silent && bench.monitor.choice() == g3 && !bench.monitor.profile());
	inverter = sofar();
	bench.run(2 * Minute);
	CHECK(bench.monitor.link() == Link::Online && bench.monitor.profile() == g3);
}

static std::string storedChoice(const Profile* choice)
{
	char buffer[LongestLine];
	Text text(buffer, sizeof(buffer));
	writeChoice(choice, text);
	CHECK(text.fits());
	return buffer;
}

static void storedModelIsStrict()
{
	const Profile* const g3 = findProfile(allProfiles(), "sofar-g3");
	const Profile* choice = g3;
	CHECK(parseChoice(storedChoice(nullptr).c_str(), allProfiles(), choice) && !choice);
	for(const Profile* profile : allProfiles())
		CHECK(parseChoice(storedChoice(profile).c_str(), allProfiles(), choice) && choice == profile);
	const std::string line = storedChoice(g3);
	CHECK(line.find("1 sofar-g3 ") == 0 && line.back() == '\n');
	const auto isRefused = [&](const std::string& text)
	{
		choice = g3;
		return !parseChoice(text.c_str(), allProfiles(), choice) && !choice;
	};
	for(size_t length = 0; length < line.size(); length++)
		CHECK(isRefused(line.substr(0, length)));
	for(size_t i = 0; i < line.size(); i++)
		for(int value = 1; value < 256; value++)
		{
			std::string damaged = line;
			damaged[i] = static_cast<char>(value);
			CHECK(damaged == line || isRefused(damaged));
		}
	CHECK(isRefused(line + line) && isRefused(std::string(5000, '1')) && isRefused("sofar-g3") && isRefused("1 sofar-g3\n"));
	CHECK(!parseChoice(line.c_str(), ProfileList(), choice) && !choice);	// a model this firmware does not know
	// Once the table of an inverter could be chosen by its own name
	char buffer[LongestLine];
	Text old(buffer, sizeof(buffer));
	old.add("1 deye-p3");
	endLine(old, buffer);
	CHECK(parseChoice(buffer, allProfiles(), choice) && !strcmp(choice->id(), "deye-3p-lv"));
}

static void waitsForTheWindow()
{
	SimulatedInverter inverter = sofar();
	inverter.refusedReads = { 0x1187 };
	Bench bench(inverter);
	bench.run(20 * Second);
	CHECK(bench.monitor.link() == Link::Online);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(58 * Second);
	CHECK(bench.writes() == 0 && bench.condition() == Condition::WaitingForInverter);
	bench.run(5 * Second);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::Active);
}

static void changingModesWritesOnceEach()
{
	SimulatedInverter inverter = sofar();
	inverter.mirrorDelay = 5 * Minute;
	Bench bench(inverter);
	const auto change = [&](const ControlSettings& settings, int32_t lowest, int32_t highest)
	{
		const size_t before = bench.writes();
		bench.control.apply(settings);
		bench.run(2 * Minute);
		CHECK(bench.writes() == before + 1 && bench.last().is(lowest, highest) && bench.condition() == Condition::Active);
	};
	change(saverOnly(), 0, 20000);
	change(charging(2500), 2500, 2500);		// not 0 W in between
	change(settingsFor(BatteryMode::BatterySaver), 0, 20000);
	change(settingsFor(BatteryMode::Auto), -16384, 16384);
	ControlSettings smaller = saverOnly();
	smaller.saverMaxPower = 6000;
	change(smaller, 0, 6000);
	smaller.saverMaxPower = 5000;
	change(smaller, 0, 5000);
	bench.run(Hour);
	CHECK(bench.writes() == 6);
}

static void linkRecovery()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Auto));
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	const auto night = [&]()
	{
		inverter.on = false;
		bench.run(20 * Minute);
		CHECK(bench.condition() == Condition::WaitingForInverter);
		inverter.on = true;
		bench.run(3 * Minute);
		CHECK(bench.condition() == Condition::Active);
	};
	night();
	CHECK(bench.writes() == 1);		// it kept the window
	inverter.on = false;
	inverter.setWindow(0, 0);		// it forgot the window
	night();
	CHECK(bench.writes() == 2 && bench.last().is(-16384, 16384));
	bench.run(Hour);
	CHECK(bench.writes() == 2);
	// Still showing the window from before, minutes after a change
	inverter.mirrorDelay = 5 * Minute;
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(10 * Second);
	CHECK(bench.writes() == 3);
	inverter.on = false;
	bench.run(20 * Second);
	bench.control.apply(settingsFor(BatteryMode::Auto));
	inverter.on = true;
	bench.run(Minute);
	CHECK(bench.writes() == 4 && bench.last().is(-16384, 16384));
}

static void unknownChargeDecidesNothing()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0x0604, { 0, 0, 0, 0, 0 });	// no battery answers, and its charge reads 0
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::BatterySaver));
	bench.run(Hour);
	CHECK(bench.writes() == 0 && bench.condition() == Condition::WaitingForInverter);
	inverter.set(0x0604, { 5120, 0, 0, 25, 70 });
	bench.run(Minute);
	CHECK(bench.writes() == 1 && bench.last().is(0, 20000));
	inverter.set(0x0604, { 0, 0, 0, 0, 0 });
	bench.run(Hour);
	CHECK(bench.writes() == 1 && bench.strategy() == SaverStrategy::Window);
	inverter.set(0x0604, { 5120, 0, 0, 25, 50 });
	bench.run(Minute);
	CHECK(bench.writes() == 2 && bench.last().is(2000, 20000) && bench.strategy() == SaverStrategy::TopUp);
	inverter.set(0x0604, { 0, 0, 0, 0, 0 });	// and does not end one either
	bench.run(Hour);
	CHECK(bench.writes() == 2 && bench.strategy() == SaverStrategy::TopUp);
	inverter.set(0x0604, { 5120, 0, 0, 25, 101 });	// nonsense
	bench.run(Hour);
	CHECK(bench.writes() == 2);
}

static void topUpFromFloorToTarget()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::BatterySaver));
	const auto at = [&](int charge, size_t writes, int32_t lowest, SaverStrategy strategy)
	{
		inverter.setCharge(charge);
		bench.run(Minute);
		CHECK(bench.writes() == writes && bench.last().is(lowest, 20000) && bench.strategy() == strategy);
	};
	at(75, 1, 0, SaverStrategy::Window);
	at(61, 1, 0, SaverStrategy::Window);
	at(60, 2, 2000, SaverStrategy::TopUp);
	at(70, 2, 2000, SaverStrategy::TopUp);
	at(84, 2, 2000, SaverStrategy::TopUp);
	at(85, 3, 0, SaverStrategy::Window);
	at(80, 3, 0, SaverStrategy::Window);
	// New limits count at once
	ControlSettings settings = settingsFor(BatteryMode::BatterySaver);
	settings.chargeFloor = 80;
	settings.chargeTarget = 90;
	settings.topUpPower = 3000;
	bench.control.apply(settings);
	at(80, 4, 3000, SaverStrategy::TopUp);
	settings.topUpPower = 0;	// from the sun only
	bench.control.apply(settings);
	at(80, 5, 0, SaverStrategy::Window);
	// Two batteries count with their average
	inverter.set(0x060B, { 5120, 0, 0, 25, 99 });
	bench.run(Minute);
	settings.topUpPower = 1000;
	settings.chargeTarget = 89;
	bench.control.apply(settings);
	at(81, 5, 0, SaverStrategy::Window);
	at(60, 6, 1000, SaverStrategy::TopUp);
}

static void topUpWithFixedPower()
{
	SimulatedInverter inverter = sofar();
	inverter.refuseWindows = true;
	inverter.setCharge(58);
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::BatterySaver));
	bench.run(2 * Minute);
	CHECK(bench.writes() == 4 && bench.last().is(2000, 2000) && bench.condition() == Condition::Active);
	CHECK(bench.strategy() == SaverStrategy::TopUp && bench.control.report().reason == Reason::None);
}

static void refusedWindowStartsTheLoop()
{
	SimulatedInverter inverter = sofar();
	inverter.refuseWindows = true;
	inverter.setPower(600, 0);
	Bench bench(inverter);
	bench.control.apply(saverOnly());
	bench.run(40 * Second);
	CHECK(bench.writes() == 4 && bench.last().is(600, 600) && bench.strategy() == SaverStrategy::Loop);
	for(size_t i = 0; i < 3 && i < bench.writes(); i++)
		CHECK(inverter.writes[i].is(0, 20000));
	bench.control.apply(charging(2500));
	bench.run(Minute);
	CHECK(bench.writes() == 5 && bench.last().is(2500, 2500));
}

static void ignoredWindowStartsTheLoop()
{
	for(const bool discharging : { false, true })
	{
		SimulatedInverter inverter = sofar();
		inverter.setPower(discharging ? 0 : 600, discharging ? -500 : 0);
		Bench bench(inverter);
		bench.control.apply(saverOnly());
		bench.run(40 * Second);
		CHECK(bench.writes() == 1 && bench.last().is(0, 20000) && bench.strategy() == SaverStrategy::Window);
		bench.run(40 * Second);
		CHECK(bench.writes() == 2 && bench.strategy() == SaverStrategy::Loop);
		CHECK(discharging ? bench.last().is(0, 0) : bench.last().is(600, 600));
	}
	SimulatedInverter full = sofar();
	full.setCharge(97);
	full.setPower(600, 0);
	Bench bench(full);
	bench.control.apply(saverOnly());
	bench.run(Hour);
	CHECK(bench.writes() == 1 && bench.strategy() == SaverStrategy::Window);
}

static void refusedThreeTimesStops()
{
	SimulatedInverter inverter = sofar();
	inverter.refuseAll = true;
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Hour);
	CHECK(bench.writes() == 3 && bench.condition() == Condition::Stopped && bench.control.report().reason == Reason::Refused);
	CHECK(bench.control.report().lastWrite == WriteState::Refused && strstr(describe(Reason::Refused), "refused"));
	inverter.refuseAll = false;
	bench.run(Hour);
	CHECK(bench.writes() == 3);
	bench.control.apply(settingsFor(BatteryMode::Standby));		// the same settings again are enough
	bench.run(Minute);
	CHECK(bench.writes() == 4 && bench.condition() == Condition::Active);

	inverter.setPower(600, 0);
	bench.run(Minute);
	inverter.refuseAll = true;	// the saver tries its window, then a fixed power
	bench.control.apply(saverOnly());
	bench.run(Hour);
	CHECK(bench.writes() == 10 && bench.condition() == Condition::Stopped);
}

static void lostRepliesHaveLimits()
{
	for(const bool carriedOut : { true, false })
	{
		SimulatedInverter inverter = sofar();
		(carriedOut ? inverter.loseReplies : inverter.loseRequests) = 1000;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(2 * Hour);
		CHECK(bench.monitor.link() == Link::Online);
		CHECK(bench.writes() == 5 && bench.condition() == Condition::Stopped && bench.control.report().reason == Reason::NoAnswer);
		CHECK(bench.control.report().lastWrite == WriteState::Unconfirmed && !bench.control.report().hasConfirmed);
		const uint64_t gaps[] = { 5000, 10000, 20000, 40000 };
		for(size_t i = 0; i < 4 && i + 1 < bench.writes(); i++)
		{
			const uint64_t gap = inverter.writes[i + 1].at - inverter.writes[i].at;
			CHECK(gap >= gaps[i] && gap <= gaps[i] + 3500);
		}
		inverter.loseReplies = inverter.loseRequests = 0;
		inverter.on = false;
		bench.run(5 * Minute);
		inverter.on = true;
		bench.run(5 * Minute);
		CHECK(bench.writes() == (carriedOut ? 5u : 6u) && bench.condition() == Condition::Active);	// it finds the window there, or not
	}
	for(const int lost : { 1, 4 })
	{
		SimulatedInverter inverter = sofar();
		inverter.loseRequests = lost;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(10 * Minute);
		CHECK(bench.writes() == static_cast<size_t>(lost) + 1 && bench.condition() == Condition::Active);
		bench.control.apply(charging(100));
		bench.run(10 * Minute);
		CHECK(bench.writes() == static_cast<size_t>(lost) + 2);
	}
}

// Neither the same command over and over nor new measurements start the tries again
static void retriesAreNotRestarted()
{
	SimulatedInverter inverter = sofar();
	inverter.loseReplies = 1000;
	Bench bench(inverter);
	for(int i = 0; i < 30; i++)
	{
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(2 * Second);
	}
	CHECK(bench.writes() == 4);	// the fifth comes after 80 seconds

	SimulatedInverter loop = sofar();
	loop.refuseWindows = true;
	loop.setPower(600, 0);
	Bench second(loop);
	second.control.apply(saverOnly());
	second.run(Minute);
	CHECK(second.writes() == 4 && second.last().is(600, 600));
	loop.loseReplies = 1000;
	for(int i = 0; i < 100; i++)
	{
		loop.setPower(i ? 1000 : -2000, 600);
		second.run(7 * Second);
	}
	CHECK(second.writes() == 9 && second.control.report().reason == Reason::NoAnswer);
	for(size_t i = 4; i < second.writes(); i++)
		CHECK(loop.writes[i].values == loop.writes[4].values);
}

// Clouds every other minute must not use up the writes and stop everything
static void nervousLoopSlowsDown()
{
	SimulatedInverter inverter = sofar();
	inverter.living = true;
	inverter.refuseWindows = true;
	inverter.capacity = 1000000;
	inverter.sun = [](double hour) { return static_cast<int>(hour * 60) % 4 < 2 ? 6000.0 : 300.0; };
	inverter.use = [](double) { return 500.0; };
	Bench bench(inverter);
	bench.control.apply(saverOnly());
	for(int hour = 0; hour < 30; hour++)
	{
		bench.run(Hour);
		CHECK(bench.condition() == Condition::Active && bench.control.report().writesLastHour <= 12);
	}
	printf("software loop with clouds every other minute: %zu writes in 30 hours\n", bench.writes());
	CHECK(bench.writes() > 100 && bench.writes() <= 1 + 150 + 6 * 10);	// the owner's, a day, and the hours after it
}

// Back to the window before, while nobody knows whether the change arrived
static void lostReplyThenBack()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	inverter.loseReplies = 1;
	bench.control.apply(charging(3000));
	bench.run(3 * Second);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.writes() == 3 && bench.last().is(0, 0) && inverter.highest == 0);
}

static void lateReplies()
{
	for(const Millis lateness : { Millis(700), Millis(1500), Millis(4000) })
	{
		SimulatedInverter inverter = sofar();
		inverter.answerLate = 1;
		inverter.lateness = lateness;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(10 * Minute);
		CHECK(bench.writes() == (lateness < ModbusClient::Timeout ? 1u : 2u) && bench.condition() == Condition::Active);
		CHECK(bench.monitor.link() == Link::Online);
	}
}

static void inverterDisappearsDuringAWrite()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(Minute);
	inverter.loseReplies = 1;
	bench.control.apply(settingsFor(BatteryMode::Standby));
	while(!bench.writes())
		bench.run(Second);
	inverter.on = false;
	bench.run(Hour);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::WaitingForInverter);
	inverter.on = true;
	bench.run(5 * Minute);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::Active);
	// Turned off with a write handed over but not sent: it is taken back
	bench.control.apply(charging(100));
	bench.run(Second);
	bench.control.apply(ControlSettings());
	bench.run(Hour);
	CHECK(bench.writes() == 1 && bench.condition() == Condition::Off);
}

// The Sofar profile, which also reads the passive timeout
class SofarWithTimeout final : public Profile
{
public:
	const char* id() const override { return "sofar-g3"; }
	const char* name() const override { return sofar.name(); }
	Span<RegisterRange> fingerprint() const override { return sofar.fingerprint(); }
	bool recognise(const RegisterStore& registers, Identity& identity) const override { return sofar.recognise(registers, identity); }
	Span<Block> blocks() const override
	{
		static const Block Blocks[] = {
			{ { FunctionCode::ReadHolding, 0x0484, 44 }, Period::Fast, 0 },
			{ { FunctionCode::ReadHolding, 0x0604, 14 }, Period::Fast, 0 },
			{ { FunctionCode::ReadHolding, 0x1110, 1 }, Period::Slow, 0 },
			{ { FunctionCode::ReadHolding, 0x1184, 2 }, Period::Slow, 0 },
			{ { FunctionCode::ReadHolding, 0x1187, 6 }, Period::Slow, 0 },
		};
		return Blocks;
	}
	Span<Sensor> sensors() const override { return sofar.sensors(); }
	void readStatus(const RegisterStore& registers, Status& status) const override { sofar.readStatus(registers, status); }
	const BatteryPort* battery() const override { return sofar.battery(); }
	bool takes(const ControlWrite& write) const override { return sofar.takes(write); }

private:
	SofarG3 sofar;
};

static const SofarWithTimeout withTimeout;
static const Profile* const OnlyWithTimeout[] = { &withTimeout };

// What the logger repeats by itself. The first write is the owner's and does not count.
static void tooManyWritesStop()
{
	const struct { uint16_t seconds; Millis until; size_t writes; } cases[] = { { 300, 3 * Hour, 21 }, { 720, 30 * Hour, 201 } };
	for(const auto& item : cases)
	{
		SimulatedInverter inverter = sofar();
		inverter.set(0x1184, { item.seconds });
		Bench bench(inverter, 0, OnlyWithTimeout);
		bench.control.apply(charging(500));
		bench.run(item.until);
		CHECK(bench.writes() == item.writes && bench.condition() == Condition::Stopped && bench.control.report().reason == Reason::TooManyWrites);
		bench.run(5 * Hour);
		CHECK(bench.writes() == item.writes && bench.condition() == Condition::Stopped);	// also when there would be room again
		bench.control.apply(charging(120));
		bench.run(Minute);
		CHECK(bench.writes() == item.writes + 1 && bench.condition() == Condition::Active);
	}
}

static void repeatsWithinThePassiveTimeout()
{
	const struct { uint16_t seconds; size_t writes; } cases[] = { { 0, 1 }, { 3600, 9 }, { 21600, 2 } };
	for(const auto& item : cases)
		for(const Millis start : { Millis(0), Millis(0) - 2 * Hour })
		{
			SimulatedInverter inverter = sofar();
			inverter.set(0x1184, { item.seconds });
			Bench bench(inverter, start, OnlyWithTimeout);
			bench.control.apply(settingsFor(BatteryMode::Standby));
			bench.run(4 * Hour + 20 * Minute);
			CHECK(bench.writes() == item.writes && bench.condition() == Condition::Active);
			for(size_t i = 1; i < bench.writes(); i++)
				CHECK(inverter.writes[i].at - inverter.writes[i - 1].at < item.seconds * 600ull);
		}
	// The shortest timeout needs 24 writes an hour, which is more than the limit allows
	SimulatedInverter inverter = sofar();
	inverter.set(0x1184, { 300 });
	Bench bench(inverter, 0, OnlyWithTimeout);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(2 * Hour);
	CHECK(bench.writes() == 21 && bench.control.report().reason == Reason::TooManyWrites);	// and the owner's own one
	// In the loop, 0 W is repeated for ten minutes only
	SimulatedInverter night = sofar();
	night.set(0x1184, { 600 });
	night.refuseWindows = true;
	night.setPower(-400, 0);
	Bench loop(night, 0, OnlyWithTimeout);
	loop.control.apply(saverOnly());
	loop.run(3 * Hour);
	CHECK(loop.strategy() == SaverStrategy::Loop && loop.writes() >= 4 && loop.writes() <= 6 && loop.last().is(0, 0));
}

// A sunny day with passing clouds, and a kettle now and then
static double sunnyDay(double hour)
{
	const double day = hour - 24 * static_cast<int>(hour / 24);
	if(day < 6 || day > 20)
		return 0;
	const double half = (day - 13) / 7, clear = 9000 * (1 - half * half);
	const int minute = static_cast<int>(day * 60);
	return minute % 47 < 6 ? clear * 0.25 : clear;
}

static double busyHouse(double hour)
{
	const int minute = static_cast<int>(hour * 60);
	return 450 + (minute % 40 < 15 ? 150 : 0) + (minute % 173 < 4 ? 2100 : 0) + (minute % 7) * 20;
}

struct Day { size_t writes; double charge; ControlReport report; };

static Day liveADay(SimulatedInverter::Obeys obeys, bool refuseWindows, const ControlSettings& settings, double charge, Millis start)
{
	SimulatedInverter inverter = sofar();
	inverter.living = true;
	inverter.obeys = obeys;
	inverter.refuseWindows = refuseWindows;
	inverter.mirrorDelay = 3 * Minute;
	inverter.sun = sunnyDay;
	inverter.use = busyHouse;
	inverter.setCharge(static_cast<int>(charge));
	Bench bench(inverter, start);
	bench.control.apply(settings);
	size_t withoutConfirmation = 0;
	for(int minute = 0; minute < 24 * 60; minute++)
	{
		bench.run(Minute);
		withoutConfirmation += bench.condition() != Condition::Active;
		CHECK(bench.condition() != Condition::Stopped);
		CHECK(inverter.battery > -1);
	}
	CHECK(withoutConfirmation < 30);
	if(getenv("SHOW_WRITES"))
		for(const RecordedWrite& write : inverter.writes)
			printf("  %6.3f h: %d to %d W\n", static_cast<double>(write.at) / Hour, write.lowest(), write.highest());
	return { bench.writes(), inverter.charge, bench.control.report() };
}

static void wholeDays()
{
	using Obeys = SimulatedInverter::Obeys;
	const ControlSettings saver = settingsFor(BatteryMode::BatterySaver);
	Day day = liveADay(Obeys::All, false, saver, 70, 0);
	printf("battery saver, a day: %zu writes, charge 70%% -> %.0f%%\n", day.writes, day.charge);
	CHECK(day.writes == 1 && day.charge > 95 && day.report.strategy == SaverStrategy::Window);
	day = liveADay(Obeys::All, false, saver, 70, Millis(0) - 12 * Hour);
	printf("battery saver, a day with the clock wrapping at noon: %zu writes\n", day.writes);
	CHECK(day.writes == 1);
	day = liveADay(Obeys::All, false, saver, 55, 0);
	printf("battery saver, a day that starts with a top-up: %zu writes, charge 55%% -> %.0f%%\n", day.writes, day.charge);
	CHECK(day.writes == 2 && day.charge > 95);	// the top-up and the end of it
	day = liveADay(Obeys::Nothing, false, saver, 65, 0);
	printf("inverter that confirms and does nothing, a day: %zu writes\n", day.writes);
	CHECK(day.writes <= 20);
	for(const bool refuse : { false, true })
		for(const Millis start : { Millis(0), Millis(0) - 12 * Hour })
		{
			day = liveADay(Obeys::OnlyFixedPower, refuse, saver, 20 + 45, start);
			printf("software loop, inverter %s the window, a day%s: %zu writes, charge 65%% -> %.0f%%\n", refuse ? "refuses" : "ignores",
				start ? " with the clock wrapping" : "", day.writes, day.charge);
			CHECK(day.report.strategy == SaverStrategy::Loop && day.writes <= 150 && day.charge > 85);
		}
}

static void clockWrapsInEveryMode()
{
	for(const BatteryMode mode : { BatteryMode::Auto, BatteryMode::Standby, BatteryMode::BatterySaver })
		for(const Millis before : { 5 * Second, 30 * Second, 90 * Second, 15 * Minute })
		{
			SimulatedInverter inverter = sofar();
			inverter.loseReplies = 2;
			Bench bench(inverter, Millis(0) - before);
			bench.control.apply(settingsFor(mode));
			bench.run(2 * Hour);
			CHECK(bench.writes() == 3 && bench.condition() == Condition::Active && bench.monitor.link() == Link::Online);
		}
}

static void everythingHasText()
{
	for(int i = 0; i <= static_cast<int>(Condition::Stopped); i++)
		CHECK(strlen(describe(static_cast<Condition>(i))) >= 3);
	for(int i = 1; i <= static_cast<int>(Reason::ChangedMeanwhile); i++)
		CHECK(strlen(describe(static_cast<Reason>(i))) > 5);
	CHECK(!strcmp(strategyName(SaverStrategy::None), "none") && !strcmp(strategyName(SaverStrategy::TopUp), "topup"));
	CHECK(!strcmp(strategyName(SaverStrategy::Hold), "hold"));
	CHECK(!strcmp(strategyName(SaverStrategy::Window), "window") && !strcmp(strategyName(SaverStrategy::Loop), "loop"));
}

// ---- Commands, storing, reports

static void commandsAreExact()
{
	ControlSettings settings;
	const auto good = [&](const char* key, const char* value) { return applyCommand(key, value, settings); };
	CHECK(good("control", "on") && settings.enabled && good("control", "off") && !settings.enabled);
	for(const char* name : { "auto", "battery_saver", "charge", "standby", "monitor" })
		CHECK(good("battery_mode", name) && !strcmp(modeName(settings.mode), name));
	CHECK(good("charge_power", "2500") && settings.chargePower == 2500 && good("charge_power", "-20000") && settings.chargePower == -20000);
	CHECK(good("auto_limit", "100") && settings.autoLimit == 100 && good("saver_max_power", "6000") && settings.saverMaxPower == 6000);
	CHECK(good("top_up_power", "0") && settings.topUpPower == 0 && good("top_up_power", "6000") && settings.topUpPower == 6000);
	CHECK(good("charge_floor", "80") && settings.chargeFloor == 80 && good("charge_target", "100") && settings.chargeTarget == 100);
	const ControlSettings before = settings;
	const struct { const char* key; const char* value; } wrong[] = { { "control", "ON" }, { "control", "1" }, { "control", "" },
		{ "control", "on " }, { "battery_mode", "chargeX" }, { "battery_mode", "" }, { "charge_power", "20001" }, { "charge_power", "-20001" },
		{ "charge_power", "" }, { "charge_power", "-" }, { "charge_power", "12abc" }, { "charge_power", "+5" }, { "charge_power", " 5" },
		{ "charge_power", "5 " }, { "charge_power", "1.5" }, { "charge_power", "1e3" }, { "charge_power", "0x10" }, { "charge_power", "--5" },
		{ "charge_power", "4294967296" }, { "charge_power", "99999999999999999999" }, { "auto_limit", "99" }, { "saver_max_power", "5999" },
		{ "top_up_power", "6001" }, { "charge_floor", "96" }, { "charge_floor", "-1" }, { "charge_floor", "256" }, { "charge_floor", "336" },
		{ "charge_target", "84" }, { "charge_target", "101" }, { "charge_target", "356" }, { "Charge_power", "5" }, { "mode", "auto" },
		{ "", "5" }, { "storage_mode", "passive" }, { nullptr, "5" }, { "charge_power", nullptr } };
	for(const auto& item : wrong)
		CHECK(!good(item.key, item.value) && settings == before);
	settings = ControlSettings();	// 60 and 85
	CHECK(good("charge_floor", "80") && !good("charge_floor", "81") && settings.chargeFloor == 80 && settings.chargeTarget == 85);

	StorageMode mode = StorageMode::Timing;
	for(const StorageModeName& known : storageModeNames())
		CHECK(parseStorageMode(known.name, mode) && mode == known.mode);
	CHECK(storageModeNames().size() == 6);
	// Home Assistant is offered the same ones
	std::string options;
	for(const StorageModeName& known : storageModeNames())
		options += (options.empty() ? "\"" : ",\"") + std::string(known.name) + "\"";
	const Span<ControlEntity> entities = allProfiles()[0]->controlEntities();
	CHECK(entities.size() && entities[0].more == ",\"ops\":[" + options + "]");
	mode = StorageMode::Timing;
	for(const char* name : { "off_grid", "generator", "5", "", "Passive", "passive " })
		CHECK(!parseStorageMode(name, mode));
	CHECK(!parseStorageMode(nullptr, mode) && mode == StorageMode::Timing);
}

static std::string stored(const ControlSettings& settings)
{
	char buffer[128];
	Text text(buffer, sizeof(buffer));
	writeSettings(settings, text);
	CHECK(text.fits());
	return buffer;
}

static void storedSettingsAreStrict()
{
	ControlSettings longest = charging(-20000);
	longest.mode = BatteryMode::BatterySaver;
	longest.chargeTarget = 100;
	longest.topUpPower = 20000;
	for(const ControlSettings& settings : { ControlSettings(), longest, charging(-1), settingsFor(BatteryMode::Auto), saverOnly() })
	{
		ControlSettings back = charging(77);
		CHECK(parseSettings(stored(settings).c_str(), back) && back == settings);
	}
	CHECK(stored(longest).find("1 1 battery_saver -20000 16384 20000 60 100 20000 ") == 0 && stored(longest).back() == '\n');
	const std::string line = stored(longest);
	const auto isRefused = [](const std::string& text)
	{
		ControlSettings back = charging(77);
		return !parseSettings(text.c_str(), back) && back == ControlSettings();
	};
	for(size_t length = 0; length < line.size(); length++)
		CHECK(isRefused(line.substr(0, length)));
	for(size_t i = 0; i < line.size(); i++)
		for(int value = 1; value < 256; value++)
		{
			std::string damaged = line;
			damaged[i] = static_cast<char>(value);
			CHECK(damaged == line || isRefused(damaged));
		}
	for(const std::string& text : { std::string("\n"), line + " ", line + line, " " + line, std::string("1 1 charge\n"), std::string(5000, 'x'), std::string(5000, ' ') })
		CHECK(isRefused(text));
	ControlSettings back = charging(77);
	CHECK(!parseSettings(nullptr, back) && !back.enabled);
	// Right checksum, but out of range
	std::string text = "1 1 charge 99999 16384 20000 60 85 2000";
	char check[8];
	snprintf(check, sizeof(check), " %04x\n", modbusCrc(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
	CHECK(isRefused(text + check));
}

static std::string reportOf(const Bench& bench)
{
	char buffer[1280];	// of sendControl() in drv_inverter_web.cpp
	Text text(buffer, sizeof(buffer));
	bench.all.writeReport(text);
	CHECK(text.fits());
	if(getenv("SHOW_JSON"))
		printf("JSON %s\n", buffer);
	return buffer;
}

// Checks what Home Assistant is told about each control. Returns their keys
static std::set<std::string> announcedBy(const Bench& bench)
{
	const Profile& profile = *bench.monitor.profile();
	std::set<std::string> keys;
	for(size_t i = 0; i < controlEntityCount(profile); i++)
	{
		if(!controlEntityIsOffered(profile, bench.control.settings(), i))
			continue;
		char buffer[1792];
		Text text(buffer, sizeof(buffer));
		writeControlDiscovery(bench.monitor, i, { "dev1", "My \"solar\"", "base/topic", "1.2.3", "http://192.168.1.2" }, text);
		const std::string json = buffer, key = controlEntityKey(profile, i), component = controlEntityComponent(profile, i);
		CHECK(text.fits() && text.length() < 1400 && keys.insert(key).second);
		CHECK(json.find("\"uniq_id\":\"dev1_control_" + key + "\"") != std::string::npos);
		const std::string expected = findSetting(profile.settings(), key.c_str()) ? "settings" : key.find("_rule_") != std::string::npos ? "rules" : "control";
		CHECK(json.find("\"stat_t\":\"~/inverter/" + expected + "\"") != std::string::npos);
		CHECK((json.find("\"cmd_t\":\"~/inverter/set/" + key + "\"") != std::string::npos) == (component != "sensor"));
		if(getenv("SHOW_JSON"))
			printf("JSON %s\n", buffer);
	}
	return keys;
}

// Whatever a profile lets its owner change can be changed from Home Assistant, too
static void everySettingIsAnnounced()
{
	SimulatedInverter inverter = deye();
	inverter.set(142, { 0, 8000, 0, 1, 0xFF });
	inverter.set(178, { 0x0030 });
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(2 * Minute);
	const Profile& profile = *bench.monitor.profile();
	const std::set<std::string> keys = announcedBy(bench);
	CHECK(profile.settings().size() == 33 && keys.size() == 35 && keys.count("setting_request") && keys.count("reading_interval"));
	const std::set<std::string> switches = { "sell_solar", "slots", "grid_shaving", "gen_shaving" }, selects = { "inverter_mode" };
	for(size_t i = 0; i < profile.settings().size(); i++)
	{
		const Setting& setting = profile.settings()[i];
		const std::string component = controlEntityComponent(profile, i);
		CHECK(keys.count(setting.key) && (component == "switch") == (switches.count(setting.key) != 0));
		CHECK(!selects.count(setting.key) || component == "select");
		CHECK(controlEntityIsKnown(bench.monitor, i) == (std::string(setting.key) != "gen_shaving"));	// its bits say neither on nor off
	}
	char buffer[1792];
	Text text(buffer, sizeof(buffer));
	writeSettingValues(bench.monitor, text);
	const std::string values = buffer;
	CHECK(text.fits() && values.find("{\"inverter_mode\":\"Export first\",") == 0 && values.find(",\"sell_power\":8000,") != std::string::npos);
	CHECK(values.find("\"slots_days\":\"1234567\"") != std::string::npos && values.find("\"grid_shaving\":\"On\"") != std::string::npos && values.find("gen_shaving\"") == std::string::npos);
	if(getenv("SHOW_JSON"))
		printf("JSON %s\n", buffer);
}

// As a real Sofar did it: the next rule is refused now and then, and shown when asked again
static void refusedChoiceIsAskedAgain()
{
	scheduleWritesAllowed = true;
	SimulatedInverter inverter = sofar();
	inverter.refusal = 4;
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	inverter.refuseNext = 2;
	CHECK(bench.schedule.showTimeOfUse(1));
	bench.run(30 * Second);
	CHECK(bench.writes() == 3 && bench.schedule.result() == ChangeResult::Done);
	inverter.refuseNext = 3;
	CHECK(bench.schedule.showTimeOfUse(2));
	bench.run(5 * Minute);
	CHECK(bench.writes() == 6 && bench.schedule.result() == ChangeResult::Refused && reportOf(bench).find("\"refusal\":4") != std::string::npos);
	inverter.refuseNext = 1;	// a change is not repeated, unless the inverter was only busy
	CHECK(bench.schedule.change(PeakShaving{ 4000, 4000 }));
	bench.run(5 * Minute);
	CHECK(bench.writes() == 7 && bench.schedule.result() == ChangeResult::Refused);
	inverter.refusal = 6;
	inverter.refuseNext = 1;
	CHECK(bench.schedule.change(PeakShaving{ 4000, 4500 }));
	bench.run(5 * Minute);
	CHECK(bench.writes() == 9 && bench.schedule.result() == ChangeResult::Done);
	CHECK(commandSchedule("peak_shaving_sell", "4700", bench.schedule));
	bench.run(5 * Minute);
	PeakShaving limits;
	CHECK(bench.schedule.stored(limits) && limits.buy == 4000 && limits.sell == 4700 && !commandSchedule("peak_shaving_buy", "99", bench.schedule));
	scheduleWritesAllowed = false;
}

static void reportsAreJson()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	CHECK(reportOf(bench) == "{\"enabled\":false,\"mode\":\"monitor\",\"charge_power\":0,\"auto_limit\":16384,\"saver_max_power\":20000,"
		"\"charge_floor\":60,\"charge_target\":85,\"top_up_power\":2000,\"reading_interval\":5,\"condition\":\"off\",\"text\":\"Off. A battery window written before "
		"stays in force\",\"writes_hour\":0,\"writes\":0}");
	bench.control.apply(settingsFor(BatteryMode::BatterySaver));
	bench.run(Minute);
	std::string report = reportOf(bench);
	for(const char* part : { "\"enabled\":true", "\"mode\":\"battery_saver\"", "\"condition\":\"active\"", "\"text\":\"Active\"",
		"\"strategy\":\"window\"", "\"lowest\":0,\"highest\":20000", "\"writes_hour\":1,\"writes\":1", "\"passive_timeout_s\":0", "\"storage_mode\":\"passive\"",
		"\"modes\":[\"monitor\",\"auto\",\"battery_saver\",\"charge\",\"standby\"]", "\"fields\":[\"charge_power\",\"auto_limit\",\"saver_max_power\",\"charge_floor\",\"charge_target\",\"top_up_power\"]",
		"\"storage_modes\":[\"self_use\",\"time_of_use\",\"timing\",\"passive\",\"peak_shaving\",\"export_first\"]" })
		CHECK(report.find(part) != std::string::npos);
	CHECK(report.find("reason") == std::string::npos && report.find("storage_request") == std::string::npos);
	CHECK(report.find("timeout_action") == std::string::npos);	// nothing follows when there is no timeout
	const struct { uint16_t action; const char* part; } actions[] = { { 0, "\"passive_timeout_s\":3600,\"timeout_action\":\"standby\"" },
		{ 1, "\"passive_timeout_s\":3600,\"timeout_action\":\"previous\"" }, { 7, "\"passive_timeout_s\":3600,\"storage_mode\"" } };
	for(const auto& item : actions)
	{
		inverter.set(0x1184, { 3600, item.action });
		bench.run(Minute);
		CHECK(reportOf(bench).find(item.part) != std::string::npos);
	}
	inverter.set(0x1184, { 0, 0 });
	inverter.refuseAll = true;
	bench.control.apply(charging(1000));
	bench.run(Minute);
	report = reportOf(bench);
	CHECK(report.find("\"condition\":\"stopped\"") != std::string::npos && report.find("\"reason\":\"refused\"") != std::string::npos);
	CHECK(report.find("stays in force. The inverter refused") != std::string::npos && report.find("lowest") == std::string::npos);
	inverter.set(0x1110, { 5 });	// a mode without a name here
	bench.run(Minute);
	CHECK(reportOf(bench).find("\"storage_mode\":") == std::string::npos);

	const std::set<std::string> keys = announcedBy(bench);
	CHECK(keys.size() == 32);
	for(const char* key : { "export_limit", "export_limit_on", "strategy", "passive_timeout_s", "battery_mode", "storage_mode", "control", "top_up_power", "peak_shaving_buy",
		"peak_shaving_sell", "timing", "timing_slot", "time_of_use", "time_of_use_slot",
		"timing_rule_4", "time_of_use_rule_8", "reading_interval" })
		CHECK(keys.count(key));
}

static void onlyOwnRequestsCount()
{
	CHECK(isOwnRequest("solar", "http://192.168.1.2", "192.168.1.2") && isOwnRequest("solar", "http://logger.lan:8080", "logger.lan:8080"));
	CHECK(isOwnRequest("solar", nullptr, "192.168.1.2"));	// curl
	CHECK(!isOwnRequest(nullptr, "http://192.168.1.2", "192.168.1.2") && !isOwnRequest("XMLHttpRequest", nullptr, "192.168.1.2"));
	for(const char* origin : { "http://evil.example", "null", "", "http://192.168.1.2.evil.example", "http://192.168.1.2:81", "http://", "192.168.1.2" })
		CHECK(!isOwnRequest("solar", origin, "192.168.1.2"));
	CHECK(!isOwnRequest("solar", "http://192.168.1.2", nullptr) && !isOwnRequest("solar", "http://", ""));
}

// The logger restarts, with what it saved, on an inverter that kept its window
static void restartWithSavedMode()
{
	for(const ControlSettings& settings : { settingsFor(BatteryMode::Auto), settingsFor(BatteryMode::Standby), charging(-1500),
		settingsFor(BatteryMode::BatterySaver) })
	{
		SimulatedInverter inverter = sofar();
		std::string file;
		{
			Bench bench(inverter);
			bench.control.apply(settings);
			bench.run(Hour);
			CHECK(bench.writes() == 1);
			file = stored(bench.control.settings());
		}
		for(int restart = 0; restart < 5; restart++)
		{
			Bench bench(inverter);
			ControlSettings loaded;
			CHECK(parseSettings(file.c_str(), loaded));
			bench.control.apply(loaded);
			bench.run(10 * Minute);
			CHECK(bench.writes() == 1 && bench.monitor.writes() == 0 && bench.condition() == Condition::Active);
		}
	}
}

// ---- The storage mode

static bool isModeWrite(const RecordedWrite& write, StorageMode mode)
{
	return write.start == 0x1110 && write.values.size() == 1 && write.values[0] == static_cast<uint16_t>(mode);
}

static void storageModeOnRequest()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0x1130, { 0, 5000, 0, 3000 });
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	CHECK(bench.storage.request(StorageMode::Passive) && bench.storage.result() == ChangeResult::Done);	// it is
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	CHECK(bench.storage.request(StorageMode::SelfUse) && bench.storage.result() == ChangeResult::Waiting);
	CHECK(bench.storage.request(StorageMode::SelfUse) && !bench.storage.request(StorageMode::Timing));	// one at a time
	bench.control.apply(charging(700));		// not for a mode that is on its way out
	bench.run(3 * Second);
	CHECK(bench.storage.result() == ChangeResult::Done && inverter.registers[0x1110] == 0);
	bench.run(Hour);
	CHECK(bench.writes() == 2 && isModeWrite(bench.last(), StorageMode::SelfUse) && bench.condition() == Condition::NotPassive);
	CHECK(bench.control.report().writesSinceStart == 2);
	CHECK(bench.storage.request(StorageMode::Passive));
	bench.run(Minute);
	CHECK(bench.writes() == 4 && isModeWrite(inverter.writes[2], StorageMode::Passive) && bench.last().is(700, 700));
	// Changing one's mind before the registers show the first change
	CHECK(bench.storage.request(StorageMode::PeakShaving));
	bench.run(2 * Second);
	CHECK(bench.storage.request(StorageMode::Passive));
	bench.run(2 * Minute);
	CHECK(bench.writes() == 6 && inverter.registers[0x1110] == 3 && bench.condition() == Condition::Active);
	inverter.refuseAll = true;
	CHECK(bench.storage.request(StorageMode::Timing));
	bench.run(Hour);
	CHECK(bench.writes() == 7 && bench.storage.result() == ChangeResult::Refused);
}

static void storageModeWhenNotPossible()
{
	SimulatedInverter inverter = sofar(), other = deye();
	Bench bench(inverter);
	bench.run(Minute);
	CHECK(!bench.storage.request(StorageMode::SelfUse));	// control is off
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	CHECK(!bench.storage.request(static_cast<StorageMode>(5)) && !bench.storage.request(static_cast<StorageMode>(6)));
	inverter.on = false;
	bench.run(5 * Minute);
	CHECK(!bench.storage.request(StorageMode::SelfUse));
	inverter.on = true;
	inverter.refusedReads = { 0x1110 };
	bench.run(5 * Minute);
	CHECK(bench.monitor.link() == Link::Online && !bench.storage.request(StorageMode::SelfUse));	// nobody knows its mode
	CHECK(bench.writes() == 0 && bench.storage.result() == ChangeResult::None);
	Bench second(other);
	second.control.apply(settingsFor(BatteryMode::Auto));
	second.run(Minute);
	CHECK(second.monitor.link() == Link::Online && !second.storage.request(StorageMode::SelfUse) && second.writes() == 0);

	// Control is turned off right after the request
	inverter = sofar();
	Bench third(inverter);
	third.control.apply(settingsFor(BatteryMode::Monitor));
	third.run(Minute);
	CHECK(third.storage.request(StorageMode::SelfUse));
	third.control.apply(ControlSettings());
	third.storage.cancel();
	third.run(Hour);
	CHECK(third.writes() == 0 && third.storage.result() == ChangeResult::Cancelled);
}

static void storageModeWithLostMessages()
{
	const auto changed = [](SimulatedInverter& inverter, Bench& bench)
	{
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		CHECK(bench.storage.request(StorageMode::SelfUse));
		bench.run(20 * Minute);
		return inverter.writes.size();
	};
	{
		SimulatedInverter inverter = sofar();
		inverter.loseReplies = 1;	// it did change
		Bench bench(inverter);
		CHECK(changed(inverter, bench) == 1 && bench.storage.result() == ChangeResult::Done);
	}
	{
		SimulatedInverter inverter = sofar();
		inverter.loseRequests = 1;	// it did not
		Bench bench(inverter);
		CHECK(changed(inverter, bench) == 2 && bench.storage.result() == ChangeResult::Done && inverter.registers[0x1110] == 0);
		CHECK(inverter.writes[1].at - inverter.writes[0].at >= StorageModeControl::ReadAgain);
	}
	{
		SimulatedInverter inverter = sofar();
		inverter.loseRequests = 100;
		Bench bench(inverter);
		CHECK(changed(inverter, bench) == 2 && bench.storage.result() == ChangeResult::NoAnswer);
	}
	for(const bool carriedOut : { false, true })	// the inverter goes away with the question
	{
		SimulatedInverter inverter = sofar();
		(carriedOut ? inverter.loseReplies : inverter.loseRequests) = 1;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		CHECK(bench.storage.request(StorageMode::SelfUse));
		while(!bench.writes())
			bench.run(25);
		inverter.on = false;
		bench.run(30 * Second);
		CHECK(bench.monitor.link() == Link::Silent);
		inverter.on = true;
		bench.run(5 * Minute);
		CHECK(bench.writes() == (carriedOut ? 1u : 2u) && bench.storage.result() == ChangeResult::Done && inverter.registers[0x1110] == 0);
	}
	{
		SimulatedInverter inverter = sofar();	// turned off while waiting for the registers: no second try
		inverter.loseRequests = 1;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		CHECK(bench.storage.request(StorageMode::SelfUse));
		bench.run(10 * Second);
		bench.control.apply(ControlSettings());
		bench.run(Hour);
		CHECK(bench.writes() == 1 && bench.storage.result() == ChangeResult::Cancelled);
	}
	{
		SimulatedInverter inverter = sofar();	// somebody else changed it in the meantime: leave it
		inverter.loseRequests = 1;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		CHECK(bench.storage.request(StorageMode::SelfUse));
		bench.run(5 * Second);
		inverter.set(0x1110, { 2 });
		bench.run(Hour);
		CHECK(bench.writes() == 1 && bench.storage.result() == ChangeResult::NoAnswer);
	}
}

static void storageModeAndWindowTakeTurns()
{
	for(const Millis head : { Millis(0), 25 * Millis(1), Millis(200), Second })	// how long the window is ahead
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(Minute);
		inverter.answerLate = 2;
		inverter.lateness = 800;
		bench.control.apply(charging(900));
		if(head)
		{
			bench.control.tick(bench.now);
			bench.run(head);
		}
		CHECK(bench.storage.request(StorageMode::ExportFirst));
		bench.run(10 * Minute);
		CHECK(bench.writes() == (head ? 3u : 2u) && isModeWrite(bench.last(), StorageMode::ExportFirst));
		CHECK(bench.storage.result() == ChangeResult::Done && bench.condition() == Condition::NotPassive);
		CHECK(bench.control.report().lastWrite == WriteState::Confirmed);
	}
	// Each gets its own result: the mode is refused, the window is not
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	inverter.refuseAll = true;
	CHECK(bench.storage.request(StorageMode::Timing));
	bench.control.apply(charging(900));
	while(bench.writes() < 2)
		bench.run(25);
	inverter.refuseAll = false;
	bench.run(Minute);
	CHECK(bench.storage.result() == ChangeResult::Refused && bench.writes() == 3 && bench.last().is(900, 900));
	CHECK(bench.condition() == Condition::Active && bench.control.report().lastWrite == WriteState::Confirmed);
}

static void ownersChangesHaveNoLimit()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	for(int i = 1; i <= 41; i++)
	{
		CHECK(bench.storage.request(i % 2 ? StorageMode::SelfUse : StorageMode::Passive));
		bench.run(Minute);
		CHECK(bench.writes() == static_cast<size_t>(i) && bench.storage.result() == ChangeResult::Done);
	}
	exportWritesAllowed = true;
	CHECK(bench.exportLimit.limit(700));
	bench.run(Minute);
	CHECK(bench.writes() == 42 && bench.exportLimit.result() == ChangeResult::Done && bench.control.report().writesLastHour == 20);
	exportWritesAllowed = false;
	inverter.set(0x1110, { 3 });
	bench.run(Minute);
	for(int watts = 100; watts <= 3000; watts += 100)
	{
		bench.control.apply(charging(watts));
		bench.run(20 * Second);
		CHECK(bench.writes() == 42 + static_cast<size_t>(watts) / 100 && bench.condition() == Condition::Active);
	}
}

// Something that sends the same order all the time must not wear out the memory of an inverter that does not do it
static void repeatedOrdersHaveALimit()
{
	constexpr size_t Most = 1 + WriteBudget::MostPerHour, MostSettings = 1 + WriteBudget::MostPerHour / 2;	// the owner's own one, and then the limit
	settingWritesAllowed = true;
	SimulatedInverter inverter = deye();
	inverter.set(142, { 1, 9000 });
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	inverter.refuseAll = true;
	for(int i = 0; i < 100; i++)
	{
		bench.setting.change("sell_power", "100");
		bench.run(30 * Second);
	}
	CHECK(bench.writes() == MostSettings && bench.setting.result() == ChangeResult::Cancelled);
	inverter.refuseAll = false;
	CHECK(bench.setting.change("sell_power", "200"));	// another one is the owner's again
	bench.run(30 * Second);
	CHECK(bench.writes() == MostSettings + 1 && bench.setting.result() == ChangeResult::Done);
	settingWritesAllowed = false;

	SimulatedInverter refusing = sofar();
	refusing.refuseAll = true;
	Bench battery(refusing);
	for(int i = 0; i < 100; i++)
	{
		battery.control.apply(settingsFor(BatteryMode::Standby));
		battery.run(30 * Second);
	}
	CHECK(battery.writes() == Most && battery.condition() == Condition::Stopped);
}

// ---- The export limit

static bool isLimitWrite(const RecordedWrite& write, uint16_t on, uint16_t steps)
{
	return write.start == 0x1023 && write.values == std::vector<uint16_t>{ on, steps };
}

static void exportLimitOnRequest()
{
	exportWritesAllowed = true;
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	const auto command = [&bench](const char* key, const char* value) { return commandExportLimit(key, value, bench.exportLimit); };
	bench.run(Minute);
	CHECK(!command("export_limit", "5000") && reportOf(bench).find("\"export_limit_on\":false,\"export_limit\":0") != std::string::npos);	// off
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	for(const char* bad : { "", "off", "on", "-100", "150", "20100", "5000.0", "5000 " })
		CHECK(!command("export_limit", bad));
	CHECK(!command("export_limit_on", "1") && !command("export_limit_on", "") && !command("export_limitX", "5000"));
	CHECK(!command("export_limit_on", "on"));	// with 0 W nobody would expect what it does
	CHECK(command("export_limit_on", "off") && bench.exportLimit.result() == ChangeResult::Done);	// it is
	bench.run(Hour);
	CHECK(bench.writes() == 0);
	CHECK(command("export_limit", "5000") && bench.exportLimit.result() == ChangeResult::Waiting);
	bench.run(Hour);
	CHECK(bench.writes() == 1 && isLimitWrite(bench.last(), 1, 50) && bench.exportLimit.result() == ChangeResult::Done);
	CHECK(reportOf(bench).find("\"export_limit_on\":true,\"export_limit\":5000,\"export_request\":\"done\"") != std::string::npos);
	CHECK(command("export_limit", "5000"));	// again: nothing to do
	CHECK(command("export_limit_on", "off"));
	bench.run(Minute);
	CHECK(bench.writes() == 2 && isLimitWrite(bench.last(), 0, 50));
	CHECK(command("export_limit_on", "on"));
	bench.run(Minute);
	CHECK(command("export_limit", "0"));	// no export at all, asked for clearly
	bench.run(Minute);
	CHECK(bench.writes() == 4 && isLimitWrite(inverter.writes[2], 1, 50) && isLimitWrite(bench.last(), 1, 0));
	inverter.refuseAll = true;
	CHECK(command("export_limit", "300"));
	bench.run(Hour);
	CHECK(bench.writes() == 5 && bench.exportLimit.result() == ChangeResult::Refused);
	inverter.refuseAll = false;
	inverter.set(0x1023, { 2, 40 });	// a kind of limit that nobody here knows: hands off
	bench.run(Minute);
	CHECK(!command("export_limit", "300") && !command("export_limit_on", "off") && reportOf(bench).find("export_limit") == std::string::npos);
	inverter.refusedReads = { 0x1023 };
	bench.run(5 * Minute);
	CHECK(bench.monitor.link() == Link::Online && !command("export_limit", "300") && bench.writes() == 5);
	exportWritesAllowed = false;
}

// The registers are read only every 30 seconds. Until then the old limit must not come back.
static void exportLimitTwiceInARow()
{
	exportWritesAllowed = true;
	for(const int32_t watts : { 3000, 0 })
		for(Millis wait = 0; wait < 35 * Second; wait += Second)	// wherever the reading is just then
		{
			SimulatedInverter inverter = sofar();
			inverter.set(0x1023, { 0, 50 });
			Bench bench(inverter);
			bench.control.apply(settingsFor(BatteryMode::Monitor));
			bench.run(Minute + wait);
			CHECK(bench.exportLimit.limit(watts));
			while(bench.exportLimit.result() == ChangeResult::Waiting)
				bench.run(25);
			bool on;
			int32_t held;
			CHECK(bench.exportLimit.stored(on, held) && on && held == watts);
			CHECK(bench.exportLimit.turn(true));
			bench.run(5 * Second);
			CHECK(bench.writes() == 1 && bench.exportLimit.turn(false));
			bench.run(5 * Minute);
			CHECK(bench.writes() == 2 && isLimitWrite(bench.last(), 0, static_cast<uint16_t>(watts / 100)));
		}
	exportWritesAllowed = false;
}

// Both words arrive or none. A lost answer is cleared up by reading, and the battery does not wait for that.
static void exportLimitWithLostMessages()
{
	exportWritesAllowed = true;
	for(const bool carriedOut : { false, true })
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(charging(500));
		bench.run(Minute);
		(carriedOut ? inverter.loseReplies : inverter.loseRequests) = 1;
		CHECK(bench.exportLimit.limit(3000));
		while(bench.writes() < 2)
			bench.run(25);
		bench.run(5 * Second);
		bench.control.apply(charging(900));
		bench.run(10 * Second);
		CHECK(bench.writes() == 3 && bench.last().is(900, 900));
		bench.run(20 * Minute);
		CHECK(bench.writes() == (carriedOut ? 3u : 4u) && bench.exportLimit.result() == ChangeResult::Done);
		CHECK(inverter.registers[0x1023] == 1 && inverter.registers[0x1024] == 30);
	}
	SimulatedInverter inverter = sofar();	// together with another storage mode: one after the other
	Bench bench(inverter);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	CHECK(bench.exportLimit.limit(3000) && bench.storage.request(StorageMode::SelfUse));
	bench.run(5 * Minute);
	CHECK(bench.writes() == 2 && inverter.registers[0x1024] == 30 && inverter.registers[0x1110] == 0);
	CHECK(bench.exportLimit.result() == ChangeResult::Done && bench.storage.result() == ChangeResult::Done);
	CHECK(bench.exportLimit.limit(4000));	// turned off in between
	bench.control.apply(ControlSettings());
	bench.run(Hour);
	CHECK(bench.writes() == 2 && bench.exportLimit.result() == ChangeResult::Cancelled);
	exportWritesAllowed = false;
}

// ---- The inverter's own schedules

static const char* const Timing = "0 on 00:01-23:00 1000 on 23:01-23:59 1000";
static const char* const TimeOfUse = "0 off 00:00-02:00 90 4000 10-01 02-28 1234567";

template <typename Rule>
static void ruleIsStrict(const std::string& good)
{
	Rule rule = {};
	CHECK(parseRule(good.c_str(), rule));
	char buffer[80];
	Text text(buffer, sizeof(buffer));
	writeRule(rule, text);
	CHECK(good == buffer);
	for(size_t length = 0; length < good.length(); length++)	// cut off, or a character too many
	{
		Rule cut;
		const std::string part = good.substr(0, length);
		CHECK(!parseRule(part.c_str(), cut) || part.find_last_not_of("0123456789") == good.find_last_not_of("0123456789"));
		for(const char* extra : { " ", "x", "-", ":", "99999" })
		{
			const std::string more = good.substr(0, length) + extra + good.substr(length);
			CHECK(!parseRule(more.c_str(), cut) || *extra == '9');
		}
	}
	CHECK(!parseRule((good + " ").c_str(), rule) && !parseRule((good + "\n").c_str(), rule) && !parseRule("", rule));
}

static void rulesAreExact()
{
	ruleIsStrict<PeakShaving>("5000 3000");
	ruleIsStrict<TimingRule>(Timing);
	ruleIsStrict<TimeOfUseRule>(TimeOfUse);
	PeakShaving limits;
	for(const char* bad : { "99 100", "100 99", "50001 100", "100 50001", "0 0", "-100 100", "0100 100", "100", "100 100 100" })
		CHECK(!parseRule(bad, limits));
	CHECK(parseRule("100 50000", limits) && limits.buy == 100 && limits.sell == 50000);
	TimingRule timing;
	for(const char* bad : { "4 on 00:01-23:00 1000 on 23:01-23:59 1000", "0 on 24:00-23:00 1000 on 23:01-23:59 1000", "0 on 00:60-23:00 1000 on 23:01-23:59 1000",
		"0 on 00:01-00:01 1000 on 23:01-23:59 1000", "0 on 00:01-23:00 99 on 23:01-23:59 1000", "0 on 00:01-23:00 20001 on 23:01-23:59 1000",
		"0 yes 00:01-23:00 1000 on 23:01-23:59 1000", "0 on 0:01-23:00 1000 on 23:01-23:59 1000", "0 on 00:01-23:00 1000 on 23:01-23:59 -500" })
		CHECK(!parseRule(bad, timing));
	CHECK(parseRule("3 off 00:00-00:00 0 off 00:00-00:00 0", timing) && parseRule("1 on 22:00-06:00 100 off 00:00-00:00 0", timing));
	TimeOfUseRule use;
	for(const char* bad : { "8 on 00:00-02:00 90 4000 10-01 02-28 1", "0 on 00:00-02:00 29 4000 10-01 02-28 1", "0 on 00:00-02:00 101 4000 10-01 02-28 1",
		"0 on 00:00-02:00 90 4000 13-01 02-28 1", "0 on 00:00-02:00 90 4000 00-01 02-28 1", "0 on 00:00-02:00 90 4000 10-01 02-30 1",
		"0 on 00:00-02:00 90 4000 10-01 02-28 0", "0 on 00:00-02:00 90 4000 10-01 02-28 8", "0 on 00:00-02:00 90 4000 10-01 02-28 21",
		"0 on 00:00-02:00 90 4000 10-01 02-28 11", "0 on 00:00-02:00 90 4000 10-01 02-28 ", "0 on 02:00-02:00 90 4000 10-01 02-28 1",
		"0 on 00:00-02:00 90 99 10-01 02-28 1", "0 on 00:00-02:00 300 4000 10-01 02-28 1" })
		CHECK(!parseRule(bad, use));
	CHECK(parseRule("7 on 22:30-05:15 30 100 02-29 12-31 67", use) && use.weekdays == 0x60);

	ControlWrite order;
	CHECK(!SofarG3Write::timingSlot(4, order) && !SofarG3Write::timeOfUseSlot(8, order) && !SofarG3Write::peakShaving({ 0, 0 }, order) && order.isEmpty());
	CHECK(SofarG3Write::peakShaving({ 5000, 70 * 100 }, order) && order.start() == 0x1130 && order.size() == 4 && order.kept() == 4 && !order.hasResult());
	// The checksum was calculated with another program
	CHECK(parseRule(Timing, timing) && SofarG3Write::timingRule(timing, order));
	CHECK(frameOf(order) == withCrc({ 0x01, 0x10, 0x11, 0x11, 0x00, 0x0F, 0x1E, 0, 0, 0, 3, 0x00, 0x01, 0x17, 0x00, 0x17, 0x01, 0x17, 0x3B, 0, 0, 0x03, 0xE8,
		0, 0, 0x03, 0xE8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }));
	CHECK(parseRule(TimeOfUse, use) && SofarG3Write::timeOfUseRule(use, order));
	CHECK(frameOf(order) == withCrc({ 0x01, 0x10, 0x11, 0x20, 0x00, 0x10, 0x20, 0, 0, 0, 0, 0, 0, 0x02, 0x00, 0, 90, 0, 0, 0x0F, 0xA0, 0x0A, 0x01, 0x02, 0x1C,
		0, 0x7F, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }));
}

static void schedulesOnRequest()
{
	scheduleWritesAllowed = true;
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	const auto command = [&bench](const char* key, const std::string& value) { return commandSchedule(key, value.c_str(), bench.schedule); };
	const auto has = [&bench](const std::string& part) { return reportOf(bench).find(part) != std::string::npos; };
	bench.run(Minute);
	CHECK(has("\"peak_shaving\":\"0 0\"") && has(std::string("\"timing\":\"") + Timing + "\"") && has(std::string("\"time_of_use\":\"") + TimeOfUse + "\""));
	CHECK(!command("peak_shaving", "5000 3000") && !command("timing_slot", "1"));	// off
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	CHECK(!bench.storage.request(StorageMode::PeakShaving));	// without limits
	bench.run(Hour);
	CHECK(bench.writes() == 0);

	CHECK(!command("peak_shaving", "0 0") && command("peak_shaving", "5000 70") == false && command("peak_shaving", "5000 3000"));
	CHECK(!command("timing_slot", "1"));	// one after the other
	bench.run(Minute);
	CHECK(bench.writes() == 1 && bench.last().start == 0x1130 && bench.last().values == std::vector<uint16_t>({ 0, 5000, 0, 3000 }));
	CHECK(bench.schedule.result() == ChangeResult::Done && has("\"peak_shaving\":\"5000 3000\"") && has("\"schedule_request\":\"done\""));

	CHECK(command("timing", Timing) && bench.writes() == 1);	// it has that
	bench.run(Minute);
	CHECK(bench.writes() == 1);
	const char* const evening = "0 on 22:00-06:00 3000 off 18:00-21:30 2500";
	CHECK(!command("timing", "1 on 22:00-06:00 3000 off 18:00-21:30 2500"));	// it does not show that one
	CHECK(command("timing", evening) && bench.schedule.result() == ChangeResult::Waiting);
	bench.run(2 * Minute);
	CHECK(bench.writes() == 2 && bench.schedule.result() == ChangeResult::Done && has(evening));

	CHECK(command("timing_slot", "2"));
	bench.run(Minute);
	CHECK(bench.writes() == 3 && has("\"timing\":\"2 off 00:00-00:00 0 off 00:00-00:00 0\""));	// nobody filled it in
	CHECK(command("timing", "2 on 01:00-02:00 500 off 00:00-00:00 0"));
	bench.run(2 * Minute);
	CHECK(command("timing_slot", "0"));
	bench.run(Minute);
	CHECK(bench.writes() == 5 && has(evening));

	CHECK(command("time_of_use", "0 on 22:30-05:15 80 3500 11-01 03-31 67"));
	bench.run(2 * Minute);
	CHECK(bench.writes() == 6 && bench.last().values == std::vector<uint16_t>({ 0, 1, 0x161E, 0x050F, 80, 0, 3500, 0x0B01, 0x031F, 0x60, 0, 0, 0, 0, 0, 1 }));
	CHECK(command("time_of_use_slot", "7") && !command("time_of_use_slot", "8") && !command("time_of_use_slot", "") && !command("time_of_use_slotX", "1"));
	bench.run(Minute);
	CHECK(bench.writes() == 7 && has("\"time_of_use\":\"7 off 00:00-00:00 0 0 00-00 00-00 0\""));
	bench.run(5 * Hour);
	CHECK(bench.writes() == 7);		// never by itself

	// The ninth is its self-use mode, and there may be things in a rule that nobody here knows: hands off
	inverter.set(0x1120, { 8, 1 });
	inverter.set(0x111C, { 5 });
	bench.run(Minute);
	CHECK(!has("\"time_of_use\":") && !has("\"timing\":") && !command("timing", Timing) && !command("time_of_use", TimeOfUse) && bench.writes() == 7);
	scheduleWritesAllowed = false;
}

static std::string rulesOf(Bench& bench)
{
	char buffer[LongestRules];
	Text text(buffer, sizeof(buffer));
	writeRules(bench.schedule, text);
	CHECK(text.fits());
	return buffer;
}

// The page draws all rules, but the inverter shows one at a time
static void rulesAreRemembered()
{
	scheduleWritesAllowed = true;
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	const auto command = [&bench](const char* key, const std::string& value) { return commandSchedule(key, value.c_str(), bench.schedule); };
	CHECK(rulesOf(bench) == "{\"timing\":[null,null,null,null],\"time_of_use\":[null,null,null,null,null,null,null,null]}");
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(Minute);
	const std::string first = std::string("{\"timing\":[\"") + Timing + "\",", empty = " off 00:00-00:00 0 off 00:00-00:00 0\"";
	CHECK(rulesOf(bench).find(first + "null,null,null]") == 0 && bench.writes() == 0);	// looking alone writes nothing

	for(const char* slot : { "1", "2", "3" })
	{
		CHECK(command("timing_slot", slot));
		bench.run(10 * Second);		// soon enough for somebody who waits
		CHECK(bench.schedule.result() == ChangeResult::Done);
	}
	CHECK(rulesOf(bench).find(first + "\"1" + empty + ",\"2" + empty + ",\"3" + empty + "]") == 0 && bench.writes() == 3);

	// One that could not be saved is not taken for what the inverter goes by
	inverter.showsUnsaved = true;
	inverter.saveResult = 0xFFFB;
	CHECK(command("timing", "3 on 01:00-02:00 500 off 00:00-00:00 0"));
	bench.run(2 * Minute);
	CHECK(bench.schedule.result() == ChangeResult::Refused && rulesOf(bench).find("\"3" + empty) != std::string::npos);

	// The longest of each kind
	for(uint8_t slot = 0; slot < 8; slot++)
		inverter.rules[{ 0x1120, slot }] = { slot, 0, 0x161E, 0x050F, 100, 0, 20000, 0x0B01, 0x031F, 0x7F, 0, 0, 0, 0, 0, 0 };
	for(uint8_t slot = 0; slot < 4; slot++)
		inverter.rules[{ 0x1111, slot }] = { slot, 0, 0x1600, 0x0600, 0x1200, 0x151E, 0, 20000, 0, 20000, 0, 0, 0, 0, 0 };
	inverter.saveResult = 0;
	for(int slot = 7; slot >= 0; slot--)
	{
		bench.run(Hour);
		CHECK(command("time_of_use_slot", std::to_string(slot)) && command("timing_slot", std::to_string(slot % 4)) == false);
		bench.run(Minute);
		command("timing_slot", std::to_string(slot % 4));
		bench.run(Minute);
	}
	CHECK(rulesOf(bench).find("null") == std::string::npos);

	// Still there in the morning, but not for another inverter
	inverter.on = false;
	bench.run(10 * Minute);
	CHECK(rulesOf(bench).find("null") == std::string::npos);
	putText(inverter, 0x0445, "SP1TESTFAKE002");
	inverter.on = true;
	bench.run(5 * Minute);
	CHECK(rulesOf(bench).find(",null,null,null]") != std::string::npos);
	scheduleWritesAllowed = false;
}

static void schedulesNotTakenOver()
{
	scheduleWritesAllowed = true;
	const char* const wanted = "0 on 22:00-06:00 3000 off 18:00-21:30 2500";
	for(const uint16_t code : std::vector<uint16_t>{ 0xFFFB, 0xFFFD, 0xFFFF }) for(const bool shown : { false, true })
	{
		SimulatedInverter inverter = sofar();
		inverter.showsUnsaved = shown;
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		inverter.saveResult = code;
		CHECK(commandSchedule("timing", wanted, bench.schedule));
		bench.run(10 * Minute);
		CHECK(bench.writes() == 1 && bench.schedule.result() == (shown ? ChangeResult::Refused : ChangeResult::NotShown));
		CHECK(reportOf(bench).find(shown ? wanted : Timing) != std::string::npos);
		inverter.saveResult = 0;	// and nothing is stuck: the same again is a new try
		CHECK(commandSchedule("timing", wanted, bench.schedule));
		bench.run(2 * Minute);
		CHECK(bench.writes() == 2 && bench.schedule.result() == ChangeResult::Done);
	}
	for(const bool carriedOut : { false, true })	// lost messages
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		(carriedOut ? inverter.loseReplies : inverter.loseRequests) = 1;
		CHECK(commandSchedule("timing", wanted, bench.schedule));
		bench.run(20 * Minute);
		CHECK(bench.writes() == (carriedOut ? 1u : 2u) && bench.schedule.result() == ChangeResult::Done && reportOf(bench).find(wanted) != std::string::npos);
	}
	// Carried out without an answer, and control is turned off before that was cleared up. The registers still show the old
	// rule, which is wanted back: that needs a write.
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		inverter.loseReplies = 1;
		CHECK(commandSchedule("timing", wanted, bench.schedule));
		uint16_t start = 0;
		while(bench.schedule.result() == ChangeResult::Waiting && bench.now < 2 * Minute)
		{
			bench.run(Second);
			if(bench.writes() && !start++)
				bench.run(3 * Second);
			if(start)
			{
				bench.control.apply(ControlSettings());
				bench.schedule.cancel();
			}
		}
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		CHECK(bench.writes() == 1 && commandSchedule("timing", Timing, bench.schedule));
		bench.run(5 * Minute);
		CHECK(bench.writes() == 2 && bench.schedule.result() == ChangeResult::Done && reportOf(bench).find(Timing) != std::string::npos);
	}
	SimulatedInverter inverter = sofar();	// the inverter goes away
	Bench bench(inverter);
	bench.control.apply(charging(500));
	bench.run(Minute);
	CHECK(commandSchedule("timing", wanted, bench.schedule));
	while(bench.writes() < 2)
		bench.run(25);
	inverter.on = false;
	bench.run(30 * Minute);
	CHECK(bench.writes() == 2 && bench.schedule.result() != ChangeResult::Waiting);
	inverter.on = true;
	bench.run(5 * Minute);
	CHECK(bench.condition() == Condition::Active);
	scheduleWritesAllowed = false;
}

// The longest report there can be
// Another program in the network writes a battery window or the storage mode
static void otherProgramSends(Bench& bench, uint16_t start, const std::vector<uint16_t>& values)
{
	Bytes pdu = { 16, static_cast<uint8_t>(start >> 8), static_cast<uint8_t>(start), 0, static_cast<uint8_t>(values.size()),
		static_cast<uint8_t>(2 * values.size()) };
	for(const uint16_t value : values)
	{
		pdu.push_back(static_cast<uint8_t>(value >> 8));
		pdu.push_back(static_cast<uint8_t>(value));
	}
	GuestAccess access;
	access.mode = GuestAccess::Mode::ReadWrite;
	bench.monitor.allowGuests(access);
	CHECK(bench.monitor.seatGuest({ { 1 }, pdu.data(), pdu.size(), 1 }) == Seat::Taken);
	const uint32_t before = bench.monitor.guestChanges();
	while(bench.monitor.guestChanges() == before)
		bench.run(25);
}

static void otherProgramWrites(Bench& bench, uint16_t start, const std::vector<uint16_t>& values)
{
	const size_t before = bench.writes();
	otherProgramSends(bench, start, values);
	while(bench.monitor.guest() == GuestState::Waiting)
		bench.run(25);
	bench.monitor.dismissGuest();
	CHECK(bench.writes() == before + 1 && bench.last().start == start);
}

static void theLatestOrderWins()
{
	for(const Millis mirrorDelay : { Millis(0), 3 * Minute })
		for(const ControlSettings& settings : { charging(2000), settingsFor(BatteryMode::Standby), settingsFor(BatteryMode::BatterySaver) })
		{
			SimulatedInverter inverter = sofar();
			inverter.mirrorDelay = mirrorDelay;
			Bench bench(inverter);
			bench.control.apply(settings);
			bench.run(5 * Minute);
			const size_t before = bench.writes();
			CHECK(before && bench.control.report().hasConfirmed && !bench.control.report().takenOver);
			otherProgramWrites(bench, 0x1187, { 0, 0, 0, 500, 0, 500 });
			bench.run(2 * Hour);
			// It keeps what the other one wrote, and says so
			CHECK(bench.writes() == before + 1 && inverter.lowest == 500 && inverter.highest == 500);
			CHECK(bench.control.settings().enabled && bench.control.settings().mode == BatteryMode::Monitor);
			CHECK(bench.control.report().takenOver && !bench.control.report().hasConfirmed && bench.condition() == Condition::Monitoring);
			CHECK(reportOf(bench).find("\"taken_over\":true") != std::string::npos);
			// Until the owner chooses again, also with exactly the same settings
			bench.control.apply(settings);
			bench.run(5 * Minute);
			CHECK(bench.writes() == before + 2 && !bench.control.report().takenOver && bench.control.report().hasConfirmed);
			CHECK(bench.condition() == Condition::Active);
		}
}

// The registers show the owner's old window for minutes, while the other program's is in force
static void choosingAgainAtOnceWrites()
{
	SimulatedInverter inverter = sofar();
	inverter.mirrorDelay = 3 * Minute;
	Bench bench(inverter);
	bench.control.apply(charging(2000));
	bench.run(5 * Minute);
	otherProgramWrites(bench, 0x1187, { 0, 0, 0, 500, 0, 500 });
	bench.control.apply(charging(2000));	// before the next second: the owner's order is the later one
	bench.run(Minute);
	CHECK(bench.last().is(2000, 2000) && inverter.lowest == 2000);
	CHECK(bench.control.settings().mode == BatteryMode::Charge && !bench.control.report().takenOver);
}

// The owner is quicker than the inverter's answer to the other program
static void anOrderDuringAnotherWriteIsLater()
{
	for(const bool answered : { true, false })
	{
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(charging(2000));
		bench.run(5 * Minute);
		inverter.loseReplies = !answered;
		otherProgramSends(bench, 0x1187, { 0, 0, 0, 5000, 0, 5000 });
		bench.control.apply(settingsFor(BatteryMode::Standby));
		bench.run(Minute);
		CHECK(bench.last().is(0, 0) && inverter.highest == 0 && bench.control.settings().mode == BatteryMode::Standby);
	}
}

static void settingsAreOvertakenToo()
{
	{	// our order got lost. The other program then writes what was there before, which looks as if nothing had happened.
		SimulatedInverter inverter = sofar();
		inverter.set(0x1110, { 0 });
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		inverter.loseRequests = 1;
		CHECK(bench.storage.request(StorageMode::Passive));
		bench.run(10 * Second);
		CHECK(bench.writes() == 1);
		otherProgramWrites(bench, 0x1110, { 0 });
		bench.run(Hour);
		CHECK(bench.writes() == 2 && inverter.registers[0x1110] == 0 && bench.storage.result() == ChangeResult::Cancelled);
		CHECK(bench.storage.request(StorageMode::Passive));
		bench.run(Minute);
		CHECK(inverter.registers[0x1110] == 3 && bench.storage.result() == ChangeResult::Done);
	}
	{	// an order made of the values before the other program's
		SimulatedInverter inverter = sofar();
		inverter.set(0x1023, { 1, 50 });
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute + 100);
		CHECK(bench.exportLimit.turn(false));
		otherProgramWrites(bench, 0x1023, { 1, 0 });
		bench.run(Hour);
		CHECK(bench.writes() == 1 && inverter.registers[0x1023] == 1 && inverter.registers[0x1024] == 0);
		CHECK(bench.exportLimit.result() == ChangeResult::Cancelled);
	}
	{	// done, then changed by the other one, then ordered again before anything could settle
		SimulatedInverter inverter = sofar();
		Bench bench(inverter);
		bench.control.apply(settingsFor(BatteryMode::Monitor));
		bench.run(Minute);
		CHECK(bench.exportLimit.limit(3000));
		while(!bench.writes())
			bench.run(25);
		bench.run(500);
		otherProgramWrites(bench, 0x1023, { 1, 80 });
		bench.run(500);
		CHECK(bench.exportLimit.limit(3000));
		bench.run(Minute);
		CHECK(bench.writes() == 3 && inverter.registers[0x1024] == 30 && bench.exportLimit.result() == ChangeResult::Done);
		CHECK(bench.exportLimit.limit(3000));	// and only once
		bench.run(Minute);
		CHECK(bench.writes() == 3);
		otherProgramWrites(bench, 0x1110, { 3 });	// has nothing to do with it
		CHECK(bench.exportLimit.limit(3000));
		bench.run(Minute);
		CHECK(bench.writes() == 4);
	}
}

// Two programs that both insist would write for ever
static void noFightOverTheBattery()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.control.apply(charging(2000));
	bench.run(5 * Minute);
	const uint32_t ours = bench.monitor.writes();
	for(int i = 0; i < 30; i++)
	{
		otherProgramWrites(bench, 0x1187, { 0, 0, 0, static_cast<uint16_t>(i), 0, 500 });
		bench.run(20 * Second);
	}
	CHECK(bench.monitor.writes() == ours && bench.control.report().writesSinceStart == ours);
	CHECK(bench.monitor.guestWrites().total() == 30);
}

static void otherProgramsWithoutControl()
{
	SimulatedInverter inverter = sofar();
	Bench bench(inverter);
	bench.run(Minute);
	otherProgramWrites(bench, 0x1187, { 0, 0, 0, 500, 0, 500 });
	otherProgramWrites(bench, 0x1110, { 0 });
	bench.run(Hour);
	CHECK(bench.monitor.writes() == 0 && !bench.control.report().takenOver && bench.condition() == Condition::Off);
	otherProgramWrites(bench, 0x1110, { 3 });
	bench.control.apply(settingsFor(BatteryMode::Standby));
	bench.run(Minute);
	CHECK(bench.condition() == Condition::Active && bench.last().is(0, 0));
	otherProgramWrites(bench, 0x1023, { 1, 30 });	// has nothing to do with the battery
	bench.run(Minute);
	CHECK(bench.condition() == Condition::Active && bench.control.settings().mode == BatteryMode::Standby);
	otherProgramWrites(bench, 0x1110, { 0 });
	bench.run(Minute);
	CHECK(bench.control.report().takenOver);
}

static void reportFitsItsBuffer()
{
	SimulatedInverter inverter = sofar();
	inverter.set(0x1023, { 1, 200 });
	inverter.set(0x1130, { 0x7FFF, 0xFFFF, 0x7FFF, 0xFFFF });
	inverter.set(0x1111, { 3, 0, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0x8000, 0, 0x8000, 0 });
	inverter.set(0x1120, { 7, 0, 0xFFFF, 0xFFFF, 100, 0x8000, 0, 0xFFFF, 0xFFFF, 0x7F });
	inverter.set(0x1184, { 21600, 1 });
	Bench bench(inverter);
	ControlSettings settings = settingsFor(BatteryMode::BatterySaver);
	settings.chargePower = settings.saverMaxPower = 20000;
	settings.chargePower = -20000;
	bench.control.apply(settings);
	bench.run(Minute);
	const size_t length = reportOf(bench).length();
	printf("longest control report: about %zu bytes, buffer 1280\n", length);
	CHECK(length < 1050);	// what is left is for longer names of the condition and the results
}

// A Deye takes its own settings, and nothing that is meant for a Sofar
static void settingsOfADeyeAreChanged()
{
	settingWritesAllowed = true;
	SimulatedInverter inverter = deye();
	inverter.set(142, { 1, 9000, 0, 1, 0x0100 | 0x7F << 1 });
	inverter.set(148, { 0, 500, 900, 1300, 1730, 2200 });
	inverter.set(172, { 0x0020, 0, 0, 0, 0, 0 });
	inverter.set(178, { 0xAA9A });
	Bench bench(inverter);
	const auto change = [&](const char* key, const char* value)
	{
		const bool taken = bench.setting.change(key, value);
		bench.run(5 * Second);
		return taken && bench.setting.result() == ChangeResult::Done && !strcmp(bench.setting.lastKey(), key);
	};
	bench.run(Minute);
	CHECK(!change("inverter_mode", "Export first") && bench.writes() == 0);	// control is off
	bench.control.apply(settingsFor(BatteryMode::Charge));
	bench.run(Minute);
	CHECK(bench.writes() == 0 && !bench.storage.request(StorageMode::SelfUse) && !bench.exportLimit.limit(1000));

	CHECK(change("inverter_mode", "Export first") && bench.writes() == 1 && bench.last().start == 142 && bench.last().values == std::vector<uint16_t>{ 0 });
	CHECK(change("inverter_mode", "Export first") && bench.writes() == 1);
	// The other bits of a register stay, also those of a change a moment ago
	CHECK(change("slots", "On") && inverter.registers[146] == (0x0100 | 0xFF));
	CHECK(change("slots_days", "12345") && inverter.registers[146] == (0x0100 | 0x1F << 1 | 1));
	CHECK(change("slot1_source", "Grid, generator") && inverter.registers[172] == 0x0023);
	CHECK(change("grid_shaving", "On") && inverter.registers[178] == 0xAABA);
	CHECK(change("slot2_time", "05:30") && inverter.registers[149] == 530);
	CHECK(change("sell_power", "65535") && inverter.registers[143] == 65535 && change("sell_power", "9000"));	// above what the display offers
	const size_t before = bench.writes();
	const struct { const char* key; const char* value; } wrong[] = {
		{ "inverter_mode", "Passive" }, { "inverter_mode", "" }, { "inverter_mode", "1" }, { "sell_power", "65536" }, { "sell_power", "-1" }, { "sell_power", "65537" },
		{ "sell_power", "" }, { "slot1_time", "24:00" }, { "slot1_time", "5:00" }, { "slot1_time", "05:01" }, { "slot1_time", "05:60" }, { "slot1_time", "05:0:" },
		{ "slots_days", "" }, { "slots_days", "18" }, { "slots_days", "11" }, { "slots_days", "21" }, { "slot1_charge", "101" }, { "slot7_charge", "50" }, { "", "1" },
	};
	for(const auto& item : wrong)
		CHECK(!change(item.key, item.value));
	CHECK(bench.writes() == before);

	// One that is not there when the order comes, one that is refused, and no answer
	inverter.refuseAll = true;
	CHECK(bench.setting.change("sell_power", "100") && !bench.setting.change("sell_power", "200"));
	bench.run(5 * Second);
	CHECK(bench.setting.result() == ChangeResult::Refused && inverter.registers[143] == 9000);
	inverter.refuseAll = false;
	inverter.loseReplies = 1;
	CHECK(change("sell_power", "300") && inverter.registers[143] == 300);

	// As often as the owner wants
	const size_t unlimited = bench.writes();
	for(int watts = 1000; watts < 1030; watts++)
		CHECK(change("sell_power", std::to_string(watts).c_str()));
	CHECK(bench.writes() == unlimited + 30 && change("slots", "Off"));

	// Changed on the inverter's own screen since the last read
	bench.run(2 * Hour);
	inverter.registers[146] = 0x0100 | 0x7F << 1 | 1;
	CHECK(change("slots_days", "67") && inverter.registers[146] == (0x0100 | 0x60 << 1 | 1));
	inverter.registers[143] = 5;
	CHECK(change("sell_power", "1015") && inverter.registers[143] == 1015);	// what the logger still believed to be there
	size_t writes = bench.writes();
	CHECK(bench.setting.change("sell_power", "700"));
	bench.control.apply(ControlSettings());
	bench.run(Minute);
	CHECK(bench.writes() == writes && bench.setting.result() == ChangeResult::Cancelled);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	inverter.refusedReads = { 143 };
	CHECK(bench.setting.change("sell_power", "700") && !bench.setting.change("slots", "On"));
	bench.run(Minute);
	CHECK(bench.writes() == writes && bench.setting.result() == ChangeResult::NoAnswer);
	inverter.refusedReads.clear();

	// The owner chose this model, but the inverter is another
	SimulatedInverter other = sofar();
	Bench chosen(other, 0, allProfiles());
	chosen.monitor.choose(findProfile(allProfiles(), "deye-3p-lv"), chosen.now);
	chosen.control.apply(settingsFor(BatteryMode::Monitor));
	chosen.run(Minute);
	CHECK(!chosen.setting.change("inverter_mode", "Export first") && !chosen.setting.change("slots", "On") && chosen.writes() == 0);

	// A write for a Deye never goes to a Sofar
	Bench sofarBench(other);
	sofarBench.control.apply(settingsFor(BatteryMode::Monitor));
	sofarBench.run(Minute);
	ControlWrite write;
	CHECK(ControlWrite::setting(bench.monitor.profile()->settings()[0], "Export first", 1, write) && bench.monitor.takes(write));
	CHECK(!sofarBench.monitor.takes(write) && !sofarBench.monitor.requestWrite(write) && !sofarBench.setting.change("inverter_mode", "Export first"));
	settingWritesAllowed = false;
}

// Otherwise nobody notices when another program takes over
static void everyBatteryIsWatched(const Profile& profile)
{
	ControlWrite order;
	if(profile.battery())
		CHECK(profile.battery()->order({ 0, 0 }, order) && profile.takes(order) && profile.steersBattery(order.start(), order.size()));
}

// A new brand is a profile and nothing else
static void aNewBrandIsOnlyAProfile()
{
	static const InventedBrand acme;
	static const Profile* const brands[] = { &acme };
	everyBatteryIsWatched(acme);
	for(const Profile* profile : allProfiles())
		everyBatteryIsWatched(*profile);
	using Brand = InventedBrand;
	inventedWrites = { { Brand::Offset, 1 }, { Brand::Budget, 2 }, { Brand::Reserve, 2 }, { Brand::Boost, 1 }, { InventedWrite::Lowest, 2 } };
	SimulatedInverter inverter;
	inverter.set(Brand::Mark, { 0xACE0, 1234 });
	inverter.set(Brand::Offset, { 0xFFCE, 0x0001, 0x86A0, 0x3CB0, 0xFFFF, 0xABCD });	// -50, 100000, -50000
	Bench bench(inverter, 0, brands);
	bench.control.apply(settingsFor(BatteryMode::Monitor));
	bench.run(2 * Minute);
	CHECK(bench.monitor.profile() == &acme && bench.monitor.isRecognised());

	char buffer[3072];
	const auto textOf = [&](void (*write)(const Monitor&, Text&))
	{
		Text text(buffer, sizeof(buffer));
		write(bench.monitor, text);
		CHECK(text.fits());
		return std::string(buffer);
	};
	CHECK(textOf(writeState).find("\"pv_power\":1234") != std::string::npos);
	CHECK(textOf(writeSettingValues) == "{\"grid_offset\":-50,\"day_budget\":100000,\"reserve_power\":-50000,\"boost\":\"Off\"}");
	CHECK(textOf(writeSections).find("[\"Off\",\"boost\"]") != std::string::npos);
	Text page(buffer, sizeof(buffer));
	CHECK(writeSetting(bench.monitor, 2, "", page) && strstr(buffer, "\"value\":\"-50000\",\"lowest\":-100000,\"highest\":100000"));
	CHECK(announcedBy(bench) == (std::set<std::string>{ "grid_offset", "day_budget", "reserve_power", "boost", "setting_request", "reading_interval", "battery_mode", "control", "strategy",
		"charge_power", "auto_limit", "saver_max_power", "charge_floor", "charge_target", "top_up_power" }));
	Text range(buffer, sizeof(buffer));
	writeControlDiscovery(bench.monitor, 2, { "dev1", "Solar", "base", "1", "http://192.168.1.2" }, range);
	CHECK(strstr(buffer, "\"min\":-100000,\"max\":100000"));

	const auto change = [&](const char* key, const char* value)
	{
		const bool taken = bench.setting.change(key, value);
		bench.run(5 * Second);
		return taken && bench.setting.result() == ChangeResult::Done;
	};
	using Values = std::vector<uint16_t>;
	CHECK(change("grid_offset", "-500") && bench.last().start == Brand::Offset && bench.last().values == Values{ 0xFE0C });
	CHECK(change("day_budget", "70000") && bench.last().start == Brand::Budget && bench.last().values == (Values{ 0x0001, 0x1170 }));
	CHECK(change("reserve_power", "-70000") && bench.last().start == Brand::Reserve && bench.last().values == (Values{ 0xEE90, 0xFFFE }));
	CHECK(change("reserve_power", "70000") && bench.last().values == (Values{ 0x1170, 0x0001 }));
	CHECK(change("boost", "On") && inverter.registers[Brand::Boost] == (0xABCD | 0x10));
	CHECK(change("day_budget", "1000000") && bench.last().values == (Values{ 0x000F, 0x4240 }));
	const size_t before = bench.writes();
	CHECK(!change("grid_offset", "-501") && !change("day_budget", "-1") && !change("day_budget", "2000001") && !change("day_budget", "4294967296") && !change("reserve_power", "-100001"));
	CHECK(bench.writes() == before);

	// Battery control
	CHECK(reportOf(bench).find("\"standby\"],\"fields\":[\"charge_power\"") != std::string::npos && reportOf(bench).find("storage_modes") == std::string::npos);
	bench.control.apply(charging(-700));
	bench.run(Minute);
	CHECK(bench.writes() == before && bench.condition() == Condition::NotPassive);	// not steered
	inverter.set(InventedWrite::Steered, { 1 });
	bench.run(Minute);
	CHECK(bench.writes() == before + 1 && bench.condition() == Condition::Active && bench.last().start == InventedWrite::Lowest);
	CHECK(bench.last().values == (Values{ 0xFD44, 0xFD44 }));
	bench.control.apply(saverOnly());
	bench.run(Minute);
	CHECK(bench.writes() == before + 2 && bench.last().values == (Values{ 0, 20000 }) && bench.strategy() == SaverStrategy::Window);
	ControlWrite sofars;	// for the same family only
	CHECK(SofarG3Write::passiveWindow(0, 0, sofars) && !bench.monitor.takes(sofars) && !bench.storage.request(StorageMode::SelfUse));
	inventedWrites.clear();
}

// An inverter with a reserve instead of a window, as its owner has set it: 20 %, not from the grid, 1500 W
struct ReserveBench
{
	using Brand = ReserveBrand;
	using Values = std::vector<uint16_t>;

	ReserveBench()
	{
		inventedWrites = { { Brand::Flags, 1 }, { Brand::Reserve, 1 }, { Brand::Power, 1 } };
		inverter.set(Brand::Mark, { 0xACE1, 80 });
		set(Owners);
		start();
	}
	~ReserveBench() { inventedWrites.clear(); }

	// As the driver does it after the power was gone
	void start(ControlSettings settings = ControlSettings(), Millis time = 2 * Minute)
	{
		static const ReserveBrand brand;
		static const Profile* const brands[] = { &brand };
		const Millis now = bench ? bench->now : 0;
		bench.reset(new Bench(inverter, now, brands));
		CHECK(bench->all.states.readKept(file.c_str()));
		bench->control.apply(settings);
		run(time);
	}
	void run(Millis time)
	{
		for(Millis passed = 0; passed < time; passed += Second)
		{
			bench->run(Second);
			const std::string now = line();
			if(hasFile)
				file = now;
			bench->all.states.setStored(now == file);
		}
	}
	std::string line() const
	{
		char buffer[LongestLine];
		Text text(buffer, sizeof(buffer));
		bench->all.states.writeKept(text);
		CHECK(text.fits());
		return buffer;
	}
	void set(const Values& values)
	{
		inverter.set(Brand::Flags, { values[0] });
		inverter.set(Brand::Reserve, { values[1] });
		inverter.set(Brand::Power, { values[2] });
	}
	bool order(const char* key, const char* value) { return bench->all.execute(key, value); }
	void save()
	{
		CHECK(order("control", "on") && order("battery_mode", "battery_saver"));
		run(2 * Minute);
	}
	Values present() { return { inverter.registers[Brand::Flags], inverter.registers[Brand::Reserve], inverter.registers[Brand::Power] }; }
	size_t writes() const { return inverter.writes.size(); }
	ControlReport report() const { return bench->all.report(); }
	bool is(Condition condition, SaverStrategy strategy = SaverStrategy::None) const { return report().condition == condition && report().strategy == strategy; }

	const Values Owners = { 0xF0F0, 20, 1500 }, Hold = { 0xF0F0, 100, 2000 }, TopUp = { 0xF0F4, 85, 2000 };	// the other bits of the first are not ours
	SimulatedInverter inverter;
	std::string file;
	bool hasFile = true;
	std::unique_ptr<Bench> bench;
};

static void statesHoldAndTopUp()
{
	ReserveBench b;
	b.run(10 * Minute);
	CHECK(b.writes() == 0 && b.is(Condition::Off));
	b.save();
	CHECK(b.present() == b.Hold && b.writes() == 2 && b.is(Condition::Active, SaverStrategy::Hold));
	CHECK(reportOf(*b.bench).find(",\"modes\":[\"monitor\",\"battery_saver\"],\"fields\":[\"charge_floor\",\"charge_target\",\"top_up_power\"]}") != std::string::npos);
	b.run(Hour);
	CHECK(b.writes() == 2);
	b.inverter.set(ReserveBrand::Charge, { 60 });
	b.run(2 * Minute);
	CHECK(b.present() == b.TopUp && b.writes() == 4 && b.is(Condition::Active, SaverStrategy::TopUp));
	b.inverter.set(ReserveBrand::Charge, { 84 });
	b.run(2 * Minute);
	CHECK(b.writes() == 4);
	b.inverter.set(ReserveBrand::Charge, { 85 });
	b.run(2 * Minute);
	CHECK(b.present() == b.Hold && b.writes() == 6);
	CHECK(b.order("top_up_power", "3000"));
	b.run(2 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 100, 3000 }) && b.writes() == 7 && b.is(Condition::Active, SaverStrategy::Hold));
	CHECK(b.order("battery_mode", "monitor"));
	b.run(3 * Second);
	CHECK(b.is(Condition::BringingBack));
	b.run(2 * Minute);
	CHECK(b.present() == b.Owners && b.writes() == 9 && b.is(Condition::Monitoring) && b.file.empty());
	b.run(Hour);
	CHECK(b.writes() == 9);
}

static void nothingBeforeItIsStored()
{
	ReserveBench b;
	b.hasFile = false;
	b.save();
	CHECK(b.writes() == 0 && b.report().reason == Reason::NotStored);
	b.hasFile = true;
	b.run(Minute);
	CHECK(b.present() == b.Hold);

	ReserveBench odd;	// a reserve the logger could not write again
	odd.inverter.set(ReserveBrand::Reserve, { 5 });
	odd.save();
	CHECK(odd.writes() == 0 && odd.is(Condition::Stopped) && odd.report().reason == Reason::CannotBringBack && odd.file.empty());
}

static void ownersChangesStay()
{
	ReserveBench b;
	b.save();
	b.inverter.set(ReserveBrand::Reserve, { 45 });	// on the inverter's own display
	b.run(3 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 45, 1500 }) && b.report().takenOver && b.is(Condition::Monitoring));
	const size_t before = b.writes();
	b.run(Hour);
	CHECK(b.writes() == before);
	// The saver again: what they set meanwhile is what comes back
	b.save();
	CHECK(b.present() == b.Hold);
	CHECK(b.order("battery_mode", "monitor"));
	b.run(2 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 45, 1500 }));

	// Changed a moment before the saver is turned off, and not read yet
	b.save();
	b.inverter.set(ReserveBrand::Reserve, { 46 });
	CHECK(b.order("battery_mode", "monitor"));
	b.run(2 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 46, 1500 }));

	// On the page
	b.save();
	CHECK(b.order("reserve", "47"));
	b.run(3 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 47, 1500 }) && b.report().takenOver);
}

static void statesOverARestart()
{
	ReserveBench b;
	b.save();
	const ControlSettings saving = b.bench->control.settings();
	const size_t before = b.writes();
	b.start(saving);
	b.run(Minute);
	CHECK(b.writes() == before && b.is(Condition::Active, SaverStrategy::Hold));
	CHECK(b.order("battery_mode", "monitor"));
	b.run(2 * Minute);
	CHECK(b.present() == b.Owners);

	// The power goes at any second, and comes back with the saver or without it
	for(Millis moment = Second; moment < 20 * Second; moment += Second)
	{
		ReserveBench cut;
		CHECK(cut.order("control", "on") && cut.order("battery_mode", "battery_saver"));
		cut.run(Minute + moment);	// it looks that long before it changes anything
		cut.start(saving);
		CHECK(cut.present() == cut.Hold);
		CHECK(cut.order("battery_mode", "monitor"));
		cut.run(moment);
		cut.start(settingsFor(BatteryMode::Monitor));
		CHECK(cut.present() == cut.Owners && cut.file.empty());
	}
}

static void statesWhileControlIsOff()
{
	ReserveBench b;
	b.save();
	const size_t before = b.writes();
	CHECK(b.order("control", "off") && b.order("battery_mode", "monitor") && b.order("top_up_power", "2500"));
	b.run(Hour);
	CHECK(b.writes() == before && b.present() == b.Hold && b.is(Condition::Off) && b.report().reason == Reason::StillChanged);
	CHECK(b.order("control", "on"));
	b.run(2 * Minute);
	CHECK(b.present() == b.Owners && b.report().reason == Reason::None);
}

static void statesWithTrouble()
{
	ReserveBench refusing;
	refusing.inverter.refuseAll = true;
	refusing.save();
	refusing.run(Minute);
	CHECK(refusing.is(Condition::Stopped) && refusing.report().reason == Reason::SettingRefused && refusing.writes() == 1);
	CHECK(refusing.order("battery_mode", "battery_saver"));	// starts again
	refusing.inverter.refuseAll = false;
	refusing.run(3 * Minute);
	CHECK(refusing.present() == refusing.Hold);

	ReserveBench silent;	// carried out, but the answers are lost
	silent.inverter.loseReplies = 2;
	silent.save();
	silent.run(10 * Minute);
	CHECK(silent.present() == silent.Hold && silent.is(Condition::Active, SaverStrategy::Hold));

	ReserveBench unknown;
	unknown.inverter.refusedReads.insert(ReserveBrand::Charge);
	unknown.start();	// the charge was never read
	unknown.save();
	CHECK(unknown.writes() == 0 && unknown.is(Condition::WaitingForInverter));

	ReserveBench nervous;	// a charge that jumps
	nervous.save();
	for(int i = 0; i < 50; i++)
	{
		nervous.inverter.set(ReserveBrand::Charge, { static_cast<uint16_t>(i % 2 ? 90 : 50) });
		nervous.run(Minute);
	}
	CHECK(nervous.writes() <= WriteBudget::MostPerHour && nervous.report().reason != Reason::SettingNotSeen);
	nervous.inverter.set(ReserveBrand::Charge, { 90 });
	nervous.run(Hour);
	CHECK(nervous.present() == nervous.Hold);
	CHECK(nervous.order("battery_mode", "monitor"));
	nervous.run(2 * Minute);
	CHECK(nervous.present() == nervous.Owners);

	ReserveBench gone;
	gone.save();
	gone.inverter.on = false;
	gone.run(10 * Minute);
	gone.inverter.on = true;
	const size_t before = gone.writes();
	gone.run(5 * Minute);
	CHECK(gone.writes() == before && gone.is(Condition::Active, SaverStrategy::Hold));
}

static void statesOfferOnlyTheSaver()
{
	ReserveBench b;
	CHECK(b.order("control", "on"));
	CHECK(!b.order("battery_mode", "auto") && !b.order("battery_mode", "charge") && !b.order("battery_mode", "standby"));
	CHECK(announcedBy(*b.bench) == (std::set<std::string>{ "grid_charge", "reserve", "grid_charge_power", "setting_request", "reading_interval", "battery_mode", "control",
		"strategy", "charge_floor", "charge_target", "top_up_power" }));
	char buffer[2048];
	Text text(buffer, sizeof(buffer));
	writeControlDiscovery(b.bench->monitor, 4, { "dev1", "Solar", "base", "1", "http://192.168.1.2" }, text);
	CHECK(strstr(buffer, "\"ops\":[\"monitor\",\"battery_saver\"]"));
	// The keys must be settings, and each value one that can be written
	const Profile& profile = *b.bench->monitor.profile();
	for(size_t i = 0; i < profile.batteryStates()->keys().size(); i++)
		CHECK(findSetting(profile.settings(), profile.batteryStates()->keys()[i]));
}

// What it was told is not what it shows. It still was this logger.
static void limitedValuesAreBroughtBack()
{
	for(const bool again : { false, true })
	{
		ReserveBench b;
		b.inverter.most[ReserveBrand::Power] = 1800;
		b.save();
		b.run(10 * Minute);
		CHECK(b.present() == b.Owners && b.is(Condition::Stopped) && b.report().reason == Reason::SettingNotSeen && b.file.empty());
		if(again)
			CHECK(b.order("battery_mode", "battery_saver"));
		b.run(10 * Minute);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(2 * Minute);
		CHECK(b.present() == b.Owners && b.is(Condition::Monitoring));
	}
	ReserveBench tooMuch;	// the setting goes up to 8000 W
	CHECK(tooMuch.order("top_up_power", "10000"));
	tooMuch.save();
	tooMuch.run(Minute);
	CHECK(tooMuch.writes() == 0 && tooMuch.is(Condition::Stopped) && tooMuch.report().reason == Reason::LimitsDoNotFit);
	CHECK(tooMuch.order("top_up_power", "3000"));
	tooMuch.run(2 * Minute);
	CHECK(tooMuch.is(Condition::Active, SaverStrategy::Hold));
	CHECK(tooMuch.order("top_up_power", "10000"));
	tooMuch.run(3 * Minute);
	CHECK(tooMuch.present() == tooMuch.Owners && tooMuch.is(Condition::Stopped));
}

// Changed on the display at any moment around a change of the state, or while the rest is brought back
static void displayIsNotOverwritten()
{
	int overwritten = 0;
	for(Millis moment = 0; moment < 40 * Second; moment += Second)
	{
		ReserveBench b;
		b.save();
		b.run(moment);
		b.inverter.set(ReserveBrand::Reserve, { 45 });
		b.inverter.set(ReserveBrand::Charge, { 60 });
		b.run(5 * Minute);
		CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 45, 1500 }) && b.report().takenOver);

		ReserveBench two;
		two.save();
		two.run(moment);
		two.inverter.set(ReserveBrand::Power, { 777 });
		two.run(4 * Second);
		two.inverter.set(ReserveBrand::Reserve, { 46 });
		two.run(5 * Minute);
		CHECK(two.present()[2] == 777);
		overwritten += two.present()[1] != 46;
	}
	CHECK(overwritten <= 2);	// between the last look and the write there is about a second, which Modbus cannot close
}

// Ordered on the page at any moment while the saver changes the same settings
static void ownersOrderIsNeverUndone()
{
	for(Millis moment = 0; moment < 12 * Second; moment += 250)
	{
		ReserveBench b;
		b.save();
		b.inverter.set(ReserveBrand::Charge, { 60 });
		b.bench->run(moment);
		if(!b.order("reserve", "47"))	// its value was just being read
			continue;
		b.run(5 * Minute);
		CHECK(b.present()[1] == 47 && b.present()[2] == 1500 && b.report().takenOver);
	}
}

static void lostLinkDuringAChange()
{
	for(Millis moment = 0; moment < 12 * Second; moment += Second)
	{
		ReserveBench b;
		b.save();
		CHECK(b.order("battery_mode", "monitor"));
		b.run(moment);
		b.inverter.on = false;
		b.run(3 * Minute);
		b.inverter.on = true;
		b.run(10 * Minute);
		CHECK(b.present() == b.Owners && b.is(Condition::Monitoring));
	}
}

// Of another inverter of the same kind, or from a version with another meaning
static void foreignRecordsAreKept()
{
	ReserveBench b;
	b.save();
	const std::string record = b.file;
	const ControlSettings saving = b.bench->control.settings();
	b.inverter.set(ReserveBrand::Mark, { 0xACE2 });
	for(const BatteryMode mode : { BatteryMode::BatterySaver, BatteryMode::Monitor })
	{
		ControlSettings settings = saving;
		settings.mode = mode;
		const size_t before = b.writes();
		b.start(settings);
		CHECK(b.writes() == before && b.file == record && b.report().reason == Reason::RecordUnusable);
		CHECK(b.order("battery_mode", "battery_saver"));
		b.run(2 * Minute);
		CHECK(b.writes() == before && b.file == record && b.is(Condition::Stopped));
	}
	b.inverter.set(ReserveBrand::Mark, { 0xACE1 });	// the first one is back
	b.start(saving);
	CHECK(!b.order("forget_before", "yes") && b.order("battery_mode", "monitor"));
	b.run(2 * Minute);
	CHECK(b.present() == b.Owners);

	ReserveBench given;
	given.save();
	given.inverter.set(ReserveBrand::Mark, { 0xACE2 });
	given.start(settingsFor(BatteryMode::Monitor));
	given.set({ 0, 30, 400 });
	CHECK(!given.order("forget_before", "no") && given.order("forget_before", "yes"));
	given.run(Minute);
	CHECK(given.file.empty() && given.report().reason == Reason::None);
	given.save();
	CHECK(given.order("battery_mode", "monitor"));
	given.run(2 * Minute);
	CHECK(given.present() == (ReserveBench::Values{ 0, 30, 400 }));
}

// The power goes while the limits are changed, at any second
static void limitsOverARestart()
{
	for(Millis moment = Second; moment < 20 * Second; moment += Second)
	{
		ReserveBench b;
		b.save();
		CHECK(b.order("top_up_power", "2500"));
		b.run(moment);
		const bool isSaved = moment % (2 * Second) == 0;	// the limits are in a file of their own, which comes later
		ControlSettings settings = b.bench->control.settings();
		settings.topUpPower = isSaved ? 2500 : 2000;
		b.start(settings);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(2 * Minute);
		CHECK(b.present() == b.Owners && b.file.empty());
	}
}

static void keptLinesAreStrict()
{
	ReserveBench b;
	b.save();
	const std::string good = b.file;
	StateSaver& states = b.bench->all.states;
	CHECK(states.readKept(good.c_str()) && b.line() == good && good.length() < LongestLine);
	for(size_t i = 0; i < good.length(); i++)
	{
		std::string bad = good;
		bad[i] = bad[i] == '1' ? '2' : '1';
		CHECK(!states.readKept(bad.c_str()) && states.isDamaged() && b.line().empty());
		CHECK(!states.readKept(good.substr(0, i).c_str()) || i == 0);
	}
	CHECK(states.readKept("") && !states.isDamaged() && b.line().empty());
}

// ---- What a real inverter may do to it

// Whether it ever was told to charge from the grid up to the level that only holds. It would do that for good if the logger died there.
static bool chargedToTheTop(const ReserveBench& b, const ReserveBench::Values& before)
{
	bool fromGrid = before[0] & 4, bad = false;
	uint16_t reserve = before[1];
	for(const RecordedWrite& write : b.inverter.writes)
	{
		if(!write.carriedOut)
			continue;
		if(write.start == ReserveBrand::Flags)
			fromGrid = write.values[0] & 4;
		if(write.start == ReserveBrand::Reserve)
			reserve = write.values[0];
		bad = bad || (fromGrid && reserve > 85);
	}
	return bad;
}

static void halfwayDoesNoHarm()
{
	for(const ReserveBench::Values& owners : { ReserveBench::Values{ 0xF0F0, 20, 1500 }, { 0xF0F4, 20, 1500 }, { 0xF0F0, 100, 1500 } })
		for(const uint16_t last : { uint16_t(80), uint16_t(60) })	// turned off while holding, or topping up
		{
			ReserveBench b;
			b.set(owners);
			b.save();
			for(const uint16_t charge : { uint16_t(60), uint16_t(85), last })
			{
				b.inverter.set(ReserveBrand::Charge, { charge });
				b.run(3 * Minute);
			}
			CHECK(b.present() == (last == 60 ? b.TopUp : b.Hold));
			CHECK(b.order("battery_mode", "monitor"));
			b.run(3 * Minute);
			CHECK(b.present() == owners && b.file.empty() && !chargedToTheTop(b, owners));
		}
	// Also when one of them is refused all the time. Charging from the grid stays on then, so the level must not go up
	ReserveBench stuck;
	const ReserveBench::Values owners = { 0xF0F0, 100, 1500 };
	stuck.set(owners);
	stuck.save();
	stuck.inverter.set(ReserveBrand::Charge, { 60 });
	stuck.run(3 * Minute);
	stuck.inverter.refusedWrites = { ReserveBrand::Flags };
	CHECK(stuck.order("battery_mode", "monitor"));
	stuck.run(Hour);
	CHECK(stuck.present() == (ReserveBench::Values{ 0xF0F4, 85, 1500 }) && stuck.is(Condition::Stopped) && !stuck.file.empty());
}

// Wrong for one reading of each, such as zeros while the inverter starts
static void wrongReadingsAreNotBelieved()
{
	for(Millis moment = 0; moment < 32 * Second; moment += 3 * Second)
		for(const bool restarts : { false, true })
		{
			ReserveBench b;
			b.save();
			const ControlSettings saving = b.bench->control.settings();
			const std::string record = b.file;
			b.run(moment);
			b.set({ 0, 0, 0 });
			if(restarts)
				b.start(saving, 31 * Second);
			else
				b.run(31 * Second);
			b.set(b.Hold);
			b.run(5 * Minute);
			CHECK(b.present() == b.Hold && b.file == record && b.is(Condition::Active, SaverStrategy::Hold));
			CHECK(b.order("battery_mode", "monitor"));
			b.set({ 0, 0, 0 });
			b.run(5 * Second);
			b.set(b.Hold);
			b.run(5 * Minute);
			CHECK(b.present() == b.Owners && b.file.empty());
		}
	ReserveBench first;	// what is stored as the owner's
	CHECK(first.order("control", "on"));
	first.set({ 0, 10, 0 });
	CHECK(first.order("battery_mode", "battery_saver"));
	first.run(50 * Second);	// as long as an inverter may need to start
	first.set(first.Owners);
	first.run(3 * Minute);
	CHECK(first.present() == first.Hold);
	CHECK(first.order("battery_mode", "monitor"));
	first.run(3 * Minute);
	CHECK(first.present() == first.Owners);
}

// Turned off while the inverter has not settled the last change
static void turningOffAlwaysBringsBack()
{
	for(Millis moment = 0; moment < 190 * Second; moment += 5 * Second)
	{
		ReserveBench b;
		b.inverter.most[ReserveBrand::Power] = 1800;
		CHECK(b.order("control", "on") && b.order("battery_mode", "battery_saver"));
		b.run(moment);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(10 * Minute);
		CHECK(b.present() == b.Owners && b.is(Condition::Monitoring) && b.file.empty());
	}
	for(Millis moment = 0; moment < 12 * Second; moment += Second)
	{
		ReserveBench b;
		CHECK(b.order("control", "on") && b.order("battery_mode", "battery_saver"));
		while(!b.writes())
			b.run(Second);
		b.inverter.refuseNext = 1;
		b.run(moment);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(10 * Minute);
		CHECK(b.present() == b.Owners && b.is(Condition::Monitoring) && b.file.empty());
	}
}

static void oneRefusalDoesNotStopTheRest()
{
	ReserveBench once;
	once.save();
	once.inverter.set(ReserveBrand::Charge, { 60 });
	once.run(3 * Minute);
	once.inverter.refuseNext = 1;
	CHECK(once.order("battery_mode", "monitor"));
	once.run(5 * Minute);
	CHECK(once.present() == once.Owners && once.is(Condition::Monitoring));

	ReserveBench always;
	always.save();
	always.inverter.set(ReserveBrand::Charge, { 60 });
	always.run(3 * Minute);
	always.inverter.refusedWrites = { ReserveBrand::Power };
	CHECK(always.order("battery_mode", "monitor"));
	always.run(Minute);
	CHECK(always.present() == (ReserveBench::Values{ 0xF0F0, 20, 2000 }) && always.is(Condition::BringingBack));
	always.run(10 * Minute);
	const size_t before = always.writes();
	CHECK(always.is(Condition::Stopped) && always.report().reason == Reason::SettingRefused && !always.file.empty());
	always.run(6 * Hour);
	CHECK(always.writes() == before);	// not for ever
	always.inverter.refusedWrites.clear();
	CHECK(always.order("battery_mode", "monitor"));
	always.run(3 * Minute);
	CHECK(always.present() == always.Owners && always.file.empty());
}

// The inverter keeps less than it is told, and the logger does not learn that from the write
static void limitedValuesAreNotTheOwners()
{
	for(size_t lost = 0; lost < 3; lost++)
	{
		ReserveBench b;
		b.inverter.most[ReserveBrand::Power] = 1800;
		CHECK(b.order("control", "on") && b.order("battery_mode", "battery_saver"));
		while(b.writes() < lost && !b.is(Condition::Stopped))
			b.run(Second);
		b.inverter.loseReplies = 1;
		b.run(20 * Minute);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(5 * Minute);
		CHECK(b.present() == b.Owners);
	}
	ReserveBench rounding;	// to more than it was told
	rounding.inverter.least[ReserveBrand::Power] = 2500;
	rounding.save();
	CHECK(rounding.present()[2] == 2500);
	rounding.inverter.least.clear();
	rounding.run(10 * Minute);
	CHECK(rounding.present() == rounding.Owners && rounding.report().reason == Reason::SettingNotSeen);
	for(const Millis moment : { 65 * Second, 70 * Second, 80 * Second, 140 * Second })
	{
		ReserveBench b;
		b.inverter.most[ReserveBrand::Power] = 1800;
		CHECK(b.order("control", "on") && b.order("battery_mode", "battery_saver"));
		b.run(moment);
		b.start(b.bench->control.settings());
		b.run(10 * Minute);
		CHECK(b.order("battery_mode", "monitor"));
		b.run(5 * Minute);
		CHECK(b.present() == b.Owners && b.file.empty());
	}
}

static void oneLowReadingStartsNothing()
{
	ReserveBench b;
	b.save();
	const size_t before = b.writes();
	for(int i = 0; i < 10; i++)
	{
		b.inverter.set(ReserveBrand::Charge, { 0 });
		b.run(20 * Second);
		b.inverter.set(ReserveBrand::Charge, { 80 });
		b.run(20 * Second);
	}
	CHECK(b.writes() == before && b.is(Condition::Active, SaverStrategy::Hold));
	b.inverter.set(ReserveBrand::Charge, { 60 });
	b.run(3 * Minute);
	CHECK(b.present() == b.TopUp);

	ReserveBench low;	// from the beginning: not first to the one state and then to the other
	low.inverter.set(ReserveBrand::Charge, { 50 });
	low.run(Minute);
	CHECK(low.order("control", "on") && low.order("battery_mode", "battery_saver"));
	low.run(3 * Minute);
	CHECK(low.present() == low.TopUp && low.writes() == 3);
}

// On the display, back to exactly what they had before
static void ownersOldValueStaysToo()
{
	int overwritten = 0;
	for(Millis moment = 0; moment < 40 * Second; moment += Second)
	{
		ReserveBench b;
		b.save();
		b.run(moment);
		b.inverter.set(ReserveBrand::Charge, { 60 });
		b.run(Minute);	// it begins about now
		b.inverter.set(ReserveBrand::Reserve, { 20 });
		b.run(5 * Minute);
		overwritten += b.present()[1] != 20;
	}
	CHECK(overwritten <= 2);	// see displayIsNotOverwritten()
}

// Somebody set some of it while the logger did not look. Only they know which of both they want
static void ownerIsAskedAfterABreak()
{
	const ReserveBench::Values had = { 0xF0F4, 20, 1500 }, byHand = { 0xF0F0, 50, 800 };
	const ReserveBench::Values mixed = { 0xF0F4, 50, 800 };	// off is also what battery saver sets, so that one counts as not touched
	for(const bool isUnplugged : { false, true })
		for(const bool keeps : { false, true })
		{
			ReserveBench b;
			b.set(had);
			b.save();
			const ControlSettings saving = b.bench->control.settings();
			if(!isUnplugged)
			{
				CHECK(b.order("control", "off") && b.order("battery_mode", "monitor"));
				b.run(Hour);
			}
			b.set(byHand);
			const size_t before = b.writes();
			if(isUnplugged)
				b.start(saving);
			else
				CHECK(b.order("control", "on"));
			b.run(5 * Minute);
			CHECK(b.present() == byHand && b.is(Condition::Stopped) && b.report().reason == Reason::ChangedMeanwhile && !b.file.empty());
			CHECK(b.order("charge_floor", "55"));	// is no answer
			b.run(5 * Minute);
			CHECK(b.writes() == before && b.is(Condition::Stopped) && b.report().reason == Reason::ChangedMeanwhile);
			CHECK(keeps ? b.order("forget_before", "yes") : b.order("battery_mode", "monitor"));
			if(isUnplugged && keeps)	// the saver is still wanted, and begins with these
			{
				b.run(3 * Minute);
				CHECK(b.is(Condition::Active, SaverStrategy::Hold) && b.order("battery_mode", "monitor"));
			}
			b.run(5 * Minute);
			CHECK(b.present() == (keeps ? mixed : had) && b.is(Condition::Monitoring) && b.file.empty());
		}
}

// The mode is taken while nobody knows what the inverter offers
static void otherModesBringBackToo()
{
	ReserveBench b;
	b.save();
	b.inverter.on = false;
	b.run(2 * Minute);
	CHECK(b.order("battery_mode", "auto"));
	b.inverter.on = true;
	b.run(5 * Minute);
	CHECK(b.present() == b.Owners && b.file.empty() && b.is(Condition::NotSupported));
}

static void onlyWhatWasTouchedIsKept()
{
	ReserveBench b;
	b.save();
	CHECK(b.order("control", "off"));
	b.run(Minute);
	b.inverter.set(ReserveBrand::Power, { 800 });
	CHECK(b.order("control", "on"));
	b.run(3 * Minute);
	CHECK(b.report().reason == Reason::ChangedMeanwhile && b.order("forget_before", "yes") && b.order("battery_mode", "monitor"));
	b.run(5 * Minute);
	CHECK(b.present() == (ReserveBench::Values{ 0xF0F0, 20, 800 }) && b.file.empty());
}

static void sleepIsNotTheEnd()
{
	ReserveBench b;
	b.save();
	b.inverter.on = false;
	b.run(5 * Minute);
	CHECK(b.order("battery_mode", "monitor"));
	b.run(Hour);
	CHECK(b.is(Condition::BringingBack));	// or the owner would unplug the logger, which has the only record
	CHECK(b.order("control", "off"));
	b.run(Minute);
	CHECK(b.is(Condition::Off) && b.report().reason == Reason::StillChanged);
}

// An inverter with so many settings that the limits on writes matter
struct SlotBench
{
	using Values = std::vector<uint16_t>;
	static constexpr uint16_t Count = 2 * SlotBrand::Slots;

	explicit SlotBench(const Values& owners) : owners(owners)
	{
		for(uint16_t i = 0; i < Count; i++)
			inventedWrites.insert({ SlotBrand::Levels + i, 1 });
		inverter.set(SlotBrand::Mark, { 0xACE1, 80 });
		inverter.set(SlotBrand::Levels, owners);
		start(ControlSettings());
		run(Minute);
	}
	~SlotBench() { inventedWrites.clear(); }

	void start(ControlSettings settings)
	{
		static const SlotBrand brand;
		static const Profile* const brands[] = { &brand };
		bench.reset(new Bench(inverter, bench ? bench->now : 0, brands));
		CHECK(bench->all.states.readKept(file.c_str()));
		bench->control.apply(settings);
	}
	void run(Millis time)
	{
		for(Millis passed = 0; passed < time; passed += Second)
		{
			bench->run(Second);
			char buffer[LongestLine];
			Text line(buffer, sizeof(buffer));
			bench->all.states.writeKept(line);
			file = buffer;
			bench->all.states.setStored(true);
			for(; seen < inverter.writes.size(); seen++)
				look(inverter.writes[seen]);
		}
	}
	// Charging from the grid up to more than the owner ever wanted there
	void look(const RecordedWrite& write)
	{
		if(!write.carriedOut)
			return;
		const int slot = (write.start - SlotBrand::Levels) % SlotBrand::Slots;
		const uint16_t level = inverter.registers[SlotBrand::Levels + slot];
		const bool isTheirs = owners[static_cast<size_t>(slot) + SlotBrand::Slots] && level == owners[static_cast<size_t>(slot)];
		chargedToTheTop = chargedToTheTop || (inverter.registers[SlotBrand::Sources + slot] && level > 85 && !isTheirs);
	}
	bool order(const char* key, const char* value) { return bench->all.execute(key, value); }
	void charge(uint16_t percent) { inverter.set(SlotBrand::Charge, { percent }); }
	void hold()
	{
		CHECK(order("control", "on") && order("battery_mode", "battery_saver"));
		run(3 * Minute);
		CHECK(present() == Hold);
	}
	void topUp()
	{
		run(61 * Minute);	// until the limit has room for starting and ending it
		charge(60);
		run(3 * Minute);
		CHECK(present() == TopUp);
	}
	Values present()
	{
		Values values;
		for(uint16_t i = 0; i < Count; i++)
			values.push_back(inverter.registers[SlotBrand::Levels + i]);
		return values;
	}

	const Values Hold = { 100, 100, 100, 100, 100, 100, 0, 0, 0, 0, 0, 0 }, TopUp = { 85, 85, 85, 85, 85, 85, 1, 1, 1, 1, 1, 1 };
	const Values owners;
	SimulatedInverter inverter;
	std::string file;
	std::unique_ptr<Bench> bench;
	size_t seen = 0;
	bool chargedToTheTop = false;
};

static void endingIsNotHeldUpByARefusal()
{
	for(const bool turnsOff : { false, true })
	{
		SlotBench b({ 20, 20, 20, 20, 20, 20, 0, 0, 0, 0, 0, 0 });
		b.hold();
		b.topUp();
		b.inverter.refuseNext = 1;
		b.charge(85);
		if(turnsOff)
			CHECK(b.order("battery_mode", "monitor"));
		b.run(4 * Minute);
		CHECK(b.present() == b.owners);	// the saver has stopped
	}
}

// Each "busy" is asked again, until the limit is reached in the middle of a change
static void endingIsNotHeldUpByABusyInverter()
{
	for(size_t busy = 7; busy <= 10; busy++)
		for(const bool turnsOff : { false, true })
		{
			SlotBench b({ 20, 20, 20, 20, 20, 20, 0, 0, 0, 0, 0, 0 });
			b.hold();
			b.run(61 * Minute);
			b.inverter.refusal = 6;
			b.charge(60);
			const size_t before = b.inverter.writes.size();
			for(int i = 0; i < 300; i++)	// the first ones twice, and then the last one that the limit has room for
			{
				const size_t written = b.inverter.writes.size() - before;
				const bool isBusy = (written < busy / 2 * 3 && written % 3 < 2) || written == WriteBudget::MostPerHour - 1 || (busy % 2 && written == WriteBudget::MostPerHour - 2);
				b.inverter.refuseNext = isBusy;
				b.run(Second);
			}
			b.inverter.refuseNext = 0;
			b.charge(85);
			if(turnsOff)
				CHECK(b.order("battery_mode", "monitor"));
			b.run(10 * Minute);
			for(uint16_t slot = 0; slot < SlotBrand::Slots; slot++)
				CHECK(b.inverter.registers[SlotBrand::Sources + slot] == 0);
		}
}

// It restarts at each write, and does not carry it out
static void noEndlessTriesWithoutALink()
{
	SlotBench b({ 20, 20, 20, 20, 20, 20, 0, 0, 0, 0, 0, 0 });
	b.hold();
	const size_t before = b.inverter.writes.size();
	CHECK(b.order("battery_mode", "monitor"));
	const uint64_t end = b.inverter.time() + 12 * Hour;
	while(b.inverter.time() < end)
	{
		const size_t written = b.inverter.writes.size();
		b.inverter.loseRequests = 1;
		b.run(Second);
		if(b.inverter.writes.size() == written)
			continue;
		b.inverter.on = false;
		b.run(70 * Second);
		b.inverter.on = true;
	}
	CHECK(b.inverter.writes.size() - before <= 12 * WriteBudget::MostPerHour + SlotBench::Count);
	b.inverter.loseRequests = 0;
	b.run(25 * Hour);	// the limit of a day
	CHECK(b.present() == b.owners && b.file.empty());
}

static void noLevelRisesWhileChargingIsStuck()
{
	SlotBench b({ 95, 95, 95, 20, 95, 95, 0, 0, 0, 0, 0, 0 });
	b.hold();
	b.topUp();
	b.inverter.refusedWrites = { SlotBrand::Sources };
	CHECK(b.order("battery_mode", "monitor"));
	b.run(Hour);
	CHECK(!b.chargedToTheTop && b.present() == (SlotBench::Values{ 85, 85, 85, 20, 85, 85, 1, 0, 0, 0, 0, 0 }));
	// Something orders it again and again
	const size_t before = b.inverter.writes.size();
	for(int i = 0; i < 5 * 60; i++)
	{
		CHECK(b.order("battery_mode", "monitor"));
		b.run(Minute);
	}
	CHECK(b.inverter.writes.size() - before <= 6 * WriteBudget::MostPerHour);
	b.inverter.refusedWrites.clear();
	b.run(2 * Hour);
	CHECK(b.order("battery_mode", "monitor"));
	b.run(5 * Minute);
	CHECK(b.present() == b.owners && b.file.empty());
}

static void lostWriteAndWrongReading()
{
	for(size_t nth = 1; nth <= SlotBench::Count; nth++)
		for(const bool turnsOff : { true, false })
		{
			SlotBench b({ 20, 20, 20, 20, 20, 20, 0, 0, 0, 0, 0, 0 });
			b.hold();
			b.topUp();
			const size_t before = b.inverter.writes.size();
			b.charge(85);
			if(turnsOff)
				CHECK(b.order("battery_mode", "monitor"));
			while(b.inverter.writes.size() + 1 < before + nth)
				b.run(Second);
			b.inverter.loseRequests = 1;
			while(b.inverter.writes.size() < before + nth)
				b.run(Second);
			b.inverter.wrongReads = 1;
			b.run(20 * Minute);
			CHECK(b.order("battery_mode", "monitor"));
			b.run(10 * Minute);
			CHECK(b.present() == b.owners && b.file.empty());
		}
}

// The answer is lost, and a moment later the owner changes something else
static void cancelledWithoutAnAnswer()
{
	for(size_t nth = 2; nth <= 6; nth++)
		for(Millis moment = 0; moment < 5 * Second; moment += Second)
		{
			SlotBench b({ 20, 20, 20, 20, 20, 20, 0, 0, 0, 0, 0, 0 });
			b.hold();
			b.run(61 * Minute);
			const size_t before = b.inverter.writes.size();
			b.charge(60);
			while(b.inverter.writes.size() + 1 < before + nth)
				b.run(Second);
			b.inverter.loseReplies = 1;
			while(b.inverter.writes.size() < before + nth)
				b.run(Second);
			b.run(moment);
			b.bench->all.states.cancel();
			CHECK(b.order("battery_mode", "monitor"));
			b.run(10 * Minute);
			CHECK(b.present() == b.owners && b.file.empty());
		}
}

// Refusals, lost messages, wrong readings, no link, restarts and orders, in any order. In the end the owner has what they had
static void allThatCanHappen()
{
	for(uint32_t seed = 1; seed <= 60; seed++)
	{
		std::mt19937 chance(seed);
		const auto below = [&](uint32_t most) { return static_cast<uint32_t>(chance() % most); };
		SlotBench::Values owners;
		for(uint16_t i = 0; i < SlotBench::Count; i++)
			owners.push_back(static_cast<uint16_t>(i < SlotBrand::Slots ? 5 * below(21) : below(2)));
		SlotBench b(owners);
		CHECK(b.order("control", "on") && b.order("battery_mode", "battery_saver"));
		for(int i = 0; i < 60; i++)
		{
			switch(below(10))
			{
				case 0: case 1: b.charge(static_cast<uint16_t>(50 + 5 * below(11))); break;
				case 2: b.inverter.refuseNext = static_cast<int>(1 + below(4)); break;
				case 3: b.inverter.loseReplies = static_cast<int>(1 + below(3)); break;
				case 4: b.inverter.loseRequests = 1; break;
				case 5: b.inverter.wrongReads = 1; break;
				case 6:
					b.inverter.on = false;
					b.run((1 + below(200)) * Second);
					b.inverter.on = true;
					break;
				case 7: b.start(b.bench->control.settings()); break;
				case 8: b.order("battery_mode", below(3) ? "battery_saver" : "monitor"); break;
				case 9: b.order("charge_target", below(2) ? "85" : "75"); break;
			}
			b.run((1 + below(below(2) ? 30 : 900)) * Second);
		}
		b.inverter.refuseNext = b.inverter.loseReplies = b.inverter.loseRequests = b.inverter.wrongReads = 0;
		for(int i = 0; i < 2; i++)	// the second one is the answer, if it had to ask
		{
			CHECK(b.order("battery_mode", "monitor"));
			b.run(90 * Minute);
		}
		if(b.present() != owners || !b.file.empty() || b.chargedToTheTop)
			printf("seed %u\n", static_cast<unsigned>(seed));
		CHECK(b.present() == owners && b.file.empty() && !b.chargedToTheTop);
	}
}

// More to write than the limit has room for
static void toppingUpAlwaysEnds()
{
	SlotBench b({ 20, 30, 40, 50, 60, 100, 0, 1, 0, 0, 1, 0 });
	b.hold();
	b.run(2 * Hour);
	const size_t before = b.inverter.writes.size();
	for(int i = 0; i < 24; i++)
	{
		b.charge(60);
		b.run(30 * Minute);
		CHECK(b.present() == b.TopUp || b.present() == b.Hold);
		b.charge(85);
		b.run(5 * Minute);
		CHECK(b.present() == b.Hold);
	}
	const size_t written = b.inverter.writes.size() - before;
	CHECK(written <= WriteBudget::MostPerDay + SlotBench::Count && written >= 4 * SlotBench::Count);
	CHECK(b.order("battery_mode", "monitor"));
	b.run(5 * Minute);
	CHECK(b.present() == b.owners && !b.chargedToTheTop);
}

// As long as the line can get, with what the inverter had and with the limits
static void theRecordAlwaysFits()
{
	static const WideBrand brand;
	static const Profile* const brands[] = { &brand };
	for(uint16_t i = 0; i < BatteryStates::Most; i++)
		inventedWrites.insert({ WideBrand::First + i, 1 });
	for(size_t wide = 0; wide < BatteryStates::Most; wide++)
	{
		SimulatedInverter inverter;
		inverter.set(WideBrand::Mark, { 0xACE1, 80 });
		for(size_t i = 0; i < BatteryStates::Most; i++)
			inverter.set(WideBrand::First + static_cast<int>(i), { static_cast<uint16_t>(i < wide ? 12000 : 1000) });
		Bench bench(inverter, 0, brands);
		StateSaver& states = bench.all.states;
		const auto run = [&](Millis time)
		{
			for(Millis passed = 0; passed < time; passed += Second)
			{
				bench.run(Second);
				char buffer[LongestLine];
				Text line(buffer, sizeof(buffer));
				states.writeKept(line);
				CHECK(line.fits());
				states.setStored(line.fits());
			}
		};
		run(Minute);
		CHECK(bench.all.execute("charge_floor", "0") && bench.all.execute("charge_target", "5") && bench.all.execute("top_up_power", "0"));
		CHECK(bench.all.execute("control", "on") && bench.all.execute("battery_mode", "battery_saver"));
		run(3 * Minute);
		const bool starts = bench.all.report().condition == Condition::Active;
		CHECK(starts || bench.all.report().reason == Reason::CannotBringBack);
		CHECK(bench.all.execute("charge_target", "100") && bench.all.execute("charge_floor", "95") && bench.all.execute("top_up_power", "20000"));
		run(5 * Minute);
		CHECK(bench.all.report().condition == Condition::Active || bench.all.report().condition == Condition::Stopped);
	}
	inventedWrites.clear();
}

static void statesOfEveryProfileFit()
{
	static const ReserveBrand reserve;
	static const SlotBrand slots;
	std::vector<const Profile*> all = { &reserve, &slots };
	for(const Profile* profile : detectableProfiles())
		all.push_back(profile);
	for(const Profile* profile : all)
	{
		const BatteryStates* const states = profile->batteryStates();
		if(!states)
			continue;
		CHECK(states->keys().size() > 0 && states->keys().size() <= BatteryStates::Most && states->sources() < states->keys().size());
		for(size_t i = 0; i < states->keys().size(); i++)
			CHECK(findSetting(profile->settings(), states->keys()[i]));
	}
}

// ---- The experiment: battery saver where nobody has reported yet that it works

// Three slots as its owner has them, and what else is in the same registers
struct DeyeBench
{
	using Values = std::vector<uint16_t>;
	static constexpr uint16_t ManagedBy = 111, TimeOfUse = 146, Levels = 166, Sources = 172, Charge = 588;

	DeyeBench() : inverter(deye()), bench(inverter)
	{
		settingWritesAllowed = true;
		inverter.set(ManagedBy, { 1 });
		inverter.set(115, { 10 });
		inverter.set(142, { 1, 9000, 0, 1, 0x0100 | 0x1F << 1 });
		inverter.set(148, { 0, 500, 900, 1300, 1730, 2200, 5000, 5000, 5000, 5000, 5000, 5000 });
		inverter.set(Levels, { 20, 20, 30, 30, 40, 100 });
		inverter.set(Sources, { 0x0020, 2, 3, 1, 0, 0 });
		inverter.set(178, { 0xAA9A });
		inverter.set(Charge, { 80 });
		owners = present();
		run(3 * Minute);
	}
	~DeyeBench() { settingWritesAllowed = false; }

	void run(Millis time)
	{
		for(Millis passed = 0; passed < time; passed += Second)
		{
			bench.run(Second);
			bench.all.states.setStored(true);
		}
	}
	Values present()
	{
		Values all = { inverter.registers[TimeOfUse] };
		for(uint16_t i = 0; i < 12; i++)
			all.push_back(inverter.registers[Levels + i]);
		return all;
	}
	bool order(const char* key, const char* value) { return bench.all.execute(key, value); }
	bool has(const char* part) const { return reportOf(bench).find(part) != std::string::npos; }
	bool isHidden() const { return !has("\"experimental\"") && !has("\"modes\""); }

	SimulatedInverter inverter;
	Bench bench;
	Values owners;
};

static void experimentIsTheOwnersChoice()
{
	DeyeBench b;
	CHECK(b.has("\"experimental\":\"off\"") && !b.has("\"modes\"") && !b.order("experimental", "on"));	// control is off
	CHECK(b.order("control", "on") && !b.order("battery_mode", "battery_saver") && !b.order("experimental", "yes"));
	const std::set<std::string> before = announcedBy(b.bench);
	CHECK(b.order("experimental", "on") && b.order("experimental", "on"));
	b.run(10 * Minute);
	CHECK(b.has("\"experimental\":\"on\"") && b.has(",\"modes\":[\"monitor\",\"battery_saver\"],\"fields\":[\"charge_floor\",\"charge_target\"]}") && b.bench.writes() == 0);
	std::set<std::string> after = announcedBy(b.bench);
	CHECK(after.size() == before.size() + 5);
	for(const char* key : { "battery_mode", "control", "strategy", "charge_floor", "charge_target" })
		CHECK(after.erase(key) == 1);
	CHECK(after == before);

	CHECK(b.order("battery_mode", "battery_saver") && b.order("saver_max_power", "20000"));
	b.run(5 * Minute);
	const DeyeBench::Values hold = { 0x01FF, 100, 100, 100, 100, 100, 100, 0x0020, 2, 2, 0, 0, 0 };	// the generator and the other bits stay as they were
	CHECK(b.present() == hold && b.bench.all.report().strategy == SaverStrategy::Hold);
	char buffer[320];
	const auto plan = [&](size_t index)
	{
		Text text(buffer, sizeof(buffer));
		CHECK(b.bench.all.states.writePlan(index, "", text) && text.fits());
		return std::string(buffer);
	};
	CHECK(plan(2) == "{\"name\":\"Slot 3 charges from\",\"now\":\"Generator\",\"had\":\"Grid, generator\",\"hold\":\"Generator\",\"topup\":\"Grid, generator\"}");
	CHECK(plan(6) == "{\"name\":\"Battery in slot 1\",\"now\":\"100 %\",\"had\":\"20 %\",\"hold\":\"100 %\",\"topup\":\"85 %\"}");
	CHECK(plan(13) == "{\"name\":\"Days of time of use\",\"now\":\"Every day\",\"had\":\"Mon Tue Wed Thu Fri\",\"hold\":\"Every day\",\"topup\":\"Every day\"}");
	Text none(buffer, sizeof(buffer));
	CHECK(!b.bench.all.states.writePlan(14, "", none));

	b.run(Hour);
	b.inverter.set(DeyeBench::Charge, { 60 });
	b.run(5 * Minute);
	CHECK(b.present() == (DeyeBench::Values{ 0x01FF, 85, 85, 85, 85, 85, 85, 0x0021, 3, 3, 1, 1, 1 }) && b.bench.all.report().strategy == SaverStrategy::TopUp);
	b.inverter.set(DeyeBench::Charge, { 85 });
	b.run(5 * Minute);
	CHECK(b.present() == hold);

	CHECK(b.order("experimental", "off"));
	b.run(5 * Second);
	CHECK(b.has("\"condition\":\"bringing_back\"") && b.has("\"modes\":[\"monitor\"]") && b.has("\"experimental\":\"off\"") && !b.order("battery_mode", "battery_saver"));
	CHECK(announcedBy(b.bench) == before);
	b.run(5 * Minute);
	CHECK(b.present() == b.owners && !b.has("\"modes\"") && b.has("\"experimental\":\"off\""));
}

static void textsFitTheInverter()
{
	DeyeBench b;
	CHECK(b.has("\"text\":\"Off\"") && b.order("control", "on") && b.order("experimental", "on"));
	b.run(Second);
	CHECK(b.has("\"text\":\"Monitoring only. Nothing is written\""));
	b.inverter.refusedWrites = { DeyeBench::Levels };
	CHECK(b.order("battery_mode", "battery_saver"));
	b.run(10 * Minute);
	CHECK(b.present() == b.owners && b.has("\"text\":\"Stopped. The inverter has its settings from before battery saver. The inverter refused one of the settings that battery saver changes\""));
	SimulatedInverter inverter = sofar();
	Bench window(inverter);
	window.run(Minute);
	CHECK(reportOf(window).find("\"text\":\"Off. A battery window written before stays in force\"") != std::string::npos);
}

// Then the inverter no longer stops charging at the target by itself
static void noTopUpWhenTheVoltageCounts()
{
	for(const bool isToppingUp : { false, true })
	{
		DeyeBench b;
		CHECK(b.order("control", "on") && b.order("experimental", "on") && b.order("battery_mode", "battery_saver"));
		b.run(Hour + 10 * Minute);
		const auto charges = [&b] { return (b.inverter.registers[DeyeBench::Sources] & 1) != 0; };
		if(isToppingUp)
		{
			b.inverter.set(DeyeBench::Charge, { 50 });
			b.run(5 * Minute);
			CHECK(charges());
		}
		b.inverter.set(DeyeBench::ManagedBy, { 0 });
		b.inverter.set(DeyeBench::Charge, { 50 });
		b.run(5 * Minute);
		CHECK(!charges());
		b.run(2 * Hour);
		CHECK(!charges() && b.bench.all.report().strategy == SaverStrategy::Hold);
	}
}

static void noTopUpWhileItIsUnknownWhatCounts()
{
	DeyeBench b;
	CHECK(b.order("control", "on") && b.order("experimental", "on") && b.order("battery_mode", "battery_saver"));
	b.run(Hour + 10 * Minute);
	b.inverter.refusedReads = { DeyeBench::ManagedBy };
	b.inverter.set(DeyeBench::ManagedBy, { 0 });
	b.run(10 * Minute);
	b.inverter.set(DeyeBench::Charge, { 50 });
	b.run(Hour);
	CHECK(!(b.inverter.registers[DeyeBench::Sources] & 1));
	b.inverter.refusedReads.clear();	// it is asked for again when the inverter was gone
	b.inverter.set(DeyeBench::ManagedBy, { 1 });
	b.inverter.on = false;
	b.run(5 * Minute);
	b.inverter.on = true;
	b.run(10 * Minute);
	CHECK(b.inverter.registers[DeyeBench::Sources] & 1);
}

static void experimentIsOnlyShownWhereItCanWork()
{
	DeyeBench b;
	CHECK(b.order("control", "on"));
	for(const uint16_t managedBy : std::vector<uint16_t>{ 2, 0 })	// no battery, or one that is managed by its voltage
	{
		b.inverter.set(DeyeBench::ManagedBy, { managedBy });
		b.run(2 * Minute);
		CHECK(b.isHidden() && !b.order("experimental", "on"));
		b.inverter.set(DeyeBench::ManagedBy, { 1 });
		b.run(2 * Minute);
		CHECK(b.has("\"experimental\":\"off\""));
	}
	b.inverter.refusedReads.insert(DeyeBench::Charge);
	b.run(5 * Minute);
	CHECK(b.isHidden() && !b.order("experimental", "on"));
	DeyeBench other;
	other.inverter.refusedReads = { DeyeBench::Levels };
	other.run(5 * Minute);
	CHECK(other.isHidden());
	// Once it is on, it does not hide: the owner must be able to turn it off
	DeyeBench on;
	CHECK(on.order("control", "on") && on.order("experimental", "on"));
	on.inverter.set(DeyeBench::ManagedBy, { 2 });
	on.run(2 * Minute);
	CHECK(on.has("\"experimental\":\"on\"") && on.order("experimental", "off"));
	on.run(Second);
	CHECK(on.isHidden());

	// Not where it has a window, or was tried
	SimulatedInverter inverter = sofar();
	Bench window(inverter);
	window.control.apply(settingsFor(BatteryMode::Monitor));
	window.run(2 * Minute);
	CHECK(!window.all.execute("experimental", "on") && reportOf(window).find("experimental") == std::string::npos);
	ReserveBench tried;
	CHECK(tried.order("control", "on") && !tried.order("experimental", "on") && reportOf(*tried.bench).find("experimental") == std::string::npos);
}

// It was allowed for one family. The logger may have moved to another one since, or the mode is from there
static void experimentIsForOneFamily()
{
	for(const uint16_t allowedFor : std::vector<uint16_t>{ 0, 1234 })
	{
		DeyeBench b;
		ControlSettings settings = settingsFor(BatteryMode::BatterySaver);
		settings.experimentFor = allowedFor;
		b.bench.control.apply(settings);
		b.run(Hour);
		CHECK(b.bench.writes() == 0 && b.has("\"experimental\":\"off\"") && b.has("\"condition\":\"not_supported\""));
	}
	DeyeBench b;
	ControlSettings settings = settingsFor(BatteryMode::BatterySaver), back;
	settings.experimentFor = experimentOf(*b.bench.monitor.profile());
	CHECK(settings.experimentFor && parseSettings(stored(settings).c_str(), back) && back == settings);
	b.bench.control.apply(back);
	b.run(5 * Minute);
	CHECK(b.bench.all.report().condition == Condition::Active);
}

// Something sets one of them all the time. That one is left alone, and the others are brought back
static void aSettingThatNeverRests()
{
	for(const bool saves : { false, true })
	{
		ReserveBench b;
		b.save();
		CHECK(b.present() == b.Hold && (saves || b.order("battery_mode", "monitor")));
		for(int i = 0; i < 20 * 60; i++)
		{
			if(i % 7 == 0)
				b.inverter.set(ReserveBrand::Power, { static_cast<uint16_t>(3000 + i) });
			b.run(Second);
		}
		CHECK(b.is(Condition::Monitoring) && b.file.empty() && b.report().takenOver == saves);
		CHECK(b.present()[0] == b.Owners[0] && b.present()[1] == b.Owners[1] && b.present()[2] >= 3000);
	}
}

// The answer is stored at once: after a restart, what is by chance just what battery saver sets would count as its own
static void anAnswerIsNotForgotten()
{
	ReserveBench b;
	b.save();
	const ControlSettings saving = b.bench->control.settings();
	CHECK(b.order("control", "off") && b.order("battery_mode", "monitor"));
	b.run(Minute);
	const ReserveBench::Values byHand = { 0xF0F0, 85, 2000 };	// 85 % is also where a top-up ends
	b.set(byHand);
	CHECK(b.order("control", "on"));
	b.run(5 * Minute);
	CHECK(b.report().reason == Reason::ChangedMeanwhile && b.order("forget_before", "yes"));
	b.run(5 * Second);
	ControlSettings watching = saving;
	watching.mode = BatteryMode::Monitor;
	b.start(watching, 10 * Minute);
	CHECK(b.present()[1] == 85 && b.is(Condition::Monitoring) && b.file.empty());
}

int main()
{
	experimentIsTheOwnersChoice();
	noTopUpWhenTheVoltageCounts();
	noTopUpWhileItIsUnknownWhatCounts();
	textsFitTheInverter();
	experimentIsOnlyShownWhereItCanWork();
	experimentIsForOneFamily();
	aSettingThatNeverRests();
	anAnswerIsNotForgotten();
	halfwayDoesNoHarm();
	wrongReadingsAreNotBelieved();
	turningOffAlwaysBringsBack();
	oneRefusalDoesNotStopTheRest();
	limitedValuesAreNotTheOwners();
	oneLowReadingStartsNothing();
	ownersOldValueStaysToo();
	ownerIsAskedAfterABreak();
	otherModesBringBackToo();
	toppingUpAlwaysEnds();
	onlyWhatWasTouchedIsKept();
	sleepIsNotTheEnd();
	endingIsNotHeldUpByARefusal();
	endingIsNotHeldUpByABusyInverter();
	noEndlessTriesWithoutALink();
	noLevelRisesWhileChargingIsStuck();
	lostWriteAndWrongReading();
	cancelledWithoutAnAnswer();
	allThatCanHappen();
	theRecordAlwaysFits();
	statesOfEveryProfileFit();
	statesHoldAndTopUp();
	nothingBeforeItIsStored();
	ownersChangesStay();
	statesOverARestart();
	statesWhileControlIsOff();
	statesWithTrouble();
	statesOfferOnlyTheSaver();
	limitedValuesAreBroughtBack();
	displayIsNotOverwritten();
	ownersOrderIsNeverUndone();
	lostLinkDuringAChange();
	foreignRecordsAreKept();
	limitsOverARestart();
	keptLinesAreStrict();
	aNewBrandIsOnlyAProfile();
	settingsOfADeyeAreChanged();
	framesAreExact();
	writesHaveLimits();
	simulatorIsStrict();
	modesAndSettings();
	settingsHaveLimits();
	saverRules();
	saverNeedsTenViolations();
	loopSparesWrites();
	loopWaitsForSlowReadings();
	writesOnlyOnChange();
	refusalsCountPerWindow();
	readableCopyMayLag();
	whatOthersWroteIsNotCompared();
	budgetCounts();
	budgetKeepsTheLatest();
	neverWritesByDefault();
	eachModeWritesOnce();
	turningOffWritesNothing();
	turningOffTakesBackAnUnsentWrite();
	wrongSettingsAreRefused();
	onlyInPassiveMode();
	onlyForRecognisedSofars();
	modelFixedByHand();
	fixedModelStaysFixed();
	storedModelIsStrict();
	waitsForTheWindow();
	changingModesWritesOnceEach();
	linkRecovery();
	unknownChargeDecidesNothing();
	topUpFromFloorToTarget();
	topUpWithFixedPower();
	refusedWindowStartsTheLoop();
	ignoredWindowStartsTheLoop();
	refusedThreeTimesStops();
	lostRepliesHaveLimits();
	retriesAreNotRestarted();
	nervousLoopSlowsDown();
	lostReplyThenBack();
	lateReplies();
	inverterDisappearsDuringAWrite();
	tooManyWritesStop();
	repeatsWithinThePassiveTimeout();
	clockWrapsInEveryMode();
	everythingHasText();
	commandsAreExact();
	storedSettingsAreStrict();
	reportsAreJson();
	everySettingIsAnnounced();
	refusedChoiceIsAskedAgain();
	onlyOwnRequestsCount();
	restartWithSavedMode();
	CHECK(allModeWrites == 0);
	modeWritesAllowed = true;
	storageModeOnRequest();
	storageModeWhenNotPossible();
	storageModeWithLostMessages();
	storageModeAndWindowTakeTurns();
	ownersChangesHaveNoLimit();
	repeatedOrdersHaveALimit();
	exportLimitOnRequest();
	exportLimitTwiceInARow();
	exportLimitWithLostMessages();
	rulesAreExact();
	schedulesOnRequest();
	rulesAreRemembered();
	schedulesNotTakenOver();
	exportWritesAllowed = true;
	theLatestOrderWins();
	choosingAgainAtOnceWrites();
	anOrderDuringAnotherWriteIsLater();
	settingsAreOvertakenToo();
	noFightOverTheBattery();
	otherProgramsWithoutControl();
	exportWritesAllowed = false;
	reportFitsItsBuffer();
	modeWritesAllowed = false;
	CHECK(allModeWrites > 10);
	wholeDays();
	// Over everything any simulated inverter was ever asked: function 0x10 only for 0x1187 with six registers, and for
	// 0x1110 with one and 0x1023 with two while an owner asked for it
	printf("%llu requests, %llu of them writes\n", static_cast<unsigned long long>(allRequests), static_cast<unsigned long long>(allWrites));
	CHECK(allWrites > 100 && forbiddenRequests == 0);
	printf(failures ? "%d checks FAILED\n" : "all checks passed\n", failures);
	return failures != 0;
}
