#pragma once

#ifdef USE_AMIGO_CAMERA

#include <stdint.h>

/**
 * The Maix Amigo's rear camera (OmniVision OV7740) on the K210's DVP camera
 * interface, QVGA. The DVP writes each frame twice: RGB565 for the display,
 * and planar R, G and B for processing (the G plane serves as greyscale).
 *
 * The front camera (GC0328) shares the bus; the DVP's PWDN line picks one or
 * the other.
 */
class AmigoCamera
{
  public:
    static const uint16_t WIDTH = 320;
    static const uint16_t HEIGHT = 240;

    // Powers the camera up and sets it to QVGA YUV: false if it doesn't answer
    static bool begin();
    // Powers it down
    static void end();

    // Waits for the next whole frame
    static bool capture(uint32_t timeoutMs = 300);

    // The last frame: RGB565, two pixels per 32-bit word, the left one in the
    // high half (as the DVP writes them)
    static const uint32_t *rgb565();
    // The last frame's green plane, one byte per pixel
    static const uint8_t *grey();
};

#endif
