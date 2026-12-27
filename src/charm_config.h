#pragma once
#include <stdint.h>

// Trackk "The Charm" — Hardware Pinout & Protocol Constants
// Target: Waveshare ESP32-S3-Touch-AMOLED-2.06 (32MB QIO Flash, 8MB Octal PSRAM)
// Inspired by Paul O'Brien (@paulobrien / MoDaCo) and his Waveshare Muse Gadget work.

#define CHARM_FW_VERSION "0.1.0"
#define CHARM_DEVICE_NAME "Trackk Charm"

// Display: CO5300 410x502 QSPI AMOLED (visible glass starts at GRAM col 22)
#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 11
#define LCD_CS 12
#define LCD_RESET 8
#define LCD_WIDTH 410
#define LCD_HEIGHT 502
#define LCD_COL_OFFSET 22

// Shared I2C Bus (400 kHz) — STRICTLY CORE 1 ONLY!
// Devices: AXP2101 (0x34), FT3168 (0x38), QMI8658 (0x6B), PCF85063 (0x51), ES8311 (0x18)
#define I2C_SDA_PIN 15
#define I2C_SCL_PIN 14
#define FT3168_ADDR 0x38
#define TOUCH_RST_PIN 9
#define TOUCH_INT_PIN 38
#define IMU_INT1_PIN 21

// Audio: ES8311 Codec + NS4150B Speaker Amp
#define AUDIO_MCLK_PIN 16
#define AUDIO_BCLK_PIN 41
#define AUDIO_WS_PIN 45
#define AUDIO_DOUT_PIN 40
#define AUDIO_DIN_PIN 42
#define AUDIO_PA_PIN 46
#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_VOLUME_DEFAULT 88

// Physical button: BOOT = GPIO 0 (active LOW)
#define BTN_BOOT_PIN 0

// BLE GATT UUIDs (must match Trackk mobile app src/charm/charmProtocol.ts)
#define CHARM_SERVICE_UUID "7a4c0001-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_RX_CHAR_UUID "7a4c0002-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_AUDIO_CHAR_UUID "7a4c0003-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_TX_CHAR_UUID "7a4c0004-b5a3-f393-e0a9-e50e24dcca9e"

// Trackk High-Contrast AMOLED RGB565 Palette
static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

#define COL_BLACK      0x0000
#define COL_CARD       rgb565(16, 22, 34)
#define COL_CARD_HI    rgb565(26, 36, 54)
#define COL_BORDER     rgb565(45, 62, 88)
#define COL_WHITE      0xFFFF
#define COL_MUTED      rgb565(142, 160, 186)
#define COL_DIM        rgb565(82, 98, 122)
#define COL_EMERALD    rgb565(16, 214, 148)
#define COL_EMERALD_DK rgb565(8, 74, 54)
#define COL_TOE        rgb565(56, 189, 248)   // Trackk Palette C Toe-side Sky Cyan
#define COL_HEEL       rgb565(251, 146, 60)   // Trackk Palette C Heel-side Coral Orange
#define COL_SWITCH     rgb565(167, 139, 250)  // Switch Accent Violet
#define COL_AMBER      rgb565(251, 191, 36)
#define COL_RED        rgb565(244, 63, 94)
#define COL_RED_DK     rgb565(92, 18, 34)
#define COL_BLUE_TRL   rgb565(59, 130, 246)
#define COL_GREEN_TRL  rgb565(34, 197, 94)
