#include "k210_flash.h"
#include <Arduino.h>
#include <encoding.h>
#include <string.h>
#include <sysctl.h>
// Explicit path: on a case-insensitive file system "spi.h" finds Arduino's SPI.h
#include "kendryte-standalone-sdk/lib/drivers/include/spi.h"

// SPI3 and chip select 0, at 25 MHz in standard (single-line) mode, as
// MaixPy's flash driver uses them

#define FLASH_SPI SPI_DEVICE_3
#define FLASH_CS SPI_CHIP_SELECT_0
#define FLASH_CLOCK 25000000

#define CMD_WRITE_ENABLE 0x06
#define CMD_READ_STATUS1 0x05
#define CMD_READ_DATA 0x03
#define CMD_PAGE_PROGRAM 0x02
#define CMD_SECTOR_ERASE 0x20
#define CMD_JEDEC_ID 0x9F
#define CMD_UNIQUE_ID 0x4B
#define STATUS_BUSY 0x01

#define READ_CHUNK 256
#define ERASE_TIMEOUT_MS 1000 // a 4 KiB sector erase takes up to 400 ms
#define PROGRAM_TIMEOUT_MS 10 // a page program takes up to 3 ms

static bool initialized = false;

// The SDK feeds the SPI FIFO from the CPU. An interrupt in the middle of a
// command could let the FIFO run dry and end the command early, so each
// transfer runs with interrupts masked (a page program is about 100 us).
class IrqMask
{
  public:
    IrqMask() : saved(read_csr(mstatus)) { clear_csr(mstatus, MSTATUS_MIE); }
    ~IrqMask()
    {
        if (saved & MSTATUS_MIE)
            set_csr(mstatus, MSTATUS_MIE);
    }

  private:
    uint64_t saved;
};

static void spiSetup()
{
    spi_init(FLASH_SPI, SPI_WORK_MODE_0, SPI_FF_STANDARD, 8, 0);
}

static void send(const uint8_t *cmd, size_t cmdLen, const uint8_t *data, size_t dataLen)
{
    IrqMask mask;
    spiSetup();
    spi_send_data_standard(FLASH_SPI, FLASH_CS, cmd, cmdLen, data, dataLen);
}

static void receive(const uint8_t *cmd, size_t cmdLen, uint8_t *data, size_t dataLen)
{
    IrqMask mask;
    spiSetup();
    spi_receive_data_standard(FLASH_SPI, FLASH_CS, cmd, cmdLen, data, dataLen);
}

static uint8_t readStatus()
{
    uint8_t cmd = CMD_READ_STATUS1, status = 0;
    receive(&cmd, 1, &status, 1);
    return status;
}

static bool waitReady(uint32_t timeoutMs)
{
    uint32_t start = millis();
    while (readStatus() & STATUS_BUSY) {
        if (millis() - start > timeoutMs)
            return false;
    }
    return true;
}

static void writeEnable()
{
    uint8_t cmd = CMD_WRITE_ENABLE;
    send(&cmd, 1, nullptr, 0);
}

static void addressCommand(uint8_t *cmd, uint8_t op, uint32_t addr)
{
    cmd[0] = op;
    cmd[1] = addr >> 16;
    cmd[2] = addr >> 8;
    cmd[3] = addr;
}

bool k210FlashInit()
{
    if (initialized)
        return true;
    spiSetup();
    spi_set_clk_rate(FLASH_SPI, FLASH_CLOCK);
    uint32_t id = k210FlashJedecId();
    // No chip, or nothing answering: all ones or all zeros
    initialized = id != 0 && id != 0xFFFFFF;
    return initialized;
}

uint32_t k210FlashJedecId()
{
    uint8_t cmd = CMD_JEDEC_ID, id[3] = {0};
    receive(&cmd, 1, id, sizeof(id));
    return ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];
}

bool k210FlashUniqueId(uint8_t uid[8])
{
    if (!k210FlashInit())
        return false;
    uint8_t cmd[5] = {CMD_UNIQUE_ID, 0, 0, 0, 0}; // 4 dummy bytes
    receive(cmd, sizeof(cmd), uid, 8);
    bool allOnes = true, allZeros = true;
    for (int i = 0; i < 8; i++) {
        allOnes &= uid[i] == 0xFF;
        allZeros &= uid[i] == 0x00;
    }
    return !allOnes && !allZeros;
}

bool k210FlashRead(uint32_t addr, void *buf, size_t len)
{
    if (!k210FlashInit())
        return false;
    uint8_t *dst = (uint8_t *)buf;
    while (len) {
        size_t n = len < READ_CHUNK ? len : READ_CHUNK;
        uint8_t cmd[4];
        addressCommand(cmd, CMD_READ_DATA, addr);
        receive(cmd, sizeof(cmd), dst, n);
        addr += n;
        dst += n;
        len -= n;
    }
    return true;
}

bool k210FlashProgram(uint32_t addr, const void *buf, size_t len)
{
    if (!k210FlashInit())
        return false;
    const uint8_t *src = (const uint8_t *)buf;
    while (len) {
        // A page program wraps within its page: never cross a page boundary
        size_t room = K210_FLASH_PAGE_SIZE - (addr % K210_FLASH_PAGE_SIZE);
        size_t n = len < room ? len : room;
        uint8_t cmd[4];
        addressCommand(cmd, CMD_PAGE_PROGRAM, addr);
        writeEnable();
        send(cmd, sizeof(cmd), src, n);
        if (!waitReady(PROGRAM_TIMEOUT_MS))
            return false;
        addr += n;
        src += n;
        len -= n;
    }
    return true;
}

bool k210FlashEraseSector(uint32_t addr)
{
    if (!k210FlashInit())
        return false;
    uint8_t cmd[4];
    addressCommand(cmd, CMD_SECTOR_ERASE, addr & ~(uint32_t)(K210_FLASH_SECTOR_SIZE - 1));
    writeEnable();
    send(cmd, sizeof(cmd), nullptr, 0);
    return waitReady(ERASE_TIMEOUT_MS);
}
