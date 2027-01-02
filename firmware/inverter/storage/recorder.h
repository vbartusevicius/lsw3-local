#pragma once

#include "../history.h"
#include "../monitor.h"
#include "../publish.h"
#include "record_log.h"

namespace inverter {

// What the recorder has to know about the rest of the logger
struct Surroundings
{
	Millis now;
	uint32_t uptime;	// seconds
	uint32_t time;		// seconds since 1970, 0 while unknown
	bool mqttWanted;	// a broker is set
	bool mqttConnected;
	// Counters of any kind that change with every new connection, and with every message the broker did not confirm
	uint32_t mqttConnections, mqttErrors;
	bool mqttIdle;		// all that was sent so far has left, and was confirmed or given up as an error
};

// Keeps everything that is known of the inverter on the second flash chip, and tells what MQTT missed.
//
// - The steps of the chart, every 5 minutes. After a restart they go back into the History.
// - Snapshots of all registers: every 5 minutes, every minute while MQTT is wanted and gone.
// - A snapshot counts as delivered when the connection was up when it was taken, and has stayed up without an error for
//   longer than a message may stay unconfirmed. All others are sent again with their time, the oldest first, and count as
//   delivered as soon as everything is confirmed. After an error or a power cut some are sent twice, but none is left out.
class Recorder
{
public:
	enum class State : uint8_t { Off, Starting, Working, Clearing, Failed };

	explicit Recorder(FlashChip& chip) : chip(chip), steps(chip, 0, StepSectors), snapshots(chip, FirstSnapshot, SnapshotSectors) {}

	// The chip is the right one, and answers
	void begin();
	// Forgets everything. Takes minutes.
	void clear();
	State state() const { return current; }
	// Counts the starts of the logger. Once it is working
	uint32_t bootNumber() const { return boot; }

	void everySecond(const Monitor& monitor, History& history, const Surroundings& around);

	// The next message that MQTT missed: false when there is none now. Call messageSent() once it is on its way; otherwise the
	// same one comes again. The topic is "inverter/history", and a number for the details.
	bool nextMessage(const Surroundings& around, Text& topic, Text& text);
	void messageSent();
	// Whether there is something that MQTT has not got
	bool isBehind() const { return behind; }

	// 1 and 6 MB. Between them is 1 MB for the MessageLog. The steps had it until 2027, but no logger had filled its own half by then
	static constexpr uint32_t StepSectors = 256, FirstSnapshot = 512, SnapshotSectors = 1536;
	static constexpr uint32_t Interval = 300, IntervalWithoutMqtt = 60;
	static constexpr uint32_t Settle = 60;		// until everything was read once
	// OpenBeken's MQTT gives up on a message after 30 seconds, and looks every 5
	static constexpr uint32_t ConfirmTime = 60;
	// Erasing the whole chip takes 2 minutes at most
	static constexpr uint32_t MostBusy = 600;

private:
	static constexpr size_t MostSent = 32;
	static constexpr uint32_t SectorsOfADay = 5;

	struct Sent
	{
		Place place;
		uint32_t at;
		bool live;	// its values went out one by one, around that time
	};

	void mount();
	void followConnection(const Surroundings& around);
	void addTimes(const Surroundings& around);
	void restoreHistory(History& history, const Surroundings& around);
	void saveSteps(const History& history, const Surroundings& around);
	void saveSnapshot(const Monitor& monitor, const Surroundings& around);
	void sendAgain();
	void confirm(const Surroundings& around);
	void findUndelivered(const Surroundings& around);
	void sweep();
	bool isSent(const Place& place) const;

	FlashChip& chip;
	RecordLog steps, snapshots;
	State current = State::Off;
	uint32_t boot = 1;

	// Records of this start that were written before the time was known
	Place stepWithoutTime = {}, snapshotWithoutTime = {};
	bool timesMissing = false, historyRestored = false;

	uint32_t savedSteps = 0;
	uint32_t onlineSince = 0, takenAt = 0;
	uint32_t lastSecond = 0, busyFor = 0;
	bool isOnline = false, taken = false, lostConnection = false;

	bool connected = false, behind = false;
	uint32_t connections = 0, errors = 0, connectedAt = 0;
	Sent sent[MostSent] = {};		// on their way, or live while these were taken
	size_t sentCount = 0;
	Place cursor = {};				// everything before it is delivered or in `sent`
	uint32_t sweptBefore = 0, sweeping = 0;

	// The one being sent again
	bool replaying = false;
	Place replayed = {};
	Record replayedRecord = {};
	const Profile* replayedProfile = nullptr;
	size_t message = 0;
	SizedRegisterStore<PollPlan::MaxReads, 1536> registers;
	Details details;

	alignas(4) uint8_t body[RecordLog::LongestBody];
};

}
