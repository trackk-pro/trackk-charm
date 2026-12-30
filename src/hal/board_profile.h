#pragma once

// Display shapes and driver identifiers for Trackk Charm board profiles.
#define CHARM_SHAPE_RECT 0
#define CHARM_SHAPE_ROUND 1

#define CHARM_DISP_CO5300 0
#define CHARM_DISP_SH8601 1

#define CHARM_TOUCH_FT3168 0
#define CHARM_TOUCH_CST9217 1

#define CHARM_MIC_ES7210 1
#define CHARM_MIC_ES8311 2

#define CHARM_SD_NONE 0
#define CHARM_SD_SPI 1
#define CHARM_SD_SDMMC_1BIT 2

#if defined(CHARM_BOARD_WAVESHARE_18)
#include "boards/waveshare_s3_amoled_18.h"
#elif defined(CHARM_BOARD_WAVESHARE_175C)
#include "boards/waveshare_s3_amoled_175c.h"
#else
#include "boards/waveshare_s3_amoled_206.h"
#endif

#if CHARM_DISPLAY_SHAPE == CHARM_SHAPE_ROUND
#define CHARM_SHAPE_STR "round"
#else
#define CHARM_SHAPE_STR "rect"
#endif
