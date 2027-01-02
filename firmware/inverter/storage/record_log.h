#pragma once

#include "flash_chip.h"

namespace inverter {

// Where a record is. Stays good when newer ones arrive, and is noticed when the record has been overwritten.
struct Place
{
	uint32_t sequence;	// of its sector
	uint16_t offset;	// in it

	bool operator==(const Place& other) const { return sequence == other.sequence && offset == other.offset; }
};

struct Record
{
	uint32_t boot;		// counts the starts of the logger
	uint32_t uptime;	// seconds since that start
	uint32_t time;		// seconds since 1970, 0 while unknown
	uint16_t length;
	uint32_t check;
	bool delivered;
};

// Records in a ring of flash sectors, the newest in place of the oldest. Survives a power cut at any moment: a record that
// was not finished is not there afterwards, and all before it still are.
//
// A sector starts with its sequence number, which also says where in the ring it is. The number, and the start of each
// record, are written once. Three things are added later, which flash can do without erasing: the time of a record, that it
// was delivered, and that all in a sector were.
class RecordLog
{
public:
	static constexpr size_t LongestBody = 4040;

	// Another mark for what must never be taken for records of this kind: another layout, or other contents in the same place
	static constexpr uint32_t HistoryMark = 0x3157534C, MessageMark = 0x4D57534C;	// "LSW1", "LSWM"

	RecordLog(FlashChip& chip, uint32_t firstSector, uint32_t sectorCount, uint32_t mark = HistoryMark)
		: chip(chip), firstSector(firstSector), sectorCount(sectorCount), mark(mark) {}

	// Finds the newest record. The chip must not be busy for this, nor for anything below.
	void mount();
	// Call often: erases the next sector ahead of time, so that append() never has to wait for it
	void tick();
	// The boot number in the newest records, 0 when there are none
	uint32_t newestBoot();
	// False when it cannot be done right now: try again later
	bool append(const Record& record, const void* body, Place& place);
	// Several records in a row could not be read back
	bool isBroken() const { return failures >= MostFailures; }

	Place begin() const { return { oldest(), FirstOffset }; }
	// The sector that is being filled
	uint32_t current() const { return newest; }
	Place startOf(uint32_t sequence) const { return { sequence, FirstOffset }; }
	// Moves `place` on to the next record, if it is not at one. False at the end; what is appended later is then found from there.
	bool find(Place& place, Record& record, bool skipFinished = false);
	static Place after(const Place& place, const Record& record);
	bool readBody(const Place& place, const Record& record, void* body);

	void setTime(const Place& place, uint32_t time);
	// Adds it to the records of this start from `place` on, a few at a time. `zero` is the time at uptime 0. True when all have it
	bool addTimes(Place& place, uint32_t boot, uint32_t zero);
	// Forgets all records, a few sectors with each call, from 0 on. True when it is done. What was in them is overwritten only later.
	bool clear(uint32_t& sector);
	void setDelivered(const Place& place);
	bool allDelivered(uint32_t sequence);
	// All in it are delivered: find() can skip it
	void setFinished(uint32_t sequence);

private:
	static constexpr uint16_t FirstOffset = 12;
	static constexpr uint8_t MostFailures = 3;

	struct SectorHead { uint32_t mark, sequence; uint16_t check; uint8_t finished, unused; };
	struct RecordHead
	{
		uint16_t mark, length;
		uint32_t boot, uptime;
		uint32_t bodyCheck;
		uint16_t headCheck;
		// Added later
		uint16_t timeCheck;
		uint32_t time;
		uint8_t delivered, unused[3];
	};
	static_assert(sizeof(SectorHead) == FirstOffset && sizeof(RecordHead) == 28, "as they are on the chip");
	static_assert(FirstOffset + sizeof(RecordHead) + LongestBody <= FlashChip::SectorSize, "the longest record fits into a sector");

	enum class Next : uint8_t { Old, Erasing, Ready };

	static uint32_t sizeOf(uint16_t length) { return static_cast<uint32_t>(sizeof(RecordHead)) + ((length + 3u) & ~3u); }
	static uint16_t checkOf(const RecordHead& head);
	uint32_t addressOf(uint32_t sequence, uint32_t offset) const
	{
		return (firstSector + sequence % sectorCount) * FlashChip::SectorSize + offset;
	}
	uint32_t oldest() const;
	bool readSector(uint32_t sequence, SectorHead& head);
	bool readHead(const Place& place, RecordHead& head);
	bool isBlank(uint32_t sequence, uint32_t from);
	bool isSame(const Place& place, const void* body, size_t length);
	bool openNext();

	FlashChip& chip;
	const uint32_t firstSector, sectorCount, mark;
	uint32_t newest = 0;	// 0 when the ring is empty: the first sector gets number 1
	uint32_t used = FlashChip::SectorSize;	// of the newest sector. Full means that a new one is needed.
	Next next = Next::Old;
	uint8_t failures = 0;
};

}
