// The logger's second flash chip, a BoyaMicro 25Q64. It was empty when the stock firmware had run for years, and the bootloader
// does not know it, so nothing on it can stop the logger from starting. drv_inverter_storage.cpp keeps the history on it.
//
//   /spiflash            its id
//   /spiflash?from=0&count=65536    the contents, at most 64 KB at a time

#include "src/new_common.h"
#include "src/httpserver/new_http.h"
#include "src/driver/drv_inverter_storage.h"
#include "gpio_api.h"
#include "spi_api.h"
#include "lsw3.h"

#define CLOCK_PIN	GPIO_PIN4
#define SELECT_PIN	GPIO_PIN5
#define INPUT_PIN	GPIO_PIN7
#define OUTPUT_PIN	GPIO_PIN12
#define CLOCK_HZ	10000000

#define READ_ID			0x9F
#define READ_STATUS		0x05
#define READ_DATA		0x03
#define WRITE_ENABLE	0x06
#define PROGRAM_PAGE	0x02
#define ERASE_SECTOR	0x20
#define ERASE_CHIP		0xC7

#define EXPECTED_ID		0x684017
#define CHIP_SIZE		(8 * 1024 * 1024)
#define PAGE_SIZE		256
#define SECTOR_SIZE		4096
#define MOST_AT_ONCE	(64 * 1024)
#define PROGRAM_TIME	20		// ms; the chip needs 3 at most

static spi_t g_spi;
static gpio_t g_select;
static SemaphoreHandle_t g_mutex;

// Needs the mutex. Sends the command, 3 bytes of address if there is one, then writes or reads.
static void Command(byte command, const uint32_t* address, const byte* out, byte* in, uint32_t count)
{
	gpio_write(&g_select, 0);
	spi_master_write(&g_spi, command);
	for(int shift = 16; address && shift >= 0; shift -= 8)
		spi_master_write(&g_spi, (byte)(*address >> shift));
	for(uint32_t i = 0; i < count; i++)
	{
		const byte got = (byte)spi_master_write(&g_spi, out ? out[i] : 0xFF);
		if(in)
			in[i] = got;
	}
	gpio_write(&g_select, 1);
}

static bool IsBusy(void)
{
	byte status;
	Command(READ_STATUS, NULL, NULL, &status, 1);
	return status & 1;
}

static uint32_t ReadId(void)
{
	byte id[3];
	Command(READ_ID, NULL, NULL, id, sizeof(id));
	return (uint32_t)id[0] << 16 | (uint32_t)id[1] << 8 | id[2];
}

static void Take(void) { xSemaphoreTake(g_mutex, osWaitForever); }
static void Give(void) { xSemaphoreGive(g_mutex); }

bool InverterFlash_IsThere(void)
{
	if(!g_mutex)	// somebody started the driver before the board was ready
		return false;
	Take();
	const bool there = ReadId() == EXPECTED_ID && !IsBusy();
	Give();
	return there;
}

bool InverterFlash_IsBusy(void)
{
	Take();
	const bool busy = IsBusy();
	Give();
	return busy;
}

void InverterFlash_Read(uint32_t address, void* data, uint32_t count)
{
	Take();
	Command(READ_DATA, &address, NULL, (byte*)data, count);
	Give();
}

bool InverterFlash_Program(uint32_t address, const void* data, uint32_t count)
{
	const byte* from = (const byte*)data;
	bool good = address < CHIP_SIZE && count <= CHIP_SIZE - address;
	Take();
	while(good && count)
	{
		// The chip starts over at the beginning of a page instead of going on to the next
		const uint32_t room = PAGE_SIZE - address % PAGE_SIZE, part = count < room ? count : room;
		Command(WRITE_ENABLE, NULL, NULL, NULL, 0);
		Command(PROGRAM_PAGE, &address, from, NULL, part);
		for(int waited = 0; (good = !IsBusy()) == false && waited < PROGRAM_TIME; waited++)
			rtos_delay_milliseconds(1);
		address += part;
		from += part;
		count -= part;
	}
	Give();
	return good;
}

void InverterFlash_EraseSector(uint32_t address)
{
	if(address >= CHIP_SIZE || address % SECTOR_SIZE)
		return;
	Take();
	Command(WRITE_ENABLE, NULL, NULL, NULL, 0);
	Command(ERASE_SECTOR, &address, NULL, NULL, 0);
	Give();
}

void InverterFlash_EraseAll(void)
{
	Take();
	Command(WRITE_ENABLE, NULL, NULL, NULL, 0);
	Command(ERASE_CHIP, NULL, NULL, NULL, 0);
	Give();
}

// For the web page: waits while a sector is being erased. False when the chip stays busy.
static bool ReadWhenReady(uint32_t from, byte* data, uint32_t count)
{
	for(int waited = 0; waited < 1000; waited += 10)
	{
		Take();
		const bool ready = !IsBusy();
		if(ready)
			Command(READ_DATA, &from, NULL, data, count);
		Give();
		if(ready)
			return true;
		rtos_delay_milliseconds(10);
	}
	return false;
}

static int SendId(http_request_t* request)
{
	Take();
	const uint32_t id = ReadId();
	Give();
	http_setup(request, httpMimeTypeJson);
	hprintf255(request, "{\"id\":\"%06x\"}", (unsigned)id);
	poststr(request, NULL);
	return 0;
}

static int Page(http_request_t* request)
{
	char text[16];
	if(!http_getArg(request->url, "count", text, sizeof(text)))
		return SendId(request);
	uint32_t count = strtoul(text, NULL, 0);
	uint32_t from = http_getArg(request->url, "from", text, sizeof(text)) ? strtoul(text, NULL, 0) : 0;
	if(count > MOST_AT_ONCE || from > CHIP_SIZE || count > CHIP_SIZE - from)
		count = 0;
	http_setup(request, httpMimeTypeBinary);
	byte data[512];
	while(count)
	{
		const int part = count < sizeof(data) ? count : sizeof(data);
		if(!ReadWhenReady(from, data, part))
			break;
		postany(request, (const char*)data, part);
		from += part;
		count -= part;
	}
	poststr(request, NULL);
	return 0;
}

void LSW3_SpiFlash_Init(void)
{
	gpio_init_out_ex(&g_select, SELECT_PIN, 1);
	spi_init(&g_spi, OUTPUT_PIN, INPUT_PIN, CLOCK_PIN, NC);
	spi_format(&g_spi, 8, 0, 0);
	spi_frequency(&g_spi, CLOCK_HZ);
	g_mutex = xSemaphoreCreateMutex();
	HTTP_RegisterCallback("/spiflash", HTTP_GET, Page, 1);
}
