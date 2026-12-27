#include "modbus_client.h"

#include <string.h>

namespace inverter {

namespace {

constexpr uint8_t ExceptionFlag = 0x80;
constexpr uint8_t WriteMultiple = 0x10;
constexpr size_t ConfirmationLength = 8;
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
	uint8_t frame[ReadRequestLength];
	buildReadRequest(request, frame);
	current = request;
	begin(frame, sizeof(frame), static_cast<uint8_t>(request.range.function), now);
}

void ModbusClient::ask(const ControlWrite& write, BaudRate baud, UnitAddress unit, Millis now)
{
	uint8_t frame[9 + 2 * ControlWrite::MaxRegisters] = { unit.value, WriteMultiple, high(write.start()), low(write.start()), 0,
		write.size(), static_cast<uint8_t>(2 * write.size()) };
	size_t length = 7;
	for(size_t i = 0; i < write.size(); i++)
	{
		frame[length++] = high(write.value(i));
		frame[length++] = low(write.value(i));
	}
	const uint16_t crc = modbusCrc(frame, length);
	frame[length++] = low(crc);
	frame[length++] = high(crc);
	current = { baud, unit, {} };
	for(size_t i = 0; i < sizeof(expected); i++)
		expected[i] = frame[2 + i];
	begin(frame, length, WriteMultiple, now);
}

void ModbusClient::begin(const uint8_t* frame, size_t length, uint8_t newFunction, Millis now)
{
	function = newFunction;
	askedAt = now;
	waiting = true;
	refusalCode = 0;
	port.discardInput();
	port.transmit(frame, length);
}

bool ModbusClient::finished(Millis now, Outcome& outcome)
{
	if(!waiting)
		return false;
	uint8_t data[MaxFrame + StrayBytes];
	const size_t length = port.received(data, sizeof(data));
	const Frame frame = findAnswer(data, length);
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
	return true;
}

// An answer to an earlier question can arrive late with a valid checksum, so its length must match this question too
ModbusClient::Frame ModbusClient::findAnswer(const uint8_t* data, size_t length)
{
	const size_t payload = 2u * current.range.count, full = 5 + payload;
	for(size_t start = 0; start + ExceptionLength <= length; start++)
	{
		const uint8_t* frame = data + start;
		if(frame[0] != current.unit.value)
			continue;
		if(frame[1] == (function | ExceptionFlag) && crcMatches(frame, ExceptionLength))
		{
			refusalCode = frame[2];
			return Frame::Exception;
		}
		if(function == WriteMultiple)
		{
			if(frame[1] == function && start + ConfirmationLength <= length && !memcmp(frame + 2, expected, sizeof(expected))
				&& crcMatches(frame, ConfirmationLength))
				return Frame::Data;
			continue;
		}
		if(frame[1] != function || frame[2] != payload || start + full > length || !crcMatches(frame, full))
			continue;
		for(size_t i = 0; i < current.range.count; i++)
			registers[i] = static_cast<uint16_t>(frame[3 + 2 * i] << 8 | frame[4 + 2 * i]);
		return Frame::Data;
	}
	return Frame::Incomplete;
}

}
