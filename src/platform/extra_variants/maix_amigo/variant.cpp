#include "configuration.h"

#if defined(BOARD_SIPEED_MAIX_AMIGO) && HAS_TOUCHSCREEN

#include "AmigoLCD.h"
#include "input/TouchScreenImpl1.h"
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

void lateInitVariant()
{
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
