#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "charm_config.h"

struct CharmRect {
  int16_t x;
  int16_t y;
  int16_t w;
  int16_t h;

  bool contains(int16_t px, int16_t py, int16_t pad = 0) const {
    return px >= (x - pad) && px <= (x + w + pad) && py >= (y - pad) && py <= (y + h + pad);
  }
};

// Geometry descriptor for rectangular (2.06", 1.8") and round (1.75C) AMOLED panels.
struct CharmLayout {
  int16_t w;
  int16_t h;
  int16_t cx;
  bool isRound;

  // Top chrome pills
  CharmRect linkPill;
  CharmRect batPill;
  int16_t chromeTextY;
  int16_t dotsY;
  int16_t dotsStartX;

  // Screen 0: Top Speed Hero
  CharmRect trailCard;
  int16_t gaugeCx;
  int16_t gaugeCy;
  int16_t gaugeROuter;
  int16_t gaugeRInner;
  int16_t speedLabelY;
  int16_t speedValueY;
  uint8_t speedTextSize;
  int16_t speedCharW;
  int16_t unitY;
  uint8_t unitTextSize;
  int16_t tileY;
  int16_t tileH;
  int16_t tileW;
  int16_t tileXs[3];
  CharmRect speakBtn;

  // Screen 1: Turn Shape Snow Track
  int16_t headerTitleX;
  int16_t headerTitleY;
  CharmRect lensPill;
  CharmRect mapBox;
  CharmRect legendBox;

  // Screen 2: How to Move Bilateral G-load Graph
  CharmRect symPill;
  CharmRect chartBox;
  int16_t maxBarH;
  CharmRect coachCard;

  // Screen 3: Glove Control
  CharmRect recCard;
  int16_t ringCx;
  int16_t ringCy;
  int16_t ringROuter;
  int16_t ringRInner;
  int16_t imuCx;
  int16_t imuCy;
  int16_t imuR;
  CharmRect liftCard;
  CharmRect creditCard;

  bool hitSpeakButton(int16_t px, int16_t py) const {
    return speakBtn.contains(px, py, 10);
  }

  bool hitLensToggle(int16_t px, int16_t py) const {
    return lensPill.contains(px, py, 14) || py < (mapBox.y + 4);
  }

  bool hitLiftWakeToggle(int16_t px, int16_t py) const {
    return liftCard.contains(px, py, 6);
  }

  bool hitHoldRing(int16_t px, int16_t py) const {
    int32_t dx = px - ringCx;
    int32_t dy = py - ringCy;
    int32_t r = ringROuter + 18;
    return (dx * dx + dy * dy) <= (r * r);
  }
};

inline CharmLayout makeCharmLayout() {
  CharmLayout L{};
  L.w = LCD_WIDTH;
  L.h = LCD_HEIGHT;
  L.cx = LCD_WIDTH / 2;
  L.isRound = (CHARM_DISPLAY_SHAPE == CHARM_SHAPE_ROUND);

#if CHARM_DISPLAY_SHAPE == CHARM_SHAPE_ROUND
  // Round 466x466 (1.75C) safe-inset geometry keeps every pill & card inside the bezel chord.
  L.linkPill = {96, 34, 130, 30};
  L.batPill = {256, 34, 114, 30};
  L.chromeTextY = 42;
  L.dotsY = 442;
  L.dotsStartX = 203;

  L.trailCard = {66, 72, 334, 38};
  L.gaugeCx = 233;
  L.gaugeCy = 206;
  L.gaugeROuter = 96;
  L.gaugeRInner = 85;
  L.speedLabelY = 138;
  L.speedValueY = 172;
  L.speedTextSize = 6;
  L.speedCharW = 36;
  L.unitY = 232;
  L.unitTextSize = 3;
  L.tileY = 278;
  L.tileH = 68;
  L.tileW = 104;
  L.tileXs[0] = 68;
  L.tileXs[1] = 181;
  L.tileXs[2] = 294;
  L.speakBtn = {96, 360, 274, 62};

  L.headerTitleX = 76;
  L.headerTitleY = 82;
  L.lensPill = {234, 72, 160, 32};
  L.mapBox = {52, 112, 362, 246};
  L.legendBox = {86, 368, 294, 52};

  L.symPill = {264, 72, 128, 32};
  L.chartBox = {50, 112, 366, 204};
  L.maxBarH = 62;
  L.coachCard = {74, 326, 318, 102};

  L.recCard = {66, 72, 334, 48};
  L.ringCx = 152;
  L.ringCy = 216;
  L.ringROuter = 78;
  L.ringRInner = 69;
  L.imuCx = 318;
  L.imuCy = 216;
  L.imuR = 58;
  L.liftCard = {66, 310, 334, 46};
  L.creditCard = {94, 366, 278, 58};
#elif LCD_WIDTH <= 380
  // Compact rectangular 368x448 (1.8") scaled layout.
  L.linkPill = {16, 12, 126, 28};
  L.batPill = {244, 12, 108, 28};
  L.chromeTextY = 19;
  L.dotsY = 434;
  L.dotsStartX = 154;

  L.trailCard = {16, 48, 336, 38};
  L.gaugeCx = 184;
  L.gaugeCy = 196;
  L.gaugeROuter = 100;
  L.gaugeRInner = 89;
  L.speedLabelY = 124;
  L.speedValueY = 160;
  L.speedTextSize = 6;
  L.speedCharW = 36;
  L.unitY = 222;
  L.unitTextSize = 3;
  L.tileY = 270;
  L.tileH = 68;
  L.tileW = 106;
  L.tileXs[0] = 16;
  L.tileXs[1] = 131;
  L.tileXs[2] = 246;
  L.speakBtn = {16, 352, 336, 64};

  L.headerTitleX = 20;
  L.headerTitleY = 56;
  L.lensPill = {190, 48, 162, 30};
  L.mapBox = {16, 86, 336, 274};
  L.legendBox = {16, 368, 336, 50};

  L.symPill = {224, 48, 128, 30};
  L.chartBox = {16, 86, 336, 206};
  L.maxBarH = 64;
  L.coachCard = {16, 302, 336, 116};

  L.recCard = {16, 48, 336, 48};
  L.ringCx = 112;
  L.ringCy = 196;
  L.ringROuter = 78;
  L.ringRInner = 69;
  L.imuCx = 276;
  L.imuCy = 196;
  L.imuR = 58;
  L.liftCard = {16, 294, 336, 48};
  L.creditCard = {16, 352, 336, 66};
#else
  // Canonical 410x502 (2.06") AMOLED layout.
  L.linkPill = {24, 16, 132, 30};
  L.batPill = {274, 16, 112, 30};
  L.chromeTextY = 24;
  L.dotsY = 486;
  L.dotsStartX = 175;

  L.trailCard = {24, 58, 362, 42};
  L.gaugeCx = 205;
  L.gaugeCy = 224;
  L.gaugeROuter = 114;
  L.gaugeRInner = 102;
  L.speedLabelY = 144;
  L.speedValueY = 182;
  L.speedTextSize = 7;
  L.speedCharW = 42;
  L.unitY = 250;
  L.unitTextSize = 3;
  L.tileY = 304;
  L.tileH = 74;
  L.tileW = 114;
  L.tileXs[0] = 24;
  L.tileXs[1] = 148;
  L.tileXs[2] = 272;
  L.speakBtn = {24, 394, 362, 72};

  L.headerTitleX = 28;
  L.headerTitleY = 62;
  L.lensPill = {216, 54, 170, 32};
  L.mapBox = {24, 96, 362, 310};
  L.legendBox = {24, 416, 362, 54};

  L.symPill = {256, 54, 130, 32};
  L.chartBox = {24, 96, 362, 232};
  L.maxBarH = 74;
  L.coachCard = {24, 342, 362, 126};

  L.recCard = {24, 56, 362, 54};
  L.ringCx = 128;
  L.ringCy = 224;
  L.ringROuter = 88;
  L.ringRInner = 78;
  L.imuCx = 308;
  L.imuCy = 224;
  L.imuR = 66;
  L.liftCard = {24, 330, 362, 54};
  L.creditCard = {24, 396, 362, 74};
#endif
  return L;
}
