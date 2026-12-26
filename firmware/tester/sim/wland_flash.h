int rda5981_set_flash_size(const unsigned int size);
int rda5981_erase_flash(unsigned int addr, unsigned int len);
int rda5981_write_flash(unsigned int addr, char *buf, unsigned int len);
int rda5981_read_flash(unsigned int addr, char *buf, unsigned int len);
extern unsigned char *sim_flash;
#define LSW3_MAPPED(addr) (sim_flash + ((addr) & 0x1FFFFF))
