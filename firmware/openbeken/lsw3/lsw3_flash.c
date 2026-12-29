// Flash layout and web updates for the Solarman LSW-3, whose Hi-Flying bootloader stays in place.
//
// The bootloader installs an "HF-LPBX300 Image" file from 0x18100000 when its settings say so. It checks the file
// before touching the app, and tries again if power is lost while installing.
//
// The SDK masks every flash address with (flash size - 1), and assumes 1 MB until told otherwise. With that default,
// a write to 0x18101000 lands on the bootloader. Nothing here writes above 1 MB until the layout has been confirmed.

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "lsw3.h"
#include "lsw3_flash.h"
#include "wland_flash.h"
#include "wland_flash_wp.h"

#ifdef FLASH_PROTECT_ENABLE
#error "The bootloader cannot lift flash write protection, so it could never install an update"
#endif

#ifndef LSW3_MAPPED
#define LSW3_MAPPED(addr) ((const uint8_t*)(addr))
#endif

#define FLASH_SIZE_2MB		0x200000
#define BOOT_START			0x18001000
#define BOOT_END			0x18004000
#define BOOT_CONFIG			0x18004000
#define FACTORY_DATA		0x18005000
#define SDK_DATA			0x180FF000
#define STAGE_START			0x18100000
#define STAGE_MAX			(RESCUE_RECORD - STAGE_START)
#define APP_MAX				0xC8000

#define BOOT_CONFIG_LEN		0x80
#define BOOT_CONFIG_MAGIC	0x48464254
#define OTA_READY			0x0A0A55A0
#define BOOT_MARKER			0x1A
#define WAIT_FOR_APP		0xA5

#define HEADER_LEN			0x100
#define LZMA_HEADER_LEN		13

// The parts of the SDK's record worth keeping: MAC address, crystal, power and radio calibration.
// Wi-Fi credentials and network settings are left out.
#define SDK_RECORD_LEN		0x500
#define SDK_FLAG_MAC		0x00001
#define SDK_FLAGS_KEEP		0x7C3E1
#define SDK_FLAGS_UNUSED	0xFFF80000

static bool g_supported;
static volatile bool g_active;
static uint32_t g_total;
static uint32_t g_written;
static uint32_t g_used;
static uint8_t g_page[PAGE] __attribute__((aligned(4)));
static uint8_t g_check[PAGE] __attribute__((aligned(4)));

static uint32_t Get32(const uint8_t* p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void Put32(uint8_t* p, uint32_t v)
{
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
}

uint32_t LSW3_Crc(uint32_t crc, const uint8_t* data, uint32_t len)
{
	while(len--)
	{
		crc ^= *data++;
		for(int i = 0; i < 8; i++)
			crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
	}
	return crc;
}

int LSW3_WritePage(uint32_t addr, uint8_t* page)
{
	uint8_t back[32] __attribute__((aligned(4)));	// not shared: a web thread and the main thread both write
	if(rda5981_write_flash(addr, (char*)page, PAGE))
		return LSW3_ERR_FLASH;
	for(uint32_t offset = 0; offset < PAGE; offset += sizeof(back))
		if(rda5981_read_flash(addr + offset, (char*)back, sizeof(back)) || memcmp(page + offset, back, sizeof(back)))
			return LSW3_ERR_FLASH;
	return LSW3_OK;
}

static bool IsTwoMegabyteLayout(void)
{
	static const char banner[] = "HF-LPBX30-2MB Bootloader";
	const uint8_t* boot = LSW3_MAPPED(BOOT_START);
	uint32_t len = BOOT_END - BOOT_START;
	bool found = false;
	for(uint32_t i = 0; i + sizeof(banner) - 1 <= len && !found; i++)
		found = !memcmp(boot + i, banner, sizeof(banner) - 1);
	// On a smaller chip the upper half would be a mirror of the lower half
	return found && memcmp(boot, LSW3_MAPPED(BOOT_START + 0x100000), len);
}

static bool IsSdkRecord(const uint8_t* record)
{
	uint32_t flags = Get32(record);
	return !(flags & SDK_FLAGS_UNUSED) && (flags & SDK_FLAG_MAC) && !memcmp(record + 4, "RDA5981", 8);
}

// The first page goes last: until then the copy does not look valid, so a power cut only means doing it again.
static int CopyFactoryData(void)
{
	int ret = LSW3_OK;
	uint8_t* record = (uint8_t*)malloc(SDK_RECORD_LEN);
	if(!record)
		return LSW3_ERR_FLASH;
	if(rda5981_read_flash(SDK_DATA, (char*)record, SDK_RECORD_LEN))
		ret = LSW3_ERR_FLASH;
	else if(!IsSdkRecord(record))
	{
		if(rda5981_read_flash(FACTORY_DATA, (char*)record, SDK_RECORD_LEN))
			ret = LSW3_ERR_FLASH;
		else if(IsSdkRecord(record))
		{
			Put32(record, Get32(record) & SDK_FLAGS_KEEP);
			if(rda5981_erase_flash(SDK_DATA, SECTOR))
				ret = LSW3_ERR_FLASH;
			for(int offset = SDK_RECORD_LEN - PAGE; offset >= 0 && !ret; offset -= PAGE)
				ret = LSW3_WritePage(SDK_DATA + offset, record + offset);
		}
	}
	free(record);
	return ret;
}

int LSW3_Flash_Init(void)
{
	g_active = false;
	g_supported = IsTwoMegabyteLayout() && !rda5981_set_flash_size(FLASH_SIZE_2MB);
	if(!g_supported)
		return LSW3_ERR_LAYOUT;
	return CopyFactoryData();
}

static int CheckHeader(const uint8_t* header, uint32_t total)
{
	if(memcmp(header, "HF-LPBX300 Image", 16) || Get32(header + 24) != 1)
		return LSW3_ERR_HEADER;
	for(int i = 36; i < HEADER_LEN; i++)
		if(header[i])
			return LSW3_ERR_HEADER;
	uint32_t app = Get32(header + 28);
	return Get32(header + 16) == total - HEADER_LEN && app > SECTOR && app <= APP_MAX ? LSW3_OK : LSW3_ERR_SIZE;
}

// Limits of the bootloader's unpacker
static int CheckLzma(const uint8_t* lzma, uint32_t app)
{
	int lc = lzma[0] % 9, lp = lzma[0] / 9 % 5;
	bool ok = lzma[0] < 9 * 5 * 5 && lc + lp <= 4 && Get32(lzma + 1) <= 0x10000
		&& Get32(lzma + 5) == app && !Get32(lzma + 9);
	return ok ? LSW3_OK : LSW3_ERR_HEADER;
}

static int FlushPage(void)
{
	int ret = LSW3_OK;
	if(g_written == 0)
	{
		ret = CheckHeader(g_page, g_total);
		for(uint32_t offset = 0; offset < g_total && !ret; offset += SECTOR)
			if(rda5981_erase_flash(STAGE_START + offset, SECTOR))
				ret = LSW3_ERR_FLASH;
	}
	if(!ret)
	{
		memset(g_page + g_used, 0xFF, PAGE - g_used);
		ret = LSW3_WritePage(STAGE_START + g_written, g_page);
	}
	g_written += g_used;
	g_used = 0;
	if(ret)
		g_active = false;
	return ret;
}

int LSW3_OTA_Begin(uint32_t total)
{
	g_active = false;
	if(!g_supported)
		return LSW3_ERR_LAYOUT;
	if(total <= HEADER_LEN + LZMA_HEADER_LEN || total > STAGE_MAX)
		return LSW3_ERR_SIZE;
	g_total = total;
	g_written = g_used = 0;
	g_active = true;
	return LSW3_OK;
}

int LSW3_OTA_Write(const uint8_t* data, uint32_t len)
{
	if(!g_active)
		return LSW3_ERR_STATE;
	if(len > g_total - g_written - g_used)
	{
		g_active = false;
		return LSW3_ERR_SIZE;
	}
	while(len)
	{
		uint32_t n = PAGE - g_used < len ? PAGE - g_used : len;
		memcpy(g_page + g_used, data, n);
		g_used += n;
		data += n;
		len -= n;
		if(g_used == PAGE)
		{
			int ret = FlushPage();
			if(ret)
				return ret;
		}
	}
	return LSW3_OK;
}

void LSW3_OTA_Cancel(void) { g_active = false; }

static bool IsBootConfig(const uint8_t* config)
{
	return Get32(config) == BOOT_CONFIG_MAGIC && Get32(config + 4) == LSW3_Crc(0, config + 8, BOOT_CONFIG_LEN - 8);
}

static void AskForInstall(uint8_t* config)
{
	Put32(config + 12, OTA_READY);
	Put32(config + 20, STAGE_START);
}

static void AskToWait(uint8_t* config) { config[BOOT_MARKER] = WAIT_FOR_APP; }
static void AskToStart(uint8_t* config) { config[BOOT_MARKER] = 0; }

static int ChangeBootConfig(void (*change)(uint8_t* config))
{
	int ret = LSW3_ERR_BOOT_CONFIG;
	uint8_t* sector = (uint8_t*)malloc(SECTOR);
	if(!sector)
		return LSW3_ERR_FLASH;
	if(rda5981_read_flash(BOOT_CONFIG, (char*)sector, SECTOR))
		ret = LSW3_ERR_FLASH;
	else if(IsBootConfig(sector))
	{
		change(sector);
		Put32(sector + 4, LSW3_Crc(0, sector + 8, BOOT_CONFIG_LEN - 8));
		for(int attempt = 0; attempt < 3; attempt++)
		{
			ret = rda5981_erase_flash(BOOT_CONFIG, SECTOR) ? LSW3_ERR_FLASH : LSW3_OK;
			for(uint32_t offset = 0; offset < SECTOR && !ret; offset += PAGE)
				ret = LSW3_WritePage(BOOT_CONFIG + offset, sector + offset);
			if(!ret)
				break;
		}
	}
	free(sector);
	return ret;
}

int LSW3_BootWaits(bool* waits)
{
	uint8_t config[BOOT_CONFIG_LEN] __attribute__((aligned(4)));
	if(!g_supported)
		return LSW3_ERR_LAYOUT;
	if(rda5981_read_flash(BOOT_CONFIG, (char*)config, sizeof(config)))
		return LSW3_ERR_FLASH;
	*waits = config[BOOT_MARKER] == WAIT_FOR_APP;
	return IsBootConfig(config) ? LSW3_OK : LSW3_ERR_BOOT_CONFIG;
}

int LSW3_SetBootWaits(bool waits)
{
	bool now;
	const int ret = LSW3_BootWaits(&now);
	if(ret || now == waits)
		return ret;
	return ChangeBootConfig(waits ? AskToWait : AskToStart);
}

bool LSW3_OTA_IsActive(void) { return g_active; }

// Reads everything back from flash
static int CheckStored(void)
{
	uint32_t crc = 0, expected = 0, app = 0;
	for(uint32_t offset = 0; offset < g_total; offset += PAGE)
	{
		uint32_t len = g_total - offset < PAGE ? g_total - offset : PAGE;
		if(rda5981_read_flash(STAGE_START + offset, (char*)g_check, PAGE))
			return LSW3_ERR_FLASH;
		if(offset == 0)
		{
			int ret = CheckHeader(g_check, g_total);
			if(ret)
				return ret;
			expected = Get32(g_check + 20);
			app = Get32(g_check + 28);
			crc = LSW3_Crc(crc, g_check + 24, PAGE - 24);
			continue;
		}
		if(offset == HEADER_LEN && CheckLzma(g_check, app))
			return LSW3_ERR_HEADER;
		crc = LSW3_Crc(crc, g_check, len);
	}
	return crc == expected ? LSW3_OK : LSW3_ERR_CHECKSUM;
}

int LSW3_OTA_Finish(void)
{
	if(!g_active)
		return LSW3_ERR_STATE;
	if(g_written + g_used != g_total)
	{
		g_active = false;
		return LSW3_ERR_SIZE;
	}
	if(g_used)
	{
		int ret = FlushPage();
		if(ret)
			return ret;
	}
	const int ret = CheckStored();
	const int result = ret ? ret : ChangeBootConfig(AskForInstall);
	g_active = false;
	return result;
}

const char* LSW3_ErrorText(int code)
{
	switch(code)
	{
		case LSW3_OK: return "ok";
		case LSW3_ERR_LAYOUT: return "this module does not have the expected 2 MB layout, updates are disabled";
		case LSW3_ERR_SIZE: return "file size is wrong";
		case LSW3_ERR_HEADER: return "not an LSW-3 web update file";
		case LSW3_ERR_CHECKSUM: return "file is damaged";
		case LSW3_ERR_FLASH: return "flash error";
		case LSW3_ERR_BOOT_CONFIG: return "bootloader settings are not readable";
		default: return "update is not running";
	}
}
