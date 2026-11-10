/*
 * LittleFS for the K210, through the STM32WL port's LittleFS front end
 * (src/platform/stm32wl/STM32_LittleFS*). Only the block device lives here.
 *
 * SKELETON: the blocks are kept in RAM, so settings don't survive a reset.
 * TODO: SPI NOR flash driver, then read/prog/erase on a flash region
 * clear of the firmware and of MaixPy's file system (0xD00000-0x1000000).
 */

#include "platform/stm32wl/LittleFS.h"
#include <string.h>

#define LFS_UNUSED(p) (void)((p))

#define LFS_BLOCK_SIZE 4096 // the NOR flash's erase sector
#define LFS_BLOCK_COUNT 64  // 256 KiB

static uint8_t _ram_blocks[LFS_BLOCK_COUNT][LFS_BLOCK_SIZE];

static int _k210_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer, lfs_size_t size)
{
    LFS_UNUSED(c);
    memcpy(buffer, &_ram_blocks[block][off], size);
    return LFS_ERR_OK;
}

static int _k210_prog(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer, lfs_size_t size)
{
    LFS_UNUSED(c);
    // NOR flash semantics: programming can only clear bits
    const uint8_t *src = (const uint8_t *)buffer;
    for (lfs_size_t i = 0; i < size; i++)
        _ram_blocks[block][off + i] &= src[i];
    return LFS_ERR_OK;
}

static int _k210_erase(const struct lfs_config *c, lfs_block_t block)
{
    LFS_UNUSED(c);
    memset(_ram_blocks[block], 0xFF, LFS_BLOCK_SIZE);
    return LFS_ERR_OK;
}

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

    .read_size = 256,
    .prog_size = 256,
    .block_size = LFS_BLOCK_SIZE,
    .block_count = LFS_BLOCK_COUNT,
    .lookahead = 128,

    .read_buffer = NULL,
    .prog_buffer = NULL,
    .lookahead_buffer = NULL,
    .file_buffer = NULL,
};

LittleFS InternalFS;

LittleFS::LittleFS(void) : STM32_LittleFS(&_InternalFSConfig) {}

bool LittleFS::begin(void)
{
    // failed to mount: erase, format and mount again
    if (!STM32_LittleFS::begin()) {
        for (lfs_block_t block = 0; block < _InternalFSConfig.block_count; block++)
            _k210_erase(&_InternalFSConfig, block);
        this->format();
        if (!STM32_LittleFS::begin())
            return false;
    }
    return true;
}
