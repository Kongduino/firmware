#include "configuration.h"
#include "mesh/HardwareRNG.h"
#include <Arduino.h>
#include <cstring>
#include <sysctl.h>

// Kendryte K210 platform hooks. Skeleton: enough to build and boot, most of
// them stubs for now.

void setBluetoothEnable(bool enable) {}

void playStartMelody() {}

void updateBatteryLevel(uint8_t level) {}

// TODO: derive from the SPI flash's unique ID (no documented K210 chip ID).
// Until then every Amigo gets the same address.
void getMacAddr(uint8_t *dmac)
{
    static const uint8_t fixed[6] = {0x02, 0x4b, 0x32, 0x31, 0x30, 0x01}; // locally administered
    memcpy(dmac, fixed, sizeof(fixed));
}

bool getBluetoothAddr(uint8_t *addr)
{
    return false;
}

bool getDeviceId(uint8_t *deviceId)
{
    return false;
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

// littlefs reports corruption here (LFS_NO_ASSERT). The file system is in
// RAM for now, so a restart starts it afresh.
extern "C" void lfs_assert(const char *reason)
{
    LOG_ERROR("LittleFS corruption detected: %s", reason);
    k210Reboot();
}

void k210Setup()
{
    uint32_t seed = 0;
    HardwareRNG::fill(reinterpret_cast<uint8_t *>(&seed), sizeof(seed));
    randomSeed(seed ^ (uint32_t)micros());
}
