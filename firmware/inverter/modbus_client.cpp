#include "modbus_client.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint8_t ExceptionFlag = 0x80;
constexpr uint8_t WriteMultiple = 0x10;
constexpr size_t ExceptionLength = 5;
constexpr size_t StrayBytes = 16;

uint8_t high(uint16_t value) { return static_cast<uint8_t>(value >> 8); }
uint8_t low(uint16_t value) { return static_cast<uint8_t>(value & 0xFF); }

bool crcMatches(const uint8_t* frame, size_t length)
{
	const uint16_t crc = modbusCrc(frame, length - 2);
	return frame[length - 2] == low(crc) && frame[length - 1] == high(crc);
}

}

uint16_t modbusCrc(const uint8_t* data, size_t length)
{
	uint16_t crc = 0xFFFF;
	for(size_t i = 0; i < length; i++)
	{
		crc = static_cast<uint16_t>(crc ^ data[i]);
		for(int bit = 0; bit < 8; bit++)
			crc = static_cast<uint16_t>(crc & 1 ? (crc >> 1) ^ 0xA001 : crc >> 1);
	}
	return crc;
}

void buildReadRequest(const Request& request, uint8_t (&frame)[ReadRequestLength])
{
	frame[0] = request.unit.value;
	frame[1] = static_cast<uint8_t>(request.range.function);
	frame[2] = high(request.range.start);
	frame[3] = low(request.range.start);
	frame[4] = 0;
	frame[5] = request.range.count;
	const uint16_t crc = modbusCrc(frame, 6);
	frame[6] = low(crc);
	frame[7] = high(crc);
}

void ModbusClient::ask(const Request& request, Millis now)
{
	const uint8_t pdu[] = { static_cast<uint8_t>(request.range.function), high(request.range.start), low(request.range.start), 0,
		request.range.count };
	ask(request.unit, pdu, sizeof(pdu), now);
}

void ModbusClient::ask(const ControlWrite& write, UnitAddress unit, Millis now)
{
	uint8_t pdu[6 + 2 * ControlWrite::MaxRegisters] = { WriteMultiple, high(write.start()), low(write.start()), 0, write.size(),
		static_cast<uint8_t>(2 * write.size()) };
	size_t length = 6;
	for(size_t i = 0; i < write.size(); i++)
	{
		pdu[length++] = high(write.value(i));
		pdu[length++] = low(write.value(i));
	}
	ask(unit, pdu, length, now);
}

void ModbusClient::ask(UnitAddress unit, const uint8_t* pdu, size_t length, Millis now)
{
	uint8_t frame[MaxFrame];
	frame[0] = unit.value;
	memcpy(frame + 1, pdu, length);
	const uint16_t crc = modbusCrc(frame, 1 + length);
	frame[1 + length] = low(crc);
	frame[2 + length] = high(crc);
	asked = unit;
	expected = expectedAnswer(pdu);
	askedAt = now;
	waiting = true;
	refusalCode = 0;
	port.discardInput();
	port.transmit(frame, length + 3);
	if(listener)
		listener->asked(origin, program, frame, length + 1, now);
}

bool ModbusClient::finished(Millis now, Outcome& outcome)
{
	if(!waiting)
		return false;
	uint8_t data[MaxFrame + StrayBytes];
	size_t length = port.received(data, sizeof(data));
	const uint8_t* found = data;
	const Frame frame = findAnswer(found, length);
	if(frame == Frame::Incomplete && now - askedAt < Timeout)
		return false;
	waiting = false;
	quietSince = now;
	switch(frame)
	{
		case Frame::Data:
			outcome = Outcome::Answered;
			break;
		case Frame::Exception:
			outcome = Outcome::Refused;
			break;
		case Frame::Incomplete:
			outcome = length ? Outcome::Garbled : Outcome::Silent;
			break;
	}
	if(listener)
		listener->answered(outcome, found, length, now);
	return true;
}

// An answer to an earlier question can arrive late with a valid checksum, so its beginning must match this question too
ModbusClient::Frame ModbusClient::findAnswer(const uint8_t*& data, size_t& length)
{
	const size_t full = 1u + expected.length + 2;
	for(size_t start = 0; start + ExceptionLength <= length; start++)
	{
		const uint8_t* frame = data + start;
		if(frame[0] != asked.value)
			continue;
		if(frame[1] == (expected.start[0] | ExceptionFlag) && crcMatches(frame, ExceptionLength))
		{
			refusalCode = frame[2];
			data = frame;
			length = ExceptionLength - 2;
			return Frame::Exception;
		}
		if(start + full > length || memcmp(frame + 1, expected.start, expected.compared) || !crcMatches(frame, full))
			continue;
		keep(frame + 1);
		data = frame;
		length = full - 2;
		return Frame::Data;
	}
	return Frame::Incomplete;
}

void ModbusClient::keep(const uint8_t* pdu)
{
	memcpy(answerPdu, pdu, expected.length);
	for(size_t i = 0; i < RegisterRange::OwnMaxCount && 2 * i + 4 <= expected.length; i++)
		registers[i] = static_cast<uint16_t>(pdu[2 + 2 * i] << 8 | pdu[3 + 2 * i]);
}

}
