#pragma once

#include <stddef.h>
#include <stdint.h>

// The Amigo's 16 MiB SPI NOR flash (W25Q128-class, on the K210's SPI3 flash
// controller), driven in standard SPI mode. The firmware runs from RAM, so
// the flash can be written while it runs.

#define K210_FLASH_SECTOR_SIZE 4096 // erase granularity
#define K210_FLASH_PAGE_SIZE 256    // program granularity

bool k210FlashInit();
uint32_t k210FlashJedecId();
// 64-bit factory unique ID (command 0x4B). False if the chip returns none.
bool k210FlashUniqueId(uint8_t uid[8]);
bool k210FlashRead(uint32_t addr, void *buf, size_t len);
// Programs within one or more pages; the bytes must be erased first
bool k210FlashProgram(uint32_t addr, const void *buf, size_t len);
bool k210FlashEraseSector(uint32_t addr);
