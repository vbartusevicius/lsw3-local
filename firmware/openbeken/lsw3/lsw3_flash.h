#ifndef LSW3_FLASH_H
#define LSW3_FLASH_H

// What the parts that write flash share. All addresses are as the processor sees them.

#include <stdbool.h>
#include <stdint.h>

#define SECTOR				0x1000
#define PAGE				0x100

#define RESCUE_RECORD		0x1817F000	// the last sector of the staging area, which update files leave alone

// CRC-32 polynomial, start value 0, no final inversion
uint32_t LSW3_Crc(uint32_t crc, const uint8_t* data, uint32_t len);
// Writes PAGE bytes to erased flash and reads them back
int LSW3_WritePage(uint32_t addr, uint8_t* page);
// The bootloader waits for an app over USB at its next start. Changes its settings only if they differ.
int LSW3_BootWaits(bool* waits);
int LSW3_SetBootWaits(bool waits);
// An update is being stored or about to be requested
bool LSW3_OTA_IsActive(void);

#endif
