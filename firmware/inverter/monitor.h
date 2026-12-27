#pragma once

#include "details.h"
#include "detector.h"
#include "poller.h"

namespace inverter {

enum class Link : uint8_t
{
	Silent,		// nothing answers: switched off, asleep or not connected
	Unknown,	// something answers, but no profile recognises it
	Online,
};

// Finds the inverter, follows it, and starts looking again when it goes away.
// The speed depends on the connection, not on the inverter: on a USB logger the inverter is the USB host and chooses it.
class Monitor
{
public:
	Monitor(SerialPort& port, ProfileList detectable);

	void start(Millis now, Millis pause = 0);
	// Call often. Never blocks.
	void tick(Millis now);
	// nullptr returns to automatic detection
	void choose(const Profile* profile, Millis now);

	Link link() const { return state; }
	const Profile* profile() const { return active; }
	const Identity& identity() const { return detector.identity(); }
	const RegisterStore& registers() const { return poller.registers(); }
	Status status() const;
	const Details& details() const { return extra; }

	BaudRate speed() const { return Speeds[speedIndex]; }
	ProfileList profiles() const { return list; }
	// How the last complete search judged a profile
	Verdict verdict(size_t index) const { return index < Detector::MaxProfiles ? verdicts[index] : Verdict::NotTried; }
	uint32_t answers() const { return answered; }
	uint32_t failures() const { return failed; }

	static constexpr Millis SearchPause = 10000;

private:
	static constexpr size_t SpeedCount = 2;
	static const BaudRate Speeds[SpeedCount];

	void search(Millis now, Millis pause);
	void searchAtSpeed();
	void searchFinished(Millis now);
	void ask(Millis now);

	SerialPort& port;
	ModbusClient client;
	Detector detector;
	Poller poller;
	Details extra;
	ProfileList list;
	Activity* activity;
	const Profile* chosen = nullptr;
	const Profile* active = nullptr;
	Request request = {};
	uint32_t openBaud = 0;
	Millis waitFrom = 0;
	Millis waitFor = 0;
	size_t speedIndex = 0;
	size_t speedsTried = 0;
	bool heard = false;
	Link state = Link::Silent;
	Verdict verdicts[Detector::MaxProfiles] = {};
	Verdict searchVerdicts[Detector::MaxProfiles] = {};
	uint32_t answered = 0;
	uint32_t failed = 0;
};

}
