// The logger's second flash chip, a BoyaMicro 25Q64. Read only: there is no code here that could change it, because
// nobody knows yet what the stock firmware keeps there.
//
//   /spiflash            its id
//   /spiflash?from=0&count=65536    the contents, at most 64 KB at a time

#include "src/new_common.h"
#include "src/httpserver/new_http.h"
#include "gpio_api.h"
#include "spi_api.h"
#include "lsw3.h"

#define CLOCK_PIN	GPIO_PIN4
#define SELECT_PIN	GPIO_PIN5
#define INPUT_PIN	GPIO_PIN7
#define OUTPUT_PIN	GPIO_PIN12
#define CLOCK_HZ	10000000

#define READ_ID		0x9F
#define READ_DATA	0x03

#define CHIP_SIZE	(8 * 1024 * 1024)
#define MOST_AT_ONCE (64 * 1024)

static spi_t g_spi;
static gpio_t g_select;
static SemaphoreHandle_t g_mutex;

static void Command(byte command, const byte* address, byte* data, int count)
{
	gpio_write(&g_select, 0);
	spi_master_write(&g_spi, command);
	for(int i = 0; address && i < 3; i++)
		spi_master_write(&g_spi, address[i]);
	for(int i = 0; i < count; i++)
		data[i] = (byte)spi_master_write(&g_spi, 0xFF);
	gpio_write(&g_select, 1);
}

static void Read(uint32_t from, byte* data, int count)
{
	const byte address[3] = { (byte)(from >> 16), (byte)(from >> 8), (byte)from };
	xSemaphoreTake(g_mutex, osWaitForever);
	Command(READ_DATA, address, data, count);
	xSemaphoreGive(g_mutex);
}

static int SendId(http_request_t* request)
{
	byte id[3];
	xSemaphoreTake(g_mutex, osWaitForever);
	Command(READ_ID, NULL, id, sizeof(id));
	xSemaphoreGive(g_mutex);
	http_setup(request, httpMimeTypeJson);
	hprintf255(request, "{\"id\":\"%02x%02x%02x\"}", id[0], id[1], id[2]);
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
		Read(from, data, part);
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
