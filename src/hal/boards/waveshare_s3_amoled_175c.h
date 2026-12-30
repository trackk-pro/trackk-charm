#pragma once

// Waveshare ESP32-S3-Touch-AMOLED-1.75C Round (32MB QIO Flash, 8MB Octal PSRAM)
// Pins verified against waveshareteam/ESP32-S3-Touch-AMOLED-1.75C pin_config.h
// and Paul O'Brien's muse-gadget-sdk board_waveshare_s3_175c.c.

#define CHARM_BOARD_ID "waveshare-s3-amoled-175c"
#define CHARM_BOARD_LABEL "Waveshare AMOLED 1.75C"
#define CHARM_FLASH_MB 32

#define CHARM_DISPLAY_SHAPE CHARM_SHAPE_ROUND
#define CHARM_DISPLAY_DRIVER CHARM_DISP_CO5300
#define CHARM_TOUCH_DRIVER CHARM_TOUCH_CST9217

#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 38
#define LCD_CS 12
#define LCD_RESET 1
#define LCD_WIDTH 466
#define LCD_HEIGHT 466
#define LCD_COL_OFFSET 6

// Shared I2C Bus (400 kHz, Core 1 only):
// AXP2101 (0x34), CST9217 (0x5A), QMI8658 (0x6B), PCF85063 (0x51), ES8311 (0x18)
#define I2C_SDA_PIN 15
#define I2C_SCL_PIN 14
#define TOUCH_I2C_ADDR 0x5A
#define TOUCH_RST_PIN 2
#define TOUCH_INT_PIN 11
#define IMU_INT1_PIN -1

#define CHARM_HAS_TCA9554 0
// Upper PWR button is wired through an inverter to GPIO 3 (active HIGH) on 1.75C.
#define CHARM_PWR_GPIO 3
#define BTN_BOOT_PIN 0

#define AUDIO_MCLK_PIN 16
#define AUDIO_BCLK_PIN 9
#define AUDIO_WS_PIN 45
#define AUDIO_DOUT_PIN 8
#define AUDIO_DIN_PIN 10
#define AUDIO_PA_PIN 46

#define CHARM_MIC_DRIVER CHARM_MIC_ES7210
#define ES7210_I2C_ADDR 0x40

// GPIO 1/2/3 on 1.75C are LCD_RESET / TOUCH_RST / PWR; never probe SDMMC on those pins.
#define CHARM_SD_MODE CHARM_SD_NONE
