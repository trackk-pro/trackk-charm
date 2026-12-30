#pragma once

// Waveshare ESP32-S3-Touch-AMOLED-1.8 (16MB QIO Flash, 8MB Octal PSRAM)
// Pins verified against waveshareteam/ESP32-S3-Touch-AMOLED-1.8 pin_config.h
// and Paul O'Brien's muse-gadget-sdk board_waveshare_s3_18.c.
// Note: V1 ships SH8601 + FT3168; V2 ships CO5300 + CST820. Define
// CHARM_USE_CO5300 for CO5300 display initialization if needed.

#define CHARM_BOARD_ID "waveshare-s3-amoled-18"
#define CHARM_BOARD_LABEL "Waveshare AMOLED 1.8"
#define CHARM_FLASH_MB 16

#define CHARM_DISPLAY_SHAPE CHARM_SHAPE_RECT
#ifdef CHARM_USE_CO5300
#define CHARM_DISPLAY_DRIVER CHARM_DISP_CO5300
#else
#define CHARM_DISPLAY_DRIVER CHARM_DISP_SH8601
#endif
#define CHARM_TOUCH_DRIVER CHARM_TOUCH_FT3168

#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 11
#define LCD_CS 12
#define LCD_RESET -1
#define LCD_WIDTH 368
#define LCD_HEIGHT 448
#define LCD_COL_OFFSET 0

// Shared I2C Bus (400 kHz, Core 1 only):
// TCA9554 (0x20), AXP2101 (0x34), FT3168 (0x38), QMI8658 (0x6B), PCF85063 (0x51), ES8311 (0x18)
#define I2C_SDA_PIN 15
#define I2C_SCL_PIN 14
#define TOUCH_I2C_ADDR 0x38
#define TOUCH_RST_PIN -1
#define TOUCH_INT_PIN 21
#define IMU_INT1_PIN -1

// TCA9554 EXIO0=LCD_RST, EXIO1=AMOLED_EN, EXIO2=TP_RST
#define CHARM_HAS_TCA9554 1
#define TCA9554_I2C_ADDR 0x20
#define TCA9554_RESET_MASK 0x07
#define CHARM_PWR_GPIO -1
#define BTN_BOOT_PIN 0

#define AUDIO_MCLK_PIN 16
#define AUDIO_BCLK_PIN 9
#define AUDIO_WS_PIN 45
#define AUDIO_DOUT_PIN 8
#define AUDIO_DIN_PIN 10
#define AUDIO_PA_PIN 46

#define CHARM_MIC_DRIVER CHARM_MIC_ES8311

#define CHARM_SD_MODE CHARM_SD_SDMMC_1BIT
#define SD_MMC_CMD_PIN 1
#define SD_MMC_CLK_PIN 2
#define SD_MMC_D0_PIN 3
