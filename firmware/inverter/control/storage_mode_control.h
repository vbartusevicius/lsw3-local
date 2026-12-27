#pragma once

#include "battery_control.h"

namespace inverter {

enum class StorageResult : uint8_t { None, Waiting, Done, Refused, NoAnswer, Cancelled, TooManyWrites };
const char* resultName(StorageResult result);	// nullptr for None

// Changes the inverter's storage mode, once, when the owner asks for it. Nothing here does it by itself.
class StorageModeControl
{
public:
	StorageModeControl(BatteryControl& battery, Monitor& monitor) : battery(battery), monitor(monitor), turn(battery.writeTurn()) {}

	// False when it is not possible now: control is off, no inverter that takes it, its mode is not known, or a change is
	// under way. True without a write when the inverter is in this mode already.
	bool request(StorageMode mode);
	// Control was turned off. A write that is on the wire still finishes.
	void cancel();
	// Call before BatteryControl::tick(), and as often
	void tick(Millis now);

	StorageResult result() const { return last; }

	// Every register is read again within 30 seconds, and forgotten after three lost answers. What is still known after
	// this time was therefore read after the write.
	static constexpr Millis ReadAgain = 100000;
	static constexpr Millis GiveUp = 600000;

private:
	enum class Phase : uint8_t
	{
		Idle,
		Queued,		// until it is our turn
		Sent,
		Settling,	// done, but the registers still show the old mode
		Checking,	// no answer: the registers have to tell
	};

	bool isAllowed() const;
	bool current(uint16_t& mode) const;
	void queued(Millis now);
	void sent(Millis now);
	void settling(Millis now);
	void checking(Millis now);
	void finish(StorageResult result);

	BatteryControl& battery;
	Monitor& monitor;
	WriteTurn& turn;
	Phase phase = Phase::Idle;
	StorageMode wanted = StorageMode::SelfUse;
	uint16_t before = 0;
	StorageResult last = StorageResult::None;
	bool retried = false;
	bool wasOffline = false;
	Stopwatch since;
};

}
