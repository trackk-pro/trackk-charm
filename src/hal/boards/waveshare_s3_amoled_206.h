#pragma once

// Waveshare ESP32-S3-Touch-AMOLED-2.06 (32MB QIO Flash, 8MB Octal PSRAM)
// Verified on physical hardware. Schematic V1.0:
// https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06

#define CHARM_BOARD_ID "waveshare-s3-amoled-206"
#define CHARM_BOARD_LABEL "Waveshare AMOLED 2.06"
#define CHARM_FLASH_MB 32

#define CHARM_DISPLAY_SHAPE CHARM_SHAPE_RECT
#define CHARM_DISPLAY_DRIVER CHARM_DISP_CO5300
#define CHARM_TOUCH_DRIVER CHARM_TOUCH_FT3168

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

// Shared I2C Bus (400 kHz, Core 1 only):
// AXP2101 (0x34), FT3168 (0x38), QMI8658 (0x6B), PCF85063 (0x51), ES8311 (0x18)
#define I2C_SDA_PIN 15
#define I2C_SCL_PIN 14
#define TOUCH_I2C_ADDR 0x38
#define TOUCH_RST_PIN 9
#define TOUCH_INT_PIN 38
#define IMU_INT1_PIN 21

#define CHARM_HAS_TCA9554 0
#define CHARM_PWR_GPIO -1
#define BTN_BOOT_PIN 0

#define AUDIO_MCLK_PIN 16
#define AUDIO_BCLK_PIN 41
#define AUDIO_WS_PIN 45
#define AUDIO_DOUT_PIN 40
#define AUDIO_DIN_PIN 42
#define AUDIO_PA_PIN 46

#define CHARM_MIC_DRIVER CHARM_MIC_ES7210
#define ES7210_I2C_ADDR 0x40

#define CHARM_SD_MODE CHARM_SD_SPI
#define SD_MOSI_PIN 1
#define SD_SCK_PIN 2
#define SD_MISO_PIN 3
#define SD_CS_PIN 17
