/*
Sipeed Maix Amigo (Kendryte K210)
https://wiki.sipeed.com/hardware/en/maix/maixpy_develop_kit_board/Maix_Amigo.html

Work in progress (skeleton build): radio, serial and an in-RAM file system
only. Do not expect a working Meshtastic device with this target yet.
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
// VEML7700) and the MSA301 accelerometer (0x26, taken for a TCA9555)
#define I2C_SCAN_SKIP_ADDRESSES 0x10, 0x26

#endif
