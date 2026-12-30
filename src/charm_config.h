#pragma once
#include <stdint.h>
#include "hal/board_profile.h"

// Trackk "The Charm" firmware config and protocol constants.
// Inspired by Paul O'Brien (@paulobrien / MoDaCo) and his Waveshare Muse Gadget work.

#define CHARM_FW_VERSION "0.4.0"
#define CHARM_DEVICE_NAME "Trackk Charm"
#define CHARM_NUM_PAGES 5

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_VOLUME_DEFAULT 65

// BLE GATT UUIDs (must match Trackk mobile app src/charm/charmProtocol.ts)
#define CHARM_SERVICE_UUID "7a4c0001-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_RX_CHAR_UUID "7a4c0002-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_AUDIO_CHAR_UUID "7a4c0003-b5a3-f393-e0a9-e50e24dcca9e"
#define CHARM_TX_CHAR_UUID "7a4c0004-b5a3-f393-e0a9-e50e24dcca9e"

// Trackk High-Contrast AMOLED RGB565 Palette (mirrored in assets/palette.json)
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
