#pragma once

#include "../../text.h"

#include <stdint.h>

namespace inverter {

// What the inverter's own modes go by. It keeps these also without the logger.

struct PeakShaving
{
	static constexpr int32_t LeastWatts = 100, MostWatts = 50000;
	static constexpr size_t Registers = 4;

	int32_t buy, sell;	// W, at most from and to the grid

	bool isValid() const { return buy >= LeastWatts && buy <= MostWatts && sell >= LeastWatts && sell <= MostWatts; }
};

struct ClockTime
{
	uint8_t hour, minute;

	bool isValid() const { return hour < 24 && minute < 60; }
	bool operator==(const ClockTime& other) const { return hour == other.hour && minute == other.minute; }
};

struct DayOfYear
{
	uint8_t month, day;

	bool isValid() const;	// also 29 February
};

// When to charge and discharge, every day. A time may go past midnight.
struct TimingRule
{
	static constexpr uint8_t Slots = 4;	// of rules valid at the same time the lowest counts
	static constexpr int32_t LeastWatts = 100, MostWatts = 20000;
	static constexpr size_t Registers = 14;

	struct Part
	{
		bool on;
		ClockTime from, to;
		int32_t watts;

		bool isValid() const;
	};

	uint8_t slot;
	Part charge, discharge;

	bool isValid() const { return slot < Slots && charge.isValid() && discharge.isValid(); }
};

// When to charge up to a level, on some days of some part of the year
struct TimeOfUseRule
{
	// The inverter has a ninth, which is its self-use mode with other settings in it. It must never be written.
	static constexpr uint8_t Slots = 8;
	static constexpr uint8_t LeastTarget = 30, EveryDay = 0x7F;
	static constexpr size_t Registers = 15;

	uint8_t slot;
	bool on;
	ClockTime from, to;
	uint8_t target;		// %
	int32_t watts;
	DayOfYear first, last;
	uint8_t weekdays;	// one bit for each, Monday is the lowest

	bool isValid() const;
};

// From as many registers as the rule has. False for something that this firmware does not know; what is read may still not be valid.
bool decodeRule(const uint16_t* values, PeakShaving& limits);
bool decodeRule(const uint16_t* values, TimingRule& rule);
bool decodeRule(const uint16_t* values, TimeOfUseRule& rule);

// As commands and reports have them:
//   5000 3000                                          bought, sold
//   0 on 00:01-23:00 1000 off 23:01-23:59 1000         slot, charging, discharging
//   0 on 00:00-02:00 90 4000 10-01 02-28 1234567       slot, times, target, W, first and last day, weekdays
// Only exactly like this, and only what is valid, is read. Anything may be written.
void writeRule(const PeakShaving& limits, Text& out);
void writeRule(const TimingRule& rule, Text& out);
void writeRule(const TimeOfUseRule& rule, Text& out);
bool parseRule(const char* text, PeakShaving& limits);
bool parseRule(const char* text, TimingRule& rule);
bool parseRule(const char* text, TimeOfUseRule& rule);

}
