/*
Sipeed Maix Amigo (Kendryte K210)
https://wiki.sipeed.com/hardware/en/maix/maixpy_develop_kit_board/Maix_Amigo.html

Work in progress: radio, serial API, settings in the SPI flash, screen and
touch. No Bluetooth, WiFi or GPS yet.
*/

#ifndef _VARIANT_MAIX_AMIGO_
#define _VARIANT_MAIX_AMIGO_

// SP-MOD LoRa module (SX1276, 433 MHz) in the left SP-MOD socket, on SPI1
#define USE_RF95
#define LORA_SCK 9
#define LORA_MISO 31 // also the BACK key
#define LORA_MOSI 7
#define LORA_CS 12
#define LORA_RESET 19
// The module has no DIO0 line: the radio thread polls the IRQ flags register
#define LORA_DIO0 RADIOLIB_NC
#define LORA_DIO1 RADIOLIB_NC
#define LORA_DIO1_SOFTWARE_POLL 1

// I2C chips the scan would misdetect: the ES8374 audio codec (0x10, taken for a
// VEML7700) and the MSA301 accelerometer (0x26, taken for a TCA9555; variant.cpp
// drives it to turn the screen)
#define I2C_SCAN_SKIP_ADDRESSES 0x10, 0x26

// AXP173 power management chip (0x34, main I2C bus): battery voltage and charging
#define HAS_AXP173 1

// Second I2C bus (Wire1) on Grove port 3, for sensors (a BME680 has been
// tested). Grove 3 is also the NEXT (IO20) and ENTER/BOOT (IO23) keys, unused
// by Meshtastic here: pressing one while a sensor is read garbles that reading.
// Grove 1 and 2 share the SX1276 SP-MOD's SPI and RESET pins.
#define I2C_SDA1 ((uint8_t)20)
#define I2C_SCL1 ((uint8_t)23)

// 3.5" 480x320 IPS panel (ILI9481-type) on the K210's 8-bit LCD bus (SPI0 in
// octal mode), used landscape by BaseUI
#define USE_AMIGO_LCD
#define HAS_SPI_TFT 1 // a color panel, not an I2C OLED: no detection, large fonts
#define TFT_WIDTH 480
#define TFT_HEIGHT 320
#define AMIGO_LCD_CS_PIN 36
#define AMIGO_LCD_RST_PIN 37
#define AMIGO_LCD_DCX_PIN 38
#define AMIGO_LCD_WR_PIN 39
#define AMIGO_LCD_SS 3           // SPI0 chip select line
#define AMIGO_LCD_RST_GPIONUM 30 // GPIOHS used for RST
#define AMIGO_LCD_DCX_GPIONUM 31 // GPIOHS used for D/C
#define AMIGO_LCD_DMA_CH 2
#define AMIGO_LCD_FREQ 15000000

// FT6X36 capacitive touch on the main I2C bus (0x38)
#define HAS_TOUCHSCREEN 1
#define VARIANT_TOUCHSCREEN 1 // set up in lateInitVariant()
// Font packs: the on-screen keyboard, with stroke input, replaces the canned message module's touch QWERTY
#define TOUCH_ON_SCREEN_KEYBOARD 1
// The touch controller is polled: often enough when idle to catch a quick tap
#define TOUCH_POLL_INTERVAL_IDLE 30

// Rear camera (OV7740), for scanning channel QR codes (System menu)
#define USE_AMIGO_CAMERA 1
#define HAS_QR_SCANNER 1

#endif
