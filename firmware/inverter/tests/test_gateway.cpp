// Tests for the gateway protocol parser and writer. Exit code 0 means every check passed.
#include "../gateway/gateway.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

using namespace inverter;

static int failures = 0;
#define CHECK(condition) \
	do { if(!(condition)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while(0)

using Bytes = std::vector<uint8_t>;

static uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
static uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
static uint32_t le32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24); }

static uint16_t modbusCrc(const uint8_t* data, size_t length)
{
	uint16_t crc = 0xFFFF;
	for(size_t i = 0; i < length; i++)
	{
		crc ^= data[i];
		for(int bit = 0; bit < 8; bit++)
			crc = crc & 1 ? (crc >> 1) ^ 0xA001 : crc >> 1;
	}
	return crc;
}

static Bytes withCrc(Bytes frame)
{
	const uint16_t crc = modbusCrc(frame.data(), frame.size());
	frame.push_back(static_cast<uint8_t>(crc));
	frame.push_back(static_cast<uint8_t>(crc >> 8));
	return frame;
}

static Bytes modbusTcpRequest(uint16_t transaction, uint8_t unit, uint8_t function, uint16_t start, uint16_t count)
{
	Bytes frame;
	frame.push_back(static_cast<uint8_t>(transaction >> 8));
	frame.push_back(static_cast<uint8_t>(transaction));
	frame.push_back(0); frame.push_back(0);
	const uint16_t length = 6;
	frame.push_back(static_cast<uint8_t>(length >> 8));
	frame.push_back(static_cast<uint8_t>(length));
	frame.push_back(unit);
	frame.push_back(function);
	frame.push_back(static_cast<uint8_t>(start >> 8));
	frame.push_back(static_cast<uint8_t>(start));
	frame.push_back(static_cast<uint8_t>(count >> 8));
	frame.push_back(static_cast<uint8_t>(count));
	return frame;
}

static Bytes v5Request(uint16_t sequence, uint32_t serial, const Bytes& rtu)
{
	Bytes frame;
	const size_t payloadLen = 15 + rtu.size();
	frame.push_back(0xA5);
	frame.push_back(static_cast<uint8_t>(payloadLen));
	frame.push_back(static_cast<uint8_t>(payloadLen >> 8));
	frame.push_back(0x10);
	frame.push_back(0x45);
	frame.push_back(static_cast<uint8_t>(sequence));
	frame.push_back(static_cast<uint8_t>(sequence >> 8));
	frame.push_back(static_cast<uint8_t>(serial));
	frame.push_back(static_cast<uint8_t>(serial >> 8));
	frame.push_back(static_cast<uint8_t>(serial >> 16));
	frame.push_back(static_cast<uint8_t>(serial >> 24));
	frame.push_back(0x02);
	frame.push_back(0x00); frame.push_back(0x00);
	for(int i = 0; i < 12; i++) frame.push_back(0x00);
	frame.insert(frame.end(), rtu.begin(), rtu.end());
	uint16_t sum = 0;
	for(size_t i = 1; i < frame.size(); i++)
		sum += frame[i];
	frame.push_back(static_cast<uint8_t>(sum));
	frame.push_back(0x15);
	return frame;
}

static Bytes rtuReadRequest(uint8_t unit, uint8_t function, uint16_t start, uint16_t count)
{
	Bytes frame = { unit, function, static_cast<uint8_t>(start >> 8), static_cast<uint8_t>(start),
		static_cast<uint8_t>(count >> 8), static_cast<uint8_t>(count) };
	return withCrc(frame);
}

static Gateway g(0x80000000);

// Feed a frame byte by byte and check that it parses only when complete.
static void byteByByte()
{
	const Bytes full = modbusTcpRequest(0x1234, 1, 3, 0x0400, 10);
	for(size_t i = 0; i < full.size() - 1; i++)
	{
		NetRequest request = {};
		const ParseResult result = g.parseRequest(full.data(), i, request);
		CHECK(result.status == ParseStatus::NeedMore);
	}
	NetRequest request = {};
	const ParseResult result = g.parseRequest(full.data(), full.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(result.consumed == full.size());
	CHECK(request.protocol == Protocol::ModbusTcp);
	CHECK(request.transaction == 0x1234);
	CHECK(request.unit.value == 1);
	CHECK(request.function == 3);
	CHECK(request.start == 0x0400);
	CHECK(request.count == 10);
	CHECK(request.reject == 0);
}

// Two joined Modbus TCP requests in one buffer.
static void twoJoinedRequests()
{
	Bytes first = modbusTcpRequest(1, 1, 3, 0, 5);
	Bytes second = modbusTcpRequest(2, 1, 4, 0x100, 3);
	Bytes joined;
	joined.insert(joined.end(), first.begin(), first.end());
	joined.insert(joined.end(), second.begin(), second.end());
	NetRequest request = {};
	ParseResult result = g.parseRequest(joined.data(), joined.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(result.consumed == first.size());
	CHECK(request.transaction == 1);
	result = g.parseRequest(joined.data() + first.size(), joined.size() - first.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(result.consumed == second.size());
	CHECK(request.transaction == 2);
	CHECK(request.function == 4);
}

static void damagedV5Crc()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 10);
	Bytes frame = v5Request(1, 0, rtu);
	frame[frame.size() - 3] ^= 0xFF;
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Bad);
}

static void damagedV5Checksum()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 10);
	Bytes frame = v5Request(1, 0, rtu);
	frame[frame.size() - 2] ^= 0xFF;
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Bad);
}

static void damagedV5End()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 10);
	Bytes frame = v5Request(1, 0, rtu);
	frame[frame.size() - 1] = 0x00;
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Bad);
}

static void giantLengths()
{
	Bytes frame = modbusTcpRequest(1, 1, 3, 0, 10);
	frame[4] = 0xFF; frame[5] = 0x0F;
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Bad);
}

// Every function code 0..255: 3 and 4 are reads, everything else gets reject 1.
static void everyFunctionCode()
{
	for(int fn = 0; fn < 256; fn++)
	{
		Bytes rtu = rtuReadRequest(1, static_cast<uint8_t>(fn), 0, 1);
		Bytes frame = v5Request(1, 0, rtu);
		NetRequest request = {};
		const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
		if(result.status != ParseStatus::Complete)
		{
			printf("fn %d: status %d\n", fn, static_cast<int>(result.status));
			CHECK(result.status == ParseStatus::Complete);
			continue;
		}
		if(fn == 3 || fn == 4)
			CHECK(request.reject == 0);
		else
			CHECK(request.reject == 1);
	}
}

static void counts()
{
	for(uint32_t count : { 0u, 1u, 125u, 126u, 65535u })
	{
		Bytes rtu = rtuReadRequest(1, 3, 0, static_cast<uint16_t>(count));
		Bytes frame = v5Request(1, 0, rtu);
		NetRequest request = {};
		const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
		CHECK(result.status == ParseStatus::Complete);
		if(count >= 1 && count <= 125)
			CHECK(request.reject == 0);
		else
			CHECK(request.reject == 3);
	}
}

static void startCountOverflow()
{
	Bytes rtu = rtuReadRequest(1, 3, 0xFF00, 0x0100);
	Bytes frame = v5Request(1, 0, rtu);
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(request.reject == 3);
}

static void v5SerialZero()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 5);
	Bytes frame = v5Request(1, 0, rtu);
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(request.serial == 0);
}

static void v5SequenceEcho()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 5);
	Bytes frame = v5Request(0x42, 0x12345678, rtu);
	NetRequest request = {};
	const ParseResult result = g.parseRequest(frame.data(), frame.size(), request);
	CHECK(result.status == ParseStatus::Complete);
	CHECK(request.sequence == 0x42);
	CHECK(request.serial == 0x12345678);
}

static void bothProtocolsOnOneParser()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 5);
	Bytes v5 = v5Request(1, 0, rtu);
	Bytes mb = modbusTcpRequest(1, 1, 3, 0, 5);
	NetRequest request = {};
	ParseResult result = g.parseRequest(v5.data(), v5.size(), request);
	CHECK(result.status == ParseStatus::Complete && request.protocol == Protocol::SolarmanV5);
	result = g.parseRequest(mb.data(), mb.size(), request);
	CHECK(result.status == ParseStatus::Complete && request.protocol == Protocol::ModbusTcp);
}

// Sniffing: transaction ids 0xA500..0xA5FF must be parsed as Modbus TCP, not V5.
static void sniffingModbusTcpWithA5Transaction()
{
	for(uint16_t tid = 0xA500; tid <= 0xA5FF; tid += 0x11)
	{
		Bytes mb = modbusTcpRequest(tid, 1, 3, 0, 5);
		NetRequest request = {};
		const ParseResult result = g.parseRequest(mb.data(), mb.size(), request);
		CHECK(result.status == ParseStatus::Complete);
		CHECK(request.protocol == Protocol::ModbusTcp);
		CHECK(request.transaction == tid);
	}
}

// Less than 4 bytes: always NeedMore.
static void needsFourBytesToSniff()
{
	Bytes mb = modbusTcpRequest(0xA5A5, 1, 3, 0, 5);
	for(size_t i = 0; i < 4 && i < mb.size() - 1; i++)
	{
		NetRequest request = {};
		const ParseResult result = g.parseRequest(mb.data(), i, request);
		CHECK(result.status == ParseStatus::NeedMore);
	}
}

static void writeAnswerModbusTcp()
{
	Bytes mb = modbusTcpRequest(0x1234, 1, 3, 0x0400, 5);
	NetRequest request = {};
	g.parseRequest(mb.data(), mb.size(), request);
	uint16_t values[5] = { 0x1111, 0x2222, 0x3333, 0x4444, 0x5555 };
	uint8_t out[256];
	const size_t len = g.writeAnswer(request, values, out, sizeof(out));
	CHECK(len == 9 + 10);
	CHECK(be16(out) == 0x1234);
	CHECK(out[6] == 1);
	CHECK(out[7] == 3);
	CHECK(out[8] == 10);
	for(int i = 0; i < 5; i++)
		CHECK(be16(out + 9 + 2 * i) == values[i]);
}

static void writeExceptionModbusTcp()
{
	Bytes mb = modbusTcpRequest(0x1234, 1, 6, 0, 1);
	NetRequest request = {};
	g.parseRequest(mb.data(), mb.size(), request);
	uint8_t out[64];
	const size_t len = g.writeException(request, 1, out, sizeof(out));
	CHECK(len == 9);
	CHECK(be16(out) == 0x1234);
	CHECK(out[6] == 1);
	CHECK(out[7] == 0x86);
	CHECK(out[8] == 1);
}

static void writeAnswerV5()
{
	Bytes rtu = rtuReadRequest(1, 3, 0, 3);
	Bytes frame = v5Request(0x42, 0x12345678, rtu);
	NetRequest request = {};
	g.parseRequest(frame.data(), frame.size(), request);
	uint16_t values[3] = { 0xAAAA, 0xBBBB, 0xCCCC };
	uint8_t out[256];
	const size_t len = g.writeAnswer(request, values, out, sizeof(out));
	CHECK(len > 0);
	CHECK(out[0] == 0xA5);
	CHECK(out[3] == 0x10);
	CHECK(out[4] == 0x15);
	CHECK(le16(out + 5) == 0x42);
	CHECK(le32(out + 7) == 0x12345678);
	CHECK(out[11] == 0x02);
	CHECK(out[12] == 0x01);
	CHECK(out[len - 1] == 0x15);
	const uint8_t* rtuAnswer = out + 25;
	CHECK(rtuAnswer[0] == 1);
	CHECK(rtuAnswer[1] == 3);
	CHECK(rtuAnswer[2] == 6);
	CHECK(be16(rtuAnswer + 3) == 0xAAAA);
	CHECK(be16(rtuAnswer + 5) == 0xBBBB);
	CHECK(be16(rtuAnswer + 7) == 0xCCCC);
}

// V5 answer with serial 0 uses our own serial.
static void writeAnswerV5OwnSerial()
{
	Gateway own(0x80000001);
	Bytes rtu = rtuReadRequest(1, 3, 0, 1);
	Bytes frame = v5Request(1, 0, rtu);
	NetRequest request = {};
	own.parseRequest(frame.data(), frame.size(), request);
	uint16_t values[1] = { 0x1234 };
	uint8_t out[256];
	const size_t len = own.writeAnswer(request, values, out, sizeof(out));
	CHECK(len > 0);
	CHECK(le32(out + 7) == 0x80000001);
}

// The answer carries the unit the client sent, even 0 or 255.
static void answerEchoesClientUnit()
{
	for(uint8_t unit : { uint8_t(0), uint8_t(1), uint8_t(255) })
	{
		Bytes mb = modbusTcpRequest(0x1234, unit, 3, 0, 1);
		NetRequest request = {};
		g.parseRequest(mb.data(), mb.size(), request);
		CHECK(request.unit.value == unit);
		uint16_t values[1] = { 0xABCD };
		uint8_t out[64];
		const size_t len = g.writeAnswer(request, values, out, sizeof(out));
		CHECK(len > 0);
		CHECK(out[6] == unit);
	}
}

// Random bytes fuzz loop with a fixed seed.
static void fuzz()
{
	srand(42);
	for(int iter = 0; iter < 10000; iter++)
	{
		const size_t length = static_cast<size_t>(rand() % 64);
		uint8_t data[64];
		for(size_t i = 0; i < length; i++)
			data[i] = static_cast<uint8_t>(rand());
		NetRequest request = {};
		const ParseResult result = g.parseRequest(data, length, request);
		if(result.status == ParseStatus::Complete)
			CHECK(result.consumed <= length);
		uint8_t out[512];
		uint16_t values[125] = {};
		if(request.reject == 0)
			g.writeAnswer(request, values, out, sizeof(out));
		g.writeException(request, 1, out, sizeof(out));
	}
}

int main()
{
	byteByByte();
	twoJoinedRequests();
	damagedV5Crc();
	damagedV5Checksum();
	damagedV5End();
	giantLengths();
	everyFunctionCode();
	counts();
	startCountOverflow();
	v5SerialZero();
	v5SequenceEcho();
	bothProtocolsOnOneParser();
	sniffingModbusTcpWithA5Transaction();
	needsFourBytesToSniff();
	writeAnswerModbusTcp();
	writeExceptionModbusTcp();
	writeAnswerV5();
	writeAnswerV5OwnSerial();
	answerEchoesClientUnit();
	fuzz();
	printf(failures ? "%d checks FAILED\n" : "all gateway checks passed\n", failures);
	return failures != 0;
}
