#pragma once

#ifdef USE_AMIGO_LCD

#include <OLEDDisplay.h>

/**
 * The Maix Amigo's 3.5" 480x320 IPS panel (an ILI9481-type controller on the
 * K210's 8-bit parallel LCD bus) as a BaseUI display: the UI's 1-bit buffer is
 * drawn in one color on black, landscape.
 *
 * Screen drives orientation and power through the OLED commands it sends
 * (flipScreenVertically(), displayOn()...), which sendCommand() translates.
 */
class AmigoLCD : public OLEDDisplay
{
  public:
    AmigoLCD(uint16_t width = TFT_WIDTH, uint16_t height = TFT_HEIGHT);

    void display(void) override;

    // Color of the UI's set pixels (RGB565), black being the background
    void setRGB(uint16_t color);

    // Brightness is the backlight's, which the panel doesn't control
    void setBrightness(uint8_t) override {}

    // Whether the UI is upright (camera on the left) or turned by 180 degrees,
    // for the touch screen to follow
    static bool isUpright() { return upright; }

    // Turns the UI by 180 degrees from the orientation the settings ask for,
    // when the Amigo is held the other way round (accelerometer)
    static void setTurned(bool turned);

    // Shows a camera frame (RGB565, two pixels per word, the left one in the
    // high half), centred, in place of the UI until endCamera()
    static void showCamera(const uint32_t *frame, uint16_t width, uint16_t height);
    static void endCamera();

  protected:
    int getBufferOffset(void) override { return 0; }
    void sendCommand(uint8_t com) override;
    bool connect() override;

  private:
    void drawColumn(uint16_t x);

    uint16_t rgb = 0xFFFF;
    bool fullRedraw = true;
    bool segRemap = false;
    static bool upright;         // the orientation shown
    static bool settingsUpright; // the orientation the settings ask for
    static bool turned;          // turned from it by the accelerometer
    static bool orientationChanged;
    static bool cameraShown;
    static void applyOrientation();
};

#endif
