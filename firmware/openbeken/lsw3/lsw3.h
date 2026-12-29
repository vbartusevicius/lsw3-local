#ifndef LSW3_H
#define LSW3_H

#include <stdint.h>

enum
{
	LSW3_OK = 0,
	LSW3_ERR_LAYOUT = -1,
	LSW3_ERR_SIZE = -2,
	LSW3_ERR_HEADER = -3,
	LSW3_ERR_CHECKSUM = -4,
	LSW3_ERR_FLASH = -5,
	LSW3_ERR_BOOT_CONFIG = -6,
	LSW3_ERR_STATE = -7,
};

int LSW3_Flash_Init(void);
int LSW3_OTA_Begin(uint32_t total);
int LSW3_OTA_Write(const uint8_t* data, uint32_t len);
int LSW3_OTA_Finish(void);
void LSW3_OTA_Cancel(void);
const char* LSW3_ErrorText(int code);

void LSW3_SpiFlash_Init(void);

#endif
