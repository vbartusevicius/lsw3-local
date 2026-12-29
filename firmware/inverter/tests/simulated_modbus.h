// A device that knows every standard Modbus function. For what other programs send through the logger.
#pragma once

#include "../modbus_client.h"

#include <string.h>

#include <map>
#include <string>
#include <vector>

class SimulatedModbus : public inverter::SerialPort
{
public:
	using Bytes = std::vector<uint8_t>;

	std::map<std::pair<int, int>, uint16_t> registers;	// by function, 3 or 4, and address
	std::map<int, bool> coils;
	size_t longest = 125;		// more registers than this are refused
	int busyAddress = -1;		// a read that includes it gets "busy"
	int loseReplies = 0;		// to writes, which are carried out all the same
	std::vector<Bytes> requests;

	virtual bool isOn() const { return true; }

	void set(int address, uint16_t value, int function = 3) { registers[{ function, address }] = value; }
	void setText(int address, const std::string& text)
	{
		for(size_t i = 0; i < text.size(); i += 2)
			set(address + static_cast<int>(i / 2), static_cast<uint16_t>(text[i] << 8 | (i + 1 < text.size() ? text[i + 1] : 0)));
	}
	uint16_t get(int address, int function = 3) const
	{
		const auto found = registers.find({ function, address });
		return found == registers.end() ? 0 : found->second;
	}
	// Enough of a Sofar in passive mode to be recognised
	void beSofar()
	{
		set(0x0404, 2);
		setText(0x0445, "SP1TESTFAKE001");
		set(0x0484, 5001);
		set(0x0604, 5120);
		set(0x0608, 55);
		set(0x1110, 3);
	}

	void open(inverter::BaudRate) override {}
	void discardInput() override { line.clear(); }
	size_t received(uint8_t* data, size_t capacity) override
	{
		const size_t length = line.size() < capacity ? line.size() : capacity;
		if(length)
			memcpy(data, line.data(), length);
		return length;
	}
	void transmit(const uint8_t* data, size_t length) override
	{
		const Bytes request(data, data + length);
		requests.push_back(request);
		if(!isOn() || withCrc(Bytes(request.begin(), request.end() - 2)) != request)
			return;
		Bytes reply = { request[0] };
		const Bytes pdu = answer(Bytes(request.begin() + 1, request.end() - 2));
		reply.insert(reply.end(), pdu.begin(), pdu.end());
		if(request[1] > 4 && loseReplies && loseReplies--)
			return;
		line = withCrc(reply);
	}

	static Bytes withCrc(Bytes frame)
	{
		const uint16_t crc = inverter::modbusCrc(frame.data(), frame.size());
		frame.push_back(static_cast<uint8_t>(crc));
		frame.push_back(static_cast<uint8_t>(crc >> 8));
		return frame;
	}

private:
	static int be16(const Bytes& pdu, size_t at) { return pdu.at(at) << 8 | pdu.at(at + 1); }

	Bytes answer(const Bytes& pdu)
	{
		const int start = be16(pdu, 1), value = be16(pdu, 3);
		const Bytes repeated(pdu.begin(), pdu.begin() + 5);
		switch(pdu[0])
		{
			case 1:
			case 2: return readCoils(pdu[0], start, value);
			case 3:
			case 4: return readRegisters(pdu[0], pdu[0], start, value);
			case 5: coils[start] = value == 0xFF00; return repeated;
			case 6: set(start, static_cast<uint16_t>(value)); return repeated;
			case 15:
				for(int i = 0; i < value; i++)
					coils[start + i] = pdu.at(6 + static_cast<size_t>(i / 8)) >> i % 8 & 1;
				return repeated;
			case 16: writeRegisters(pdu, start, value, 6); return repeated;
			case 22: set(start, static_cast<uint16_t>((get(start) & value) | (be16(pdu, 5) & ~value))); return pdu;
			case 23: writeRegisters(pdu, be16(pdu, 5), be16(pdu, 7), 10); return readRegisters(23, 3, start, value);
			default: return { static_cast<uint8_t>(pdu[0] | 0x80), 1 };
		}
	}
	void writeRegisters(const Bytes& pdu, int start, int count, size_t from)
	{
		for(int i = 0; i < count; i++)
			set(start + i, static_cast<uint16_t>(be16(pdu, from + 2 * static_cast<size_t>(i))));
	}
	Bytes readRegisters(uint8_t function, int table, int start, int count) const
	{
		if(static_cast<size_t>(count) > longest)
			return { static_cast<uint8_t>(function | 0x80), 2 };
		if(start <= busyAddress && busyAddress < start + count)
			return { static_cast<uint8_t>(function | 0x80), 6 };
		Bytes reply = { function, static_cast<uint8_t>(2 * count) };
		for(int i = 0; i < count; i++)
		{
			reply.push_back(static_cast<uint8_t>(get(start + i, table) >> 8));
			reply.push_back(static_cast<uint8_t>(get(start + i, table)));
		}
		return reply;
	}
	Bytes readCoils(uint8_t function, int start, int count) const
	{
		Bytes reply(2 + static_cast<size_t>(count + 7) / 8);
		reply[0] = function;
		reply[1] = static_cast<uint8_t>(reply.size() - 2);
		for(int i = 0; i < count; i++)
			if(coils.count(start + i) && coils.at(start + i))
				reply[2 + static_cast<size_t>(i / 8)] = static_cast<uint8_t>(reply[2 + static_cast<size_t>(i / 8)] | 1 << i % 8);
		return reply;
	}

	Bytes line;
};
