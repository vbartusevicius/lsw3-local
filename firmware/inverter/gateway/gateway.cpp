#include "gateway.h"
#include "../modbus_client.h"

#include <string.h>

namespace inverter {

namespace {

// Solarman V5 frame markers
const uint8_t V5Start = 0xA5;
const uint8_t V5End = 0x15;
const uint8_t V5Prefix = 0x10;
const uint8_t V5RequestControl = 0x45;
const uint8_t V5AnswerControl = 0x15;
const uint8_t V5FrameType = 0x02;

// Fixed sizes
const size_t V5HeaderSize = 11;		// A5 + len(2) + 10 + control(1) + seq(2) + serial(4)
const size_t V5RequestOverhead = 15;	// frame_type(1) + sensor_type(2) + placeholders(12)
const size_t V5AnswerOverhead = 14;	// frame_type(1) + status(1) + placeholders(12)
const size_t V5TrailerSize = 2;		// checksum(1) + end(1)

// Modbus TCP
const size_t MbapHeaderSize = 8;	// transaction(2) + protocol(2) + length(2) + unit(1) + function(1)
const uint16_t ModbusProtocolId = 0;

// Modbus RTU frame limits
const size_t RtuReadRequestSize = 8;		// unit(1) + function(1) + start(2) + count(2) + crc(2)
const size_t RtuMaxAnswerPayload = 2 * RegisterRange::MaxCount;
const size_t RtuReadAnswerHeader = 3;		// unit(1) + function(1) + byte_count(1)
const size_t RtuExceptionSize = 5;		// unit(1) + function|0x80(1) + code(1) + crc(2)

const size_t RtuMaxFrame = 256;
const size_t V5MaxPayload = V5RequestOverhead + RtuMaxFrame;
const uint16_t MbapMaxLength = 254;		// unit(1) + the largest Modbus PDU(253)
static_assert(6 + MbapMaxLength <= Gateway::MaxRequest, "buffer");
static_assert(V5HeaderSize + V5MaxPayload + V5TrailerSize <= Gateway::MaxRequest, "buffer");
static_assert(V5HeaderSize + V5AnswerOverhead + RtuReadAnswerHeader + RtuMaxAnswerPayload + 2 + V5TrailerSize <= Gateway::MaxAnswer, "buffer");

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
uint32_t le32(const uint8_t* p) { return static_cast<uint32_t>(le16(p + 2)) << 16 | le16(p); }
void putLe16(uint8_t* p, uint16_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }
void putBe16(uint8_t* p, uint16_t v) { p[0] = static_cast<uint8_t>(v >> 8); p[1] = static_cast<uint8_t>(v); }
void putLe32(uint8_t* p, uint32_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); p[2] = static_cast<uint8_t>(v >> 16); p[3] = static_cast<uint8_t>(v >> 24); }

void appendCrc(uint8_t* frame, size_t length)
{
	const uint16_t crc = modbusCrc(frame, length);
	frame[length] = static_cast<uint8_t>(crc);
	frame[length + 1] = static_cast<uint8_t>(crc >> 8);
}

bool crcMatches(const uint8_t* frame, size_t length)
{
	const uint16_t crc = modbusCrc(frame, length - 2);
	return frame[length - 2] == static_cast<uint8_t>(crc) && frame[length - 1] == static_cast<uint8_t>(crc >> 8);
}

uint8_t v5Checksum(const uint8_t* data, size_t length)
{
	uint16_t sum = 0;
	for(size_t i = 0; i < length; i++)
		sum = static_cast<uint16_t>(sum + data[i]);
	return static_cast<uint8_t>(sum);
}

// Fill the reject field for a read function (3/4) or refuse everything else with exception 1.
void classify(NetRequest& request, uint8_t function)
{
	request.function = function;
	if(function == 3 || function == 4)
	{
		const uint32_t end = static_cast<uint32_t>(request.start) + request.count;
		if(request.count < 1 || request.count > RegisterRange::MaxCount || end > 0x10000)
			request.reject = 3;
		else
			request.reject = 0;
	}
	else
		request.reject = 1;
}

ParseResult parseModbusTcp(const uint8_t* data, size_t length, NetRequest& request)
{
	if(length < MbapHeaderSize)
		return { ParseStatus::NeedMore, 0 };
	const uint16_t protocol = be16(data + 2);
	if(protocol != ModbusProtocolId)
		return { ParseStatus::Bad, 0 };
	const uint16_t frameLength = be16(data + 4);
	const size_t total = 6 + frameLength;
	if(frameLength < 2 || frameLength > MbapMaxLength)
		return { ParseStatus::Bad, 0 };
	if(length < total)
		return { ParseStatus::NeedMore, 0 };
	request.protocol = Protocol::ModbusTcp;
	request.transaction = be16(data);
	request.sequence = 0;
	request.serial = 0;
	request.unit = { data[6] };
	request.reject = 0;
	request.start = request.count = 0;	// stays a bad count when a read has the wrong length
	if(frameLength == 6)
	{
		request.start = be16(data + 8);
		request.count = be16(data + 10);
	}
	classify(request, data[7]);
	return { ParseStatus::Complete, total };
}

ParseResult parseSolarmanV5(const uint8_t* data, size_t length, NetRequest& request)
{
	if(length < V5HeaderSize)
		return { ParseStatus::NeedMore, 0 };
	if(data[0] != V5Start || data[3] != V5Prefix || data[4] != V5RequestControl)
		return { ParseStatus::Bad, 0 };
	const uint16_t payloadLength = le16(data + 1);
	if(payloadLength < V5RequestOverhead || payloadLength > V5MaxPayload)
		return { ParseStatus::Bad, 0 };
	const size_t total = V5HeaderSize + payloadLength + V5TrailerSize;
	if(length < total)
		return { ParseStatus::NeedMore, 0 };
	if(data[total - 1] != V5End)
		return { ParseStatus::Bad, 0 };
	const uint8_t checksum = v5Checksum(data + 1, V5HeaderSize - 1 + payloadLength);
	if(data[total - 2] != checksum)
		return { ParseStatus::Bad, 0 };
	const uint8_t* payload = data + V5HeaderSize;
	if(payload[0] != V5FrameType)
		return { ParseStatus::Bad, 0 };
	const uint8_t* rtu = payload + V5RequestOverhead;
	const size_t rtuLength = payloadLength - V5RequestOverhead;
	request.protocol = Protocol::SolarmanV5;
	request.transaction = 0;
	request.sequence = le16(data + 5);
	request.serial = le32(data + 7);
	request.reject = 0;
	if(rtuLength >= RtuReadRequestSize && crcMatches(rtu, rtuLength))
	{
		request.unit = { rtu[0] };
		request.start = be16(rtu + 2);
		request.count = be16(rtu + 4);
		classify(request, rtu[1]);
	}
	else
		return { ParseStatus::Bad, 0 };
	return { ParseStatus::Complete, total };
}

// Build the RTU answer (read or exception) and wrap it for either protocol.
size_t wrapAnswer(const NetRequest& request, const uint8_t* rtu, size_t rtuTotal,
	uint8_t* out, size_t capacity, uint32_t ownSerial)
{
	if(request.protocol == Protocol::ModbusTcp)
	{
		// MBAP = transaction(2) + protocol(2) + length(2) + unit(1) + function(1) + data.
		// The RTU frame is unit(1) + function(1) + data + crc(2); strip the CRC and prepend 6 MBAP bytes.
		const size_t pdu = rtuTotal - 2;	// unit + function + data, no CRC
		const size_t total = 6 + pdu;
		if(capacity < total)
			return 0;
		putBe16(out, request.transaction);
		putBe16(out + 2, ModbusProtocolId);
		putBe16(out + 4, static_cast<uint16_t>(pdu));
		memcpy(out + 6, rtu, pdu);
		return total;
	}
	const size_t payloadLength = V5AnswerOverhead + rtuTotal;
	const size_t total = V5HeaderSize + payloadLength + V5TrailerSize;
	if(capacity < total)
		return 0;
	out[0] = V5Start;
	putLe16(out + 1, static_cast<uint16_t>(payloadLength));
	out[3] = V5Prefix;
	out[4] = V5AnswerControl;
	putLe16(out + 5, request.sequence);
	putLe32(out + 7, request.serial ? request.serial : ownSerial);
	out[11] = V5FrameType;
	out[12] = 0x01;	// status
	memset(out + 13, 0, 12);	// time and placeholders
	memcpy(out + V5HeaderSize + V5AnswerOverhead, rtu, rtuTotal);
	out[total - 2] = v5Checksum(out + 1, V5HeaderSize - 1 + payloadLength);
	out[total - 1] = V5End;
	return total;
}

}

ParseResult Gateway::parseRequest(const uint8_t* data, size_t length, NetRequest& request) const
{
	if(length < 4)
		return { ParseStatus::NeedMore, 0 };
	// V5 when byte0 == A5 AND byte3 == 0x10; Modbus TCP when bytes 2..3 are 00 00.
	if(data[0] == V5Start && data[3] == V5Prefix)
		return parseSolarmanV5(data, length, request);
	if(data[2] == 0 && data[3] == 0)
		return parseModbusTcp(data, length, request);
	return { ParseStatus::Bad, 0 };
}

size_t Gateway::writeAnswer(const NetRequest& request, const uint16_t* values, uint8_t* out, size_t capacity) const
{
	if(request.count < 1 || request.count > RegisterRange::MaxCount)
		return 0;
	uint8_t rtu[RtuReadAnswerHeader + RtuMaxAnswerPayload + 2];
	rtu[0] = request.unit.value;
	rtu[1] = request.function;
	const uint8_t byteCount = static_cast<uint8_t>(request.count * 2);
	rtu[2] = byteCount;
	for(uint16_t i = 0; i < request.count; i++)
	{
		rtu[3 + 2 * i] = static_cast<uint8_t>(values[i] >> 8);
		rtu[4 + 2 * i] = static_cast<uint8_t>(values[i]);
	}
	const size_t rtuLength = RtuReadAnswerHeader + byteCount;
	appendCrc(rtu, rtuLength);
	return wrapAnswer(request, rtu, rtuLength + 2, out, capacity, ownSerialValue);
}

size_t Gateway::writeException(const NetRequest& request, uint8_t code, uint8_t* out, size_t capacity) const
{
	uint8_t rtu[RtuExceptionSize];
	rtu[0] = request.unit.value;
	rtu[1] = static_cast<uint8_t>(request.function | 0x80);
	rtu[2] = code;
	appendCrc(rtu, 3);
	return wrapAnswer(request, rtu, RtuExceptionSize, out, capacity, ownSerialValue);
}

}
