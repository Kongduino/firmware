#include "configuration.h"
#include "k210_flash.h"
#include "main.h"
#include "mesh/HardwareRNG.h"
#include <Arduino.h>
#include <cstring>
#include <sysctl.h>

// Kendryte K210 platform hooks. Skeleton: enough to build and boot, most of
// them stubs for now.

void setBluetoothEnable(bool enable) {}

void playStartMelody() {}

void updateBatteryLevel(uint8_t level) {}

// The K210 has no documented chip ID: use the SPI flash's 64-bit unique ID,
// its last 6 bytes for the MAC address
void getMacAddr(uint8_t *dmac)
{
    uint8_t uid[8];
    if (k210FlashUniqueId(uid)) {
        memcpy(dmac, &uid[2], 6);
    } else {
        // No unique ID: a fixed, locally administered address
        static const uint8_t fixed[6] = {0x02, 0x4b, 0x32, 0x31, 0x30, 0x01};
        memcpy(dmac, fixed, sizeof(fixed));
    }
}

bool getBluetoothAddr(uint8_t *addr)
{
    return false;
}

bool getDeviceId(uint8_t *deviceId)
{
    // The flash's 64-bit unique ID in bytes 0-7 (the rest stay zero)
    return k210FlashUniqueId(deviceId);
}

void enterDfuMode()
{
    // kflash enters the K210's ROM bootloader through the serial port's
    // DTR/RTS lines, so there is nothing to do from the firmware.
}

// TODO: no timed deep sleep on the K210 yet
void cpuDeepSleep(uint32_t msecToWake) {}

void k210Reboot()
{
    Serial.flush();
    sysctl_reset(SYSCTL_RESET_SOC);
}

void preFSBegin() {}

// littlefs reports corruption here (LFS_NO_ASSERT): reformat the file system
// (settings go back to defaults) and restart
extern "C" void lfs_assert(const char *reason)
{
    LOG_ERROR("LittleFS corruption detected: %s, reformatting", reason);
    k210FormatFS();
    k210Reboot();
}

void k210Setup()
{
    uint32_t seed = 0;
    HardwareRNG::fill(reinterpret_cast<uint8_t *>(&seed), sizeof(seed));
    randomSeed(seed ^ (uint32_t)micros());
}

// The toolchain's prebuilt newlib fills struct mallinfo with 32-bit fields,
// while its malloc.h declares them size_t: read the library's layout
struct K210Mallinfo {
    uint32_t arena, ordblks, smblks, hblks, hblkhd, usmblks, fsmblks, uordblks, fordblks, keepcost;
};
extern "C" K210Mallinfo mallinfo(void);

// Heap limits, from the SDK's linker script and syscalls.c (the current break)
extern "C" char _heap_start[], _heap_end[], *_heap_cur;

// Free space in the malloc arena, plus the space the break hasn't reached yet
uint32_t k210FreeHeap()
{
    return mallinfo().fordblks + (uint32_t)(_heap_end - _heap_cur);
}

uint32_t k210HeapSize()
{
    return (uint32_t)(_heap_end - _heap_start);
}
