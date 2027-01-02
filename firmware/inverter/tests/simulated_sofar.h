// A simulated Sofar inverter that takes writes, with a house and a battery. Shared by the tests of battery control.
#pragma once

#include "../modbus_client.h"

#include <string.h>

#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace inverter;

using Bytes = std::vector<uint8_t>;

constexpr Millis Second = 1000, Minute = 60 * Second, Hour = 60 * Minute;

static Bytes withCrc(Bytes frame)
{
	const uint16_t crc = modbusCrc(frame.data(), frame.size());
	frame.push_back(static_cast<uint8_t>(crc & 0xFF));
	frame.push_back(static_cast<uint8_t>(crc >> 8));
	return frame;
}

struct RecordedWrite
{
	uint64_t at;	// ms since the start of the simulation
	uint16_t start;
	std::vector<uint16_t> values;
	bool carriedOut;

	int32_t signed32(size_t i) const { return static_cast<int32_t>(static_cast<uint32_t>(values[i]) << 16 | values[i + 1]); }
	int32_t lowest() const { return signed32(2); }
	int32_t highest() const { return signed32(4); }
	bool is(int32_t low, int32_t high) const { return start == 0x1187 && signed32(0) == 0 && lowest() == low && highest() == high; }
};

// Over all requests of all simulated inverters in this program
static uint64_t allRequests = 0, allWrites = 0, allModeWrites = 0, forbiddenRequests = 0;
static bool modeWritesAllowed = false;	// only while the owner asks for another storage mode
static bool exportWritesAllowed = false;	// or for another export limit
static bool scheduleWritesAllowed = false;	// or for a schedule or the limits of peak shaving

static std::set<std::pair<int, size_t>> inventedWrites;	// or what an invented brand takes: address and number of registers
static bool settingWritesAllowed = false;	// or for a setting of a Deye, one register at a time

class SimulatedInverter : public SerialPort
{
public:
	std::map<int, uint16_t> registers;
	std::set<int> refusedReads;		// blocks that contain one of these cannot be read
	bool on = true;
	bool isDeye = false;			// it takes other writes
	// How it treats writes
	bool refuseAll = false;
	std::map<int, uint16_t> most, least;	// it takes more or less for a register, but keeps this
	int refuseNext = 0;				// so many
	std::set<int> refusedWrites;	// always, by their first register
	uint8_t refusal = 2;			// the exception it gives
	bool refuseWindows = false;		// takes only a fixed power, lowest = highest
	int loseReplies = 0, loseRequests = 0, answerLate = 0;
	int wrongReads = 0;				// of more than two registers: all 0
	Millis lateness = 0;
	Millis mirrorDelay = 0;			// until the registers show what was written
	uint16_t saveResult = 0;		// what it says after a rule: 0 = saved
	bool showsUnsaved = false;		// it shows a rule also when it could not save it
	std::map<std::pair<int, int>, std::vector<uint16_t>> rules;	// those not shown just now
	std::vector<RecordedWrite> writes;

	// The house and the battery
	bool living = false;
	enum class Obeys { All, OnlyFixedPower, Nothing } obeys = Obeys::All;
	std::function<double(double hour)> sun = [](double) { return 0.0; };
	std::function<double(double hour)> use = [](double) { return 0.0; };
	double charge = 75, battery = 0, capacity = 15000;
	int32_t lowest = 0, highest = 0;	// in force

	void set(int address, std::vector<uint16_t> values)
	{
		for(size_t i = 0; i < values.size(); i++)
			registers[address + static_cast<int>(i)] = values[i];
	}
	void setPower(int grid, int batteryPower)
	{
		set(0x0488, { static_cast<uint16_t>(grid / 10) });
		set(0x0606, { static_cast<uint16_t>(batteryPower / 10) });
	}
	void setCharge(int percent) { charge = percent; set(0x0608, { static_cast<uint16_t>(percent) }); }
	void setWindow(int32_t low, int32_t high)
	{
		lowest = low;
		highest = high;
		showWindow(low, high);
	}
	uint64_t time() const { return elapsed; }

	void advance(Millis step)
	{
		elapsed += step;
		if(mirrorPending && elapsed >= mirrorAt)
			showWindow(lowest, highest);
		if(living && elapsed % Second == 0)
			live();
	}

	void open(BaudRate rate) override { openBaud = rate.value; }
	void discardInput() override
	{
		while(!line.empty() && line.front().at <= elapsed)
			line.pop_front();
	}
	size_t received(uint8_t* data, size_t capacityOfData) override
	{
		size_t length = 0;
		for(const Reply& reply : line)
			for(size_t i = 0; reply.at <= elapsed && i < reply.bytes.size() && length < capacityOfData; i++)
				data[length++] = reply.bytes[i];
		return length;
	}
	void transmit(const uint8_t* data, size_t length) override
	{
		const Bytes request(data, data + length);
		inspect(request);
		if(!on || openBaud != 115200)
			return;
		if(request[1] != 0x10)
		{
			Bytes reply = answerRead(request);
			if(request[5] > 2 && wrongReads && wrongReads--)
				reply = withZeros(reply);
			line.push_back({ elapsed, reply });
		}
		else
			takeWrite(request);
	}
	static Bytes withZeros(const Bytes& reply)
	{
		Bytes wrong(reply.size() - 2);
		std::copy_n(reply.begin(), 3, wrong.begin());
		return withCrc(wrong);
	}
	// The answer to a write, which is empty when none is sent
	Bytes answerWrite(const Bytes& request)
	{
		const size_t count = request[5];
		const int start = request[2] << 8 | request[3];
		const bool whole = request.size() == 9 + 2 * count && request[4] == 0 && request[6] == 2 * count
			&& withCrc(Bytes(request.begin(), request.end() - 2)) == request;
		if(!whole)
			return {};
		static const std::set<std::pair<int, size_t>> allowed = { { 0x1187, 6 }, { 0x1110, 1 }, { 0x1184, 2 }, { 0x1023, 2 },
			{ 0x1130, 4 }, { 0x1111, 15 }, { 0x1120, 16 }, { 0x1111, 1 }, { 0x1120, 1 } };
		RecordedWrite record = { elapsed, static_cast<uint16_t>(start), {}, false };
		for(size_t i = 0; i < count; i++)
			record.values.push_back(static_cast<uint16_t>(request[7 + 2 * i] << 8 | request[8 + 2 * i]));
		const bool known = inventedWrites.count({ start, count }) ? true : isDeye ? count == 1 && start >= 60 && start < 500 : allowed.count({ start, count }) != 0;
		const bool refuse = !known || refuseAll || refusedWrites.count(start) || (refuseNext && refuseNext--) || (refuseWindows && start == 0x1187 && record.lowest() != record.highest());
		if(!refuse && !(loseRequests && loseRequests--))
		{
			record.carriedOut = true;
			carryOut(record);
		}
		writes.push_back(record);
		if(refuse)
			return withCrc({ 1, 0x90, refusal });
		if(!record.carriedOut || (loseReplies && loseReplies--))
			return {};
		return withCrc({ 1, 0x10, request[2], request[3], request[4], request[5] });
	}

private:
	struct Reply { uint64_t at; Bytes bytes; };

	static void inspect(const Bytes& request)
	{
		allRequests++;
		if(request[1] == 0x10)
		{
			allWrites++;
			const bool window = request.size() == 21 && request[2] == 0x11 && request[3] == 0x87 && request[4] == 0 && request[5] == 6;
			const bool mode = request.size() == 11 && request[2] == 0x11 && request[3] == 0x10 && request[4] == 0 && request[5] == 1;
			allModeWrites += mode;
			const bool limit = request.size() == 13 && request[2] == 0x10 && request[3] == 0x23 && request[4] == 0 && request[5] == 2;
			forbiddenRequests += !(window || (mode && modeWritesAllowed) || (limit && exportWritesAllowed) || (isSchedule(request) && scheduleWritesAllowed)
				|| (isSetting(request) && settingWritesAllowed) || inventedWrites.count({ request[2] << 8 | request[3], request[5] }));
		}
		else
			forbiddenRequests += !(request.size() == 8 && (request[1] == 3 || request[1] == 4));
	}
	static bool isSetting(const Bytes& request)
	{
		const int start = request[2] << 8 | request[3];
		return request.size() == 11 && start >= 142 && start <= 191 && request[4] == 0 && request[5] == 1;
	}
	static bool isSchedule(const Bytes& request)
	{
		const int start = request[2] << 8 | request[3], count = request[5];
		const size_t last = request.size() - 4;
		const bool saves = !request[last] && request[last + 1] == 1;
		return request[4] == 0 && request.size() == 9u + 2u * static_cast<size_t>(count) && ((start == 0x1130 && count == 4)
			|| (start == 0x1111 && request[7] == 0 && request[8] < 4 && (count == 1 || (count == 15 && saves)))
			|| (start == 0x1120 && request[7] == 0 && request[8] < 8 && (count == 1 || (count == 16 && saves))));
	}
	void takeWrite(const Bytes& request)
	{
		const Bytes reply = answerWrite(request);
		const Millis delay = answerLate && answerLate-- ? lateness : 0;
		if(!reply.empty())
			line.push_back({ elapsed + delay, reply });
	}
	void carryOut(const RecordedWrite& record)
	{
		const size_t length = record.start == 0x1111 ? 15 : 16;
		if(record.start == 0x1111 || record.start == 0x1120)	// it shows one rule, and keeps the others
		{
			const int slot = record.values[0];
			std::vector<uint16_t>& rule = rules[{ record.start, slot }];
			if(record.values.size() == length && (!saveResult || showsUnsaved))
				rule = record.values;
			if(rule.empty())
				rule.assign(length, 0);
			rule[0] = static_cast<uint16_t>(slot);
			rule[length - 1] = record.values.size() == length ? saveResult : 0;
			set(record.start, rule);
			return;
		}
		if(record.start != 0x1187)
		{
			set(record.start, record.values);
			if(most.count(record.start) && registers[record.start] > most[record.start])
				registers[record.start] = most[record.start];
			if(least.count(record.start) && registers[record.start] < least[record.start])
				registers[record.start] = least[record.start];
			return;
		}
		lowest = record.lowest();
		highest = record.highest();
		mirrorPending = true;
		mirrorAt = elapsed + mirrorDelay;
	}
	void showWindow(int32_t low, int32_t high)
	{
		const uint32_t l = static_cast<uint32_t>(low), h = static_cast<uint32_t>(high);
		set(0x1187, { 0, 0, static_cast<uint16_t>(l >> 16), static_cast<uint16_t>(l), static_cast<uint16_t>(h >> 16), static_cast<uint16_t>(h) });
		mirrorPending = false;
	}
	Bytes answerRead(const Bytes& request) const
	{
		const int start = request[2] << 8 | request[3], count = request[5];
		Bytes reply = { 1, request[1], static_cast<uint8_t>(2 * count) };
		for(int i = start; i < start + count; i++)
		{
			if(refusedReads.count(i))
				return withCrc({ 1, static_cast<uint8_t>(request[1] | 0x80), 2 });
			const auto found = registers.find(i);
			const uint16_t value = found == registers.end() ? 0 : found->second;
			reply.push_back(static_cast<uint8_t>(value >> 8));
			reply.push_back(static_cast<uint8_t>(value & 0xFF));
		}
		return withCrc(reply);
	}
	// One second in the house
	void live()
	{
		const double hour = static_cast<double>(elapsed) / Hour, made = sun(hour), used = use(hour);
		double wanted = made - used;
		if(obeys == Obeys::Nothing || (obeys == Obeys::OnlyFixedPower && lowest != highest))
			wanted = 0;
		else
			wanted = wanted < lowest ? lowest : wanted > highest ? highest : wanted;
		if((charge >= 100 && wanted > 0) || (charge <= 10 && wanted < 0))
			wanted = 0;
		const double step = wanted - battery;	// a real battery needs a few seconds
		battery += step > 1000 ? 1000 : step < -1000 ? -1000 : step;
		charge += battery / 3600 / capacity * 100;
		setPower(static_cast<int>(made - used - battery), static_cast<int>(battery));
		set(0x0608, { static_cast<uint16_t>(charge) });
		set(0x0586, { static_cast<uint16_t>(made / 10) });
		set(0x04AF, { static_cast<uint16_t>(used / 10) });
	}

	uint32_t openBaud = 0;
	uint64_t elapsed = 0;
	bool mirrorPending = false;
	uint64_t mirrorAt = 0;
	std::deque<Reply> line;
};

static void putText(SimulatedInverter& inverter, int address, const std::string& text)
{
	for(size_t i = 0; i < text.size(); i += 2)
		inverter.set(address + static_cast<int>(i / 2), { static_cast<uint16_t>(text[i] << 8 | (i + 1 < text.size() ? text[i + 1] : 0)) });
}

static SimulatedInverter sofar()
{
	SimulatedInverter i;
	i.set(0x0404, { 2 });
	putText(i, 0x0445, "SP1TESTFAKE001");
	i.set(0x0604, { 5120, 0, 0, 25, 75, 99, 12 });
	i.set(0x1110, { 3, 0 });
	i.set(0x1184, { 0, 0 });
	// Its own schedules, as read from a real one, and no limits for peak shaving
	i.set(0x1111, { 0, 3, 0x0001, 0x1700, 0x1701, 0x173B, 0, 1000, 0, 1000, 0, 0, 0, 0, 0 });
	i.set(0x1120, { 0, 0, 0x0000, 0x0200, 90, 0, 4000, 0x0A01, 0x021C, 0x7F, 0, 0, 0, 0, 0, 0 });
	i.set(0x1130, { 0, 0, 0, 0 });
	i.rules[{ 0x1111, 0 }] = { 0, 3, 0x0001, 0x1700, 0x1701, 0x173B, 0, 1000, 0, 1000, 0, 0, 0, 0, 0 };
	i.rules[{ 0x1120, 0 }] = { 0, 0, 0x0000, 0x0200, 90, 0, 4000, 0x0A01, 0x021C, 0x7F, 0, 0, 0, 0, 0, 0 };
	i.setWindow(-1234, 1234);	// what no test asks for
	return i;
}
