/*
 * LittleFS for the K210, through the STM32WL port's LittleFS front end
 * (src/platform/stm32wl/STM32_LittleFS*). Only the block device lives here:
 * a region of the SPI NOR flash.
 *
 * Flash layout (16 MiB):
 *   0x000000  firmware (loaded into RAM at boot)
 *   0x400000  this file system, 2 MiB
 *   0xD00000  MaixPy's SPIFFS, left alone so a MaixPy backup stays restorable
 */

#include "platform/stm32wl/LittleFS.h"
#include "k210_flash.h"

#define LFS_UNUSED(p) (void)((p))

#define LFS_FLASH_BASE 0x400000
#define LFS_FLASH_SIZE 0x200000
#define LFS_BLOCK_SIZE K210_FLASH_SECTOR_SIZE
#define LFS_BLOCK_COUNT (LFS_FLASH_SIZE / LFS_BLOCK_SIZE)

static_assert(LFS_FLASH_BASE + LFS_FLASH_SIZE <= 0xD00000, "the file system must stay clear of MaixPy's SPIFFS");

// Flash address of a block offset; 0 (the firmware) for anything outside the
// file system, which the callers refuse
static uint32_t flashAddr(lfs_block_t block, lfs_off_t off, lfs_size_t size)
{
    if (block >= LFS_BLOCK_COUNT || off + size > LFS_BLOCK_SIZE)
        return 0;
    return LFS_FLASH_BASE + block * LFS_BLOCK_SIZE + off;
}

static int _k210_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer, lfs_size_t size)
{
    LFS_UNUSED(c);
    uint32_t addr = flashAddr(block, off, size);
    if (!addr)
        return LFS_ERR_IO;
    return k210FlashRead(addr, buffer, size) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int _k210_prog(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer, lfs_size_t size)
{
    LFS_UNUSED(c);
    uint32_t addr = flashAddr(block, off, size);
    if (!addr)
        return LFS_ERR_IO;
    return k210FlashProgram(addr, buffer, size) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int _k210_erase(const struct lfs_config *c, lfs_block_t block)
{
    LFS_UNUSED(c);
    uint32_t addr = flashAddr(block, 0, LFS_BLOCK_SIZE);
    if (!addr)
        return LFS_ERR_IO;
    return k210FlashEraseSector(addr) ? LFS_ERR_OK : LFS_ERR_IO;
}

// Writes go straight to the flash
static int _k210_sync(const struct lfs_config *c)
{
    LFS_UNUSED(c);
    return LFS_ERR_OK;
}

static struct lfs_config _InternalFSConfig = {
    .context = NULL,

    .read = _k210_read,
    .prog = _k210_prog,
    .erase = _k210_erase,
    .sync = _k210_sync,

    .read_size = K210_FLASH_PAGE_SIZE,
    .prog_size = K210_FLASH_PAGE_SIZE,
    .block_size = LFS_BLOCK_SIZE,
    .block_count = LFS_BLOCK_COUNT,
    .lookahead = 128,

    .read_buffer = NULL,
    .prog_buffer = NULL,
    .lookahead_buffer = NULL,
    .file_buffer = NULL,
};

LittleFS InternalFS;

// Formats the file system without going through InternalFS, which may be in
// the middle of an operation (see lfs_assert)
void k210FormatFS()
{
    lfs_t fs;
    lfs_format(&fs, &_InternalFSConfig);
}

LittleFS::LittleFS(void) : STM32_LittleFS(&_InternalFSConfig) {}

bool LittleFS::begin(void)
{
    if (!k210FlashInit())
        return false;
    // Failed to mount (first boot, or corrupted): format and mount again.
    // littlefs erases each block before it writes it, so no full erase first.
    if (!STM32_LittleFS::begin()) {
        this->format();
        if (!STM32_LittleFS::begin())
            return false;
    }
    return true;
}
