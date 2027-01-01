// A way back for a closed logger whose new firmware does not start: the bootloader then waits for an app over USB, see
// docs/stock-firmware.md. No other part of the bootloader's settings is touched, and nothing at all when an update goes well.
//
// The record has one page for each thing that happened, so that every page is written only once between two erases.

#include <string.h>
#include "lsw3.h"
#include "lsw3_flash.h"
#include "lsw3_rescue.h"
#include "wland_flash.h"

#define MAGIC		0x5253574C
#define HEADER		0						// of which version this is about
#define FIRST_START	1
#define ASKED		(FIRST_START + RESCUE_STARTS)	// the bootloader was asked to wait
#define PROVEN		(ASKED + 1)

typedef struct { uint32_t magic, version, check; } Header;

static bool g_open;		// this version is not proven yet
static bool g_first;	// and never started before

static uint32_t Address(int page) { return RESCUE_RECORD + page * PAGE; }

static int Read(int page, Header* header)
{
	return rda5981_read_flash(Address(page), (char*)header, sizeof(*header)) ? LSW3_ERR_FLASH : LSW3_OK;
}

static int Write(int page, const Header* header)
{
	uint8_t data[PAGE] __attribute__((aligned(4)));
	memset(data, 0, sizeof(data));
	memcpy(data, header, sizeof(*header));
	return LSW3_WritePage(Address(page), data);
}

static int Happened(int page, bool* happened)
{
	Header found;
	const int ret = Read(page, &found);
	*happened = found.magic != 0xFFFFFFFF;	// also if the power failed while it was written
	return ret;
}

static int StartOver(const Header* header)
{
	return rda5981_erase_flash(RESCUE_RECORD, SECTOR) ? LSW3_ERR_FLASH : Write(HEADER, header);
}

static int CountStart(const Header* header)
{
	for(int page = FIRST_START; page < ASKED; page++)
	{
		bool used = true;
		const int ret = Happened(page, &used);
		if(ret)
			return ret;
		if(!used)
		{
			const int written = Write(page, header);
			g_first = !written && page == FIRST_START;
			return written;
		}
	}
	// In this order: if the power fails in between, it only starts counting again
	const int ret = Write(ASKED, header);
	return ret ? ret : LSW3_SetBootWaits(true);
}

int LSW3_Rescue_Begin(const char* version)
{
	Header wanted = { MAGIC, LSW3_Crc(0, (const uint8_t*)version, strlen(version)), 0 }, found;
	wanted.check = LSW3_Crc(0, (const uint8_t*)&wanted, sizeof(wanted) - sizeof(wanted.check));
	bool asked = false, proven = false, waits = false;
	g_open = g_first = false;
	int ret = Read(HEADER, &found);
	if(ret || (ret = Happened(ASKED, &asked)) || (ret = Happened(PROVEN, &proven)) || (ret = LSW3_BootWaits(&waits)))
		return ret;
	const bool known = !memcmp(&found, &wanted, sizeof(found));
	if(known && proven && !waits)
		return LSW3_OK;
	g_open = true;
	// Asked, and yet this runs: an app came over USB, or somebody ended the waiting
	if(!known || proven || (asked && !waits))
		ret = StartOver(&wanted);
	return ret ? ret : CountStart(&wanted);
}

bool LSW3_Rescue_IsFirstStart(void) { return g_first; }

int LSW3_Rescue_Proven(void)
{
	if(!g_open || LSW3_OTA_IsActive())
		return LSW3_OK;
	const Header header = { MAGIC, 0, 0 };
	bool proven = false;
	int ret = LSW3_SetBootWaits(false);
	if(!ret)
		ret = Happened(PROVEN, &proven);
	if(!ret && !proven)
		ret = Write(PROVEN, &header);
	g_open = ret != LSW3_OK;
	return ret;
}
