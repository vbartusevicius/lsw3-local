// Flash as the RDA5981 SDK presents it: addresses are masked with (configured size - 1), 1 MB until changed.
#include <string.h>
#include "wland_flash.h"

unsigned char *sim_flash;
int sim_chip, sim_ops, sim_fail_at, sim_cut_at, sim_bad;
static unsigned int size;

void sim_reset(unsigned char *flash, int chip, int fail_at, int cut_at)
{
	sim_flash = flash;
	sim_chip = chip;
	sim_ops = sim_bad = 0;
	sim_fail_at = fail_at;
	sim_cut_at = cut_at;
	size = 0x100000;
}

static int step(void)
{
	sim_ops++;
	if(sim_cut_at && sim_ops > sim_cut_at)
		return 2;
	return sim_fail_at && sim_ops == sim_fail_at;
}

static int locate(unsigned int addr, unsigned int len)
{
	unsigned int offset = addr & (size - 1);
	if(offset < 0x1000)
		return -1;
	offset &= sim_chip - 1;
	return offset + len <= (unsigned)sim_chip ? (int)offset : -1;
}

int rda5981_set_flash_size(const unsigned int s)
{
	if(s != 0x100000 && s != 0x200000 && s != 0x400000)
		return -1;
	size = s;
	return 0;
}

int rda5981_erase_flash(unsigned int addr, unsigned int len)
{
	int offset = locate(addr, len);
	if(offset < 0)
		return -1;
	if(offset < 0x4000 || offset % 0x1000 || len % 0x1000)
		sim_bad++;
	int s = step();
	if(s != 2)
		memset(sim_flash + offset, 0xFF, s ? len / 2 : len);
	return s;
}

int rda5981_write_flash(unsigned int addr, char *buf, unsigned int len)
{
	int offset = locate(addr, len);
	if(offset < 0)
		return -1;
	if(offset < 0x4000 || offset % 0x100 || len % 0x100)
		sim_bad++;
	int s = step();
	for(unsigned int i = 0; s != 2 && i < (s ? len / 2 : len); i++)
		sim_flash[offset + i] &= buf[i];
	return 0;
}

int rda5981_read_flash(unsigned int addr, char *buf, unsigned int len)
{
	int offset = locate(addr, len);
	if(offset < 0)
		return -1;
	memcpy(buf, sim_flash + offset, len);
	return 0;
}
