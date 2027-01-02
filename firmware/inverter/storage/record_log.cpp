#include "record_log.h"

#include <string.h>

#include "../modbus_client.h"

namespace inverter {

namespace {

constexpr uint16_t RecordMark = 0x5AC3;
constexpr uint32_t UnknownTime = 0xFFFFFFFF;

uint16_t checkOf(const void* data, size_t length) { return modbusCrc(static_cast<const uint8_t*>(data), length); }

// CRC-32. The 16 bits above are too few for what a power cut can leave of a long record.
uint32_t longCheckOf(const void* data, size_t length)
{
	const uint8_t* bytes = static_cast<const uint8_t*>(data);
	uint32_t check = 0xFFFFFFFF;
	while(length--)
	{
		check ^= *bytes++;
		for(int bit = 0; bit < 8; bit++)
			check = check >> 1 ^ (check & 1 ? 0xEDB88320 : 0);
	}
	return ~check;
}

}

uint16_t RecordLog::checkOf(const RecordHead& head) { return inverter::checkOf(&head, offsetof(RecordHead, headCheck)); }

bool RecordLog::readSector(uint32_t sequence, SectorHead& head)
{
	chip.read(addressOf(sequence, 0), &head, sizeof(head));
	return head.mark == mark && head.sequence == sequence && head.check == inverter::checkOf(&head, offsetof(SectorHead, check));
}

bool RecordLog::readHead(const Place& place, RecordHead& head)
{
	if(place.offset + sizeof(head) > FlashChip::SectorSize)
		return false;
	chip.read(addressOf(place.sequence, place.offset), &head, sizeof(head));
	return head.mark == RecordMark && head.headCheck == checkOf(head) && place.offset + sizeOf(head.length) <= FlashChip::SectorSize;
}

bool RecordLog::isBlank(uint32_t sequence, uint32_t from)
{
	uint8_t part[64];
	for(; from < FlashChip::SectorSize; from += static_cast<uint32_t>(sizeof(part)))
	{
		const size_t length = FlashChip::SectorSize - from < sizeof(part) ? FlashChip::SectorSize - from : sizeof(part);
		chip.read(addressOf(sequence, from), part, length);
		for(size_t i = 0; i < length; i++)
			if(part[i] != 0xFF)
				return false;
	}
	return true;
}

void RecordLog::mount()
{
	newest = 0;
	used = FlashChip::SectorSize;
	next = Next::Old;
	failures = 0;
	for(uint32_t sector = 0; sector < sectorCount; sector++)
	{
		SectorHead head;
		chip.read((firstSector + sector) * FlashChip::SectorSize, &head, sizeof(head));
		if(head.sequence > newest && head.sequence % sectorCount == sector && readSector(head.sequence, head))
			newest = head.sequence;
	}
	if(!newest)
		return;
	Place place = startOf(newest);
	RecordHead head;
	while(readHead(place, head))
		place.offset = static_cast<uint16_t>(place.offset + sizeOf(head.length));
	// Behind the last record nothing may have been started: what a power cut left there cannot be written again
	if(isBlank(newest, place.offset))
		used = place.offset;
}

uint32_t RecordLog::oldest() const
{
	// One less than fit: the sector after the newest is erased, or will be
	return newest + 2 > sectorCount ? newest + 2 - sectorCount : 1;
}

void RecordLog::tick()
{
	if(next == Next::Ready || isBroken() || chip.busy())
		return;
	// Always erased anew after a start: a sector whose erasing was cut short can look empty and still forget what it is given
	if(next == Next::Erasing && isBlank(newest + 1, 0))
	{
		next = Next::Ready;
		return;
	}
	if(next == Next::Erasing)
		failures++;
	next = Next::Erasing;
	chip.beginErase(addressOf(newest + 1, 0));
}

bool RecordLog::openNext()
{
	if(next != Next::Ready)
		return false;
	SectorHead head = { mark, newest + 1, 0, 0xFF, 0xFF }, written;
	head.check = inverter::checkOf(&head, offsetof(SectorHead, check));
	next = Next::Old;
	if(!chip.program(addressOf(newest + 1, 0), &head, sizeof(head)) || !readSector(newest + 1, written))
	{
		failures++;
		return false;
	}
	newest++;
	used = FirstOffset;
	return true;
}

bool RecordLog::append(const Record& record, const void* body, Place& place)
{
	if(isBroken() || record.length > LongestBody || chip.busy())
		return false;
	if(used + sizeOf(record.length) > FlashChip::SectorSize && !openNext())
		return false;
	place = { newest, static_cast<uint16_t>(used) };
	RecordHead head = { RecordMark, record.length, record.boot, record.uptime, longCheckOf(body, record.length), 0, 0xFFFF, UnknownTime,
		static_cast<uint8_t>(record.delivered ? 0 : 0xFF), { 0xFF, 0xFF, 0xFF } };
	head.headCheck = checkOf(head);
	if(record.time)
	{
		head.time = record.time;
		head.timeCheck = inverter::checkOf(&head.time, sizeof(head.time));
	}
	const uint32_t address = addressOf(newest, used);
	RecordHead written;
	const bool good = chip.program(address, &head, sizeof(head))
		&& chip.program(address + static_cast<uint32_t>(sizeof(head)), body, record.length) && readHead(place, written);
	used += sizeOf(record.length);
	if(good && isSame(place, body, record.length))
	{
		failures = 0;
		return true;
	}
	failures++;
	used = FlashChip::SectorSize;
	return false;
}

bool RecordLog::isSame(const Place& place, const void* body, size_t length)
{
	uint8_t part[64];
	const uint8_t* wanted = static_cast<const uint8_t*>(body);
	for(size_t from = 0; from < length; from += sizeof(part))
	{
		const size_t count = length - from < sizeof(part) ? length - from : sizeof(part);
		chip.read(addressOf(place.sequence, static_cast<uint32_t>(place.offset + sizeof(RecordHead) + from)), part, count);
		if(memcmp(part, wanted + from, count))
			return false;
	}
	return true;
}

bool RecordLog::find(Place& place, Record& record, bool skipFinished)
{
	if(place.sequence < oldest())
		place = begin();
	for(; place.sequence <= newest; place = startOf(place.sequence + 1))
	{
		SectorHead sector;
		RecordHead head;
		if(readSector(place.sequence, sector) && !(skipFinished && sector.finished != 0xFF) && readHead(place, head))
		{
			const bool timed = head.time != UnknownTime && head.timeCheck == inverter::checkOf(&head.time, sizeof(head.time));
			record = { head.boot, head.uptime, timed ? head.time : 0, head.length, head.bodyCheck, head.delivered != 0xFF };
			return true;
		}
		if(place.sequence == newest)
			return false;
	}
	return false;
}

Place RecordLog::after(const Place& place, const Record& record)
{
	return { place.sequence, static_cast<uint16_t>(place.offset + sizeOf(record.length)) };
}

bool RecordLog::readBody(const Place& place, const Record& record, void* body)
{
	chip.read(addressOf(place.sequence, static_cast<uint32_t>(place.offset + sizeof(RecordHead))), body, record.length);
	return longCheckOf(body, record.length) == record.check;
}

uint32_t RecordLog::newestBoot()
{
	for(uint32_t sequence = newest; sequence && sequence >= oldest(); sequence--)
	{
		uint32_t boot = 0;
		SectorHead sector;
		RecordHead head;
		if(!readSector(sequence, sector))
			continue;
		for(Place place = startOf(sequence); readHead(place, head); place.offset = static_cast<uint16_t>(place.offset + sizeOf(head.length)))
			boot = head.boot > boot ? head.boot : boot;
		if(boot)
			return boot;
	}
	return 0;
}

void RecordLog::setTime(const Place& place, uint32_t time)
{
	RecordHead head;
	SectorHead sector;
	if(!readSector(place.sequence, sector) || !readHead(place, head) || head.time != UnknownTime || head.timeCheck != 0xFFFF)
		return;
	head.time = time;
	head.timeCheck = inverter::checkOf(&time, sizeof(time));
	static_assert(offsetof(RecordHead, time) == offsetof(RecordHead, timeCheck) + sizeof(head.timeCheck), "next to each other");
	chip.program(addressOf(place.sequence, static_cast<uint32_t>(place.offset + offsetof(RecordHead, timeCheck))),
		reinterpret_cast<const uint8_t*>(&head) + offsetof(RecordHead, timeCheck),
		sizeof(head.timeCheck) + sizeof(head.time));
}

bool RecordLog::addTimes(Place& place, uint32_t boot, uint32_t zero)
{
	Record record;
	for(int i = 0; i < 20; i++)
	{
		if(!find(place, record))
			return true;
		if(record.boot == boot && !record.time)
			setTime(place, zero + record.uptime);
		place = after(place, record);
	}
	return false;
}

bool RecordLog::clear(uint32_t& sector)
{
	constexpr uint32_t AtOnce = 32;
	const SectorHead nothing = {};
	for(const uint32_t end = sector + AtOnce; sector < end && sector < sectorCount; sector++)
	{
		const uint32_t address = (firstSector + sector) * FlashChip::SectorSize;
		SectorHead head;
		chip.read(address, &head, sizeof(head));
		if(head.mark == mark)
			chip.program(address, &nothing, sizeof(nothing));
	}
	if(sector < sectorCount)
		return false;
	mount();
	return true;
}

void RecordLog::setDelivered(const Place& place)
{
	RecordHead head;
	SectorHead sector;
	const uint8_t yes = 0;
	if(readSector(place.sequence, sector) && readHead(place, head) && head.delivered == 0xFF)
		chip.program(addressOf(place.sequence, static_cast<uint32_t>(place.offset + offsetof(RecordHead, delivered))), &yes, 1);
}

bool RecordLog::allDelivered(uint32_t sequence)
{
	SectorHead sector;
	RecordHead head;
	if(!readSector(sequence, sector) || sector.finished != 0xFF)
		return true;
	for(Place place = startOf(sequence); readHead(place, head); place.offset = static_cast<uint16_t>(place.offset + sizeOf(head.length)))
		if(head.delivered == 0xFF)
			return false;
	return true;
}

void RecordLog::setFinished(uint32_t sequence)
{
	SectorHead sector;
	const uint8_t yes = 0;
	if(readSector(sequence, sector) && sector.finished == 0xFF)
		chip.program(addressOf(sequence, offsetof(SectorHead, finished)), &yes, 1);
}

}
