#include "configuration.h"

#if defined(BOARD_SIPEED_MAIX_AMIGO) && HAS_TOUCHSCREEN

#include "AmigoLCD.h"
#include "QrScanner.h"
#include "concurrency/OSThread.h"
#include "graphics/Screen.h"
#include "input/TouchScreenImpl1.h"
#include "main.h"
#include <Wire.h>

// FT6X36 capacitive touch controller (FocalTech, chip 0x36), on the main I2C
// bus with the AXP173. The driver is the one of the Maix_Amigo repository.

#define FT6X36_ADDR 0x38
#define FT6X36_REG_DEV_MODE 0x00
#define FT6X36_REG_TD_STATUS 0x02
#define FT6X36_REG_TH_GROUP 0x80
#define FT6X36_EVENT_DOWN 0
#define FT6X36_THRESHOLD 12 // lower is more sensitive; MaixPy's value

// Raw coordinates are the panel's: portrait, 320 x 480
#define FT6X36_PANEL_WIDTH 320
#define FT6X36_PANEL_HEIGHT 480

#define FT6X36_STALE_MS 200 // how long a touch may start with the stale frame

static bool touching;          // a touch is in progress
static bool skipStale;         // still receiving the stale frame
static uint32_t touchStartMs;  // when the touch in progress started
static uint16_t lastCol = 0xFFFF, lastRow = 0xFFFF; // last point reported

static bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len)
{
    Wire.beginTransmission((uint8_t)FT6X36_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)FT6X36_ADDR, len) != len)
        return false;
    for (uint8_t i = 0; i < len; i++)
        buf[i] = Wire.read();
    return true;
}

static bool writeReg(uint8_t reg, uint8_t value)
{
    Wire.beginTransmission((uint8_t)FT6X36_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

bool readTouch(int16_t *x, int16_t *y)
{
    // TD_STATUS followed by both 6-byte point records: read the whole frame,
    // as the Maix_Amigo driver does (reading only the first point leaves the
    // chip reporting the same, stale point)
    uint8_t buf[1 + 6 * 2];
    if (!readRegs(FT6X36_REG_TD_STATUS, buf, sizeof(buf)))
        return false;
    uint8_t n = buf[0] & 0x0F;
    if (n == 0 || n > 2) {
        touching = false;
        return false;
    }

    uint16_t col = ((buf[1] & 0x0F) << 8) | buf[2];
    uint16_t row = ((buf[3] & 0x0F) << 8) | buf[4];

    // At the start of a touch, the chip can report the previous touch's last
    // point (flagged as contact) for up to ~100 ms before the real one. Only
    // that point is held back, and only briefly: a quick tap polled after its
    // "down" event is otherwise contact at a point that doesn't move.
    if (!touching) {
        touching = true;
        touchStartMs = millis();
        skipStale = (buf[1] >> 6) != FT6X36_EVENT_DOWN;
    }
    if (skipStale) {
        if (col == lastCol && row == lastRow && millis() - touchStartMs < FT6X36_STALE_MS)
            return false;
        skipStale = false;
    }
    if (col >= FT6X36_PANEL_WIDTH || row >= FT6X36_PANEL_HEIGHT)
        return false;
    // Landscape, as the display: camera on the left when upright
    if (AmigoLCD::isUpright()) {
        *x = row;
        *y = FT6X36_PANEL_WIDTH - 1 - col;
    } else {
        *x = FT6X36_PANEL_HEIGHT - 1 - row;
        *y = col;
    }
    lastCol = col;
    lastRow = row;
    LOG_INPUT("FT6X36 %u point(s), event %u, raw (%u, %u) -> (%d, %d)", n, buf[1] >> 6, col, row, *x, *y);
    return true;
}

// MSA301 accelerometer (MEMSensing), on the same bus: turns the UI by 180
// degrees when the Amigo is held the other way round. Registers as in
// Adafruit's driver (MaixPy's msa301.py).

#define MSA301_ADDR 0x26
#define MSA301_REG_PARTID 0x01
#define MSA301_REG_OUT_X_L 0x02
#define MSA301_REG_RESRANGE 0x0F
#define MSA301_REG_ODR 0x10
#define MSA301_REG_POWERMODE 0x11
#define MSA301_PARTID 0x13
#define MSA301_ODR_62_5_HZ 0x06 // all axes enabled (bits 7..5 clear)
#define MSA301_ONE_G 4096       // 14-bit, +-2 g

#define ORIENTATION_POLL_MS 500
#define ORIENTATION_THRESHOLD (MSA301_ONE_G / 2) // half of gravity along the screen's vertical
#define ORIENTATION_READINGS 2                   // in a row, before turning

class OrientationThread : public concurrency::OSThread
{
  public:
    OrientationThread() : OSThread("Orientation") {}

  protected:
    int32_t runOnce() override
    {
        uint8_t buf[6];
        if (!readMsaRegs(MSA301_REG_OUT_X_L, buf, sizeof(buf)))
            return ORIENTATION_POLL_MS;
        // 14-bit values, left-aligned in little-endian 16-bit words. The Y axis
        // runs along the screen's short side: positive when the Amigo is held
        // the normal way (camera on the left), negative upside down. X is the
        // portrait positions, which keep the orientation, as does lying flat.
        int16_t y = (int16_t)(buf[2] | (buf[3] << 8)) >> 2;
        int8_t side = y > ORIENTATION_THRESHOLD ? 1 : y < -ORIENTATION_THRESHOLD ? -1 : 0;
        if (side == 0 || side != lastSide) {
            lastSide = side;
            count = 0;
            return ORIENTATION_POLL_MS;
        }
        if (count < ORIENTATION_READINGS)
            count++;
        bool turn = side < 0;
        if (count == ORIENTATION_READINGS && turn != turned) {
            turned = turn;
            LOG_INFO("Held %s, turn the screen", turn ? "upside down" : "the normal way");
            AmigoLCD::setTurned(turn);
            if (screen)
                screen->forceDisplay(true);
        }
        return ORIENTATION_POLL_MS;
    }

  private:
    int8_t lastSide = 0; // side of the last reading: 1 normal, -1 upside down, 0 neither
    uint8_t count = 0;   // readings in a row on that side
    bool turned = false;

    static bool readMsaRegs(uint8_t reg, uint8_t *buf, uint8_t len)
    {
        Wire.beginTransmission((uint8_t)MSA301_ADDR);
        Wire.write(reg);
        if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)MSA301_ADDR, len) != len)
            return false;
        for (uint8_t i = 0; i < len; i++)
            buf[i] = Wire.read();
        return true;
    }
};

static bool msaWrite(uint8_t reg, uint8_t value)
{
    Wire.beginTransmission((uint8_t)MSA301_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

static void initOrientation()
{
    Wire.beginTransmission((uint8_t)MSA301_ADDR);
    Wire.write(MSA301_REG_PARTID);
    uint8_t id = 0;
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)MSA301_ADDR, (uint8_t)1) == 1)
        id = Wire.read();
    if (id != MSA301_PARTID) {
        LOG_WARN("MSA301 accelerometer not found (part ID 0x%02x)", id);
        return;
    }
    msaWrite(MSA301_REG_RESRANGE, 0x00);        // +-2 g, 14-bit
    msaWrite(MSA301_REG_ODR, MSA301_ODR_62_5_HZ);
    msaWrite(MSA301_REG_POWERMODE, 0x00);       // normal mode (it starts suspended)
    new OrientationThread();
}

void lateInitVariant()
{
    initOrientation();
    qrScanner = new QrScanner();

    // Wire is already begun by the I2C scan
    if (!writeReg(FT6X36_REG_DEV_MODE, 0)) { // normal operating mode
        LOG_ERROR("FT6X36 touch controller not found");
        return;
    }
    writeReg(FT6X36_REG_TH_GROUP, FT6X36_THRESHOLD);
    touchScreenImpl1 = new TouchScreenImpl1(TFT_WIDTH, TFT_HEIGHT, readTouch);
    touchScreenImpl1->init();
}

#endif
