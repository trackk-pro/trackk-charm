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
  CharmRect modePill;
  CharmRect batPill;
  int16_t chromeTextY;
  int16_t dotsY;
  int16_t dotsStartX;

  // Screen 0: Split Hero (Top+Avg Speed | Toe/Heel Median + Peak Edge)
  CharmRect trailCard;
  CharmRect speedCard;
  CharmRect edgeCard;
  int16_t tileY;
  int16_t tileH;
  int16_t tileW;
  int16_t tileXs[3];
  CharmRect speakBtn;

  // Screen 1: Turn Shape Snow Track
  int16_t headerTitleX;
  int16_t headerTitleY;
  CharmRect srcBadge;
  CharmRect lensPill;
  CharmRect mapBox;
  CharmRect legendBox;

  // Screen 2: How to Move Bilateral Variable-Width Graph + Scrollable Coach Cue
  CharmRect symPill;
  CharmRect chartBox;
  int16_t maxBarH;
  CharmRect coachCard;
  uint8_t coachVisLines;
  uint8_t coachLineChars;

  // Screen 3: Glove Control (2.0s Hold Ring + Volume/Mode Stack + Wake/Flip + Sun/Dim)
  CharmRect recCard;
  int16_t ringCx;
  int16_t ringCy;
  int16_t ringROuter;
  int16_t ringRInner;
  CharmRect volUpBtn;
  CharmRect volModeBtn;
  CharmRect volDownBtn;
  CharmRect liftCard;
  CharmRect netCard;
  CharmRect brightCard;
  CharmRect creditCard;

  // Screen 4: Dual-Mic Chairlift Voice Memo + Quick-Tags + Offline Ask Coach
  CharmRect voiceModePill;
  CharmRect storagePill;
  int16_t memoRingCx;
  int16_t memoRingCy;
  int16_t memoRingROuter;
  int16_t memoRingRInner;
  CharmRect qtagRects[4];
  CharmRect coachChips[3];
  CharmRect coachReplyBox;
  CharmRect replayBtn;

  bool hitTrailCard(int16_t px, int16_t py) const {
    return trailCard.contains(px, py, 6);
  }

  bool hitSpeakButton(int16_t px, int16_t py) const {
    return speakBtn.contains(px, py, 10);
  }

  bool hitLensToggle(int16_t px, int16_t py) const {
    return lensPill.contains(px, py, 14) || py < (mapBox.y + 4);
  }

  bool hitCoachCard(int16_t px, int16_t py) const {
    return coachCard.contains(px, py, 6);
  }

  bool hitVolUp(int16_t px, int16_t py) const {
    return volUpBtn.contains(px, py, 6);
  }

  bool hitVolMode(int16_t px, int16_t py) const {
    return volModeBtn.contains(px, py, 4);
  }

  bool hitVolDown(int16_t px, int16_t py) const {
    return volDownBtn.contains(px, py, 6);
  }

  bool hitLiftWakeToggle(int16_t px, int16_t py) const {
    return liftCard.contains(px, py, 6);
  }

  bool hitNetToggle(int16_t px, int16_t py) const {
    return netCard.contains(px, py, 6);
  }

  bool hitBrightToggle(int16_t px, int16_t py) const {
    return brightCard.contains(px, py, 6);
  }

  bool hitHoldRing(int16_t px, int16_t py) const {
    if (hitVolUp(px, py) || hitVolMode(px, py) || hitVolDown(px, py)) {
      return false;
    }
    int32_t dx = px - ringCx;
    int32_t dy = py - ringCy;
    int32_t r = ringROuter + 10;
    return (dx * dx + dy * dy) <= (r * r);
  }

  CharmRect memoTabRect() const {
    int16_t halfW = (int16_t)(voiceModePill.w / 2);
    return {voiceModePill.x, voiceModePill.y, halfW, voiceModePill.h};
  }

  CharmRect coachTabRect() const {
    int16_t halfW = (int16_t)(voiceModePill.w / 2);
    return {(int16_t)(voiceModePill.x + halfW), voiceModePill.y, (int16_t)(voiceModePill.w - halfW), voiceModePill.h};
  }

  int hitVoiceModeTab(int16_t px, int16_t py) const {
    if (!voiceModePill.contains(px, py, 8)) return -1;
    int16_t splitX = (int16_t)(voiceModePill.x + voiceModePill.w / 2);
    return (px < splitX) ? 0 : 1;
  }

  bool hitVoiceModePill(int16_t px, int16_t py) const {
    return voiceModePill.contains(px, py, 8);
  }

  bool hitStoragePill(int16_t px, int16_t py) const {
    return storagePill.contains(px, py, 8);
  }

  bool hitMemoRing(int16_t px, int16_t py) const {
    int32_t dx = px - memoRingCx;
    int32_t dy = py - memoRingCy;
    int32_t r = memoRingROuter + 14;
    return (dx * dx + dy * dy) <= (r * r);
  }

  int hitQuickTag(int16_t px, int16_t py) const {
    for (int i = 0; i < 4; i++) {
      if (qtagRects[i].contains(px, py, 6)) return i;
    }
    return -1;
  }

  int hitCoachChip(int16_t px, int16_t py) const {
    for (int i = 0; i < 3; i++) {
      if (coachChips[i].contains(px, py, 6)) return i;
    }
    return -1;
  }

  CharmRect coachAskMicRect() const {
    return {
        (int16_t)(coachReplyBox.x + coachReplyBox.w - 94),
        (int16_t)(coachReplyBox.y + 6),
        86,
        34,
    };
  }

  bool hitCoachAskMic(int16_t px, int16_t py) const {
    return coachAskMicRect().contains(px, py, 6);
  }

  bool hitCoachReplyBox(int16_t px, int16_t py) const {
    return coachReplyBox.contains(px, py, 4);
  }

  bool hitReplayBtn(int16_t px, int16_t py) const {
    return replayBtn.contains(px, py, 8);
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
  L.linkPill = {92, 34, 114, 28};
  L.modePill = {210, 34, 62, 28};
  L.batPill = {276, 34, 98, 28};
  L.chromeTextY = 41;
  L.dotsY = 442;
  L.dotsStartX = 193;

  L.trailCard = {66, 70, 334, 38};
  L.speedCard = {52, 116, 176, 154};
  L.edgeCard = {238, 116, 176, 154};
  L.tileY = 278;
  L.tileH = 66;
  L.tileW = 104;
  L.tileXs[0] = 68;
  L.tileXs[1] = 181;
  L.tileXs[2] = 294;
  L.speakBtn = {96, 356, 274, 62};

  L.headerTitleX = 72;
  L.headerTitleY = 80;
  L.srcBadge = {196, 72, 68, 28};
  L.lensPill = {270, 72, 128, 30};
  L.mapBox = {52, 110, 362, 248};
  L.legendBox = {86, 368, 294, 50};

  L.symPill = {264, 72, 128, 30};
  L.chartBox = {50, 110, 366, 196};
  L.maxBarH = 58;
  L.coachCard = {74, 316, 318, 112};
  L.coachVisLines = 3;
  L.coachLineChars = 22;

  L.recCard = {66, 70, 334, 44};
  L.ringCx = 148;
  L.ringCy = 206;
  L.ringROuter = 72;
  L.ringRInner = 63;
  L.volUpBtn = {236, 124, 154, 48};
  L.volModeBtn = {236, 178, 154, 56};
  L.volDownBtn = {236, 240, 154, 48};
  L.liftCard = {66, 298, 106, 46};
  L.netCard = {178, 298, 110, 46};
  L.brightCard = {294, 298, 106, 46};
  L.creditCard = {94, 354, 278, 66};

  L.voiceModePill = {66, 70, 174, 36};
  L.storagePill = {246, 70, 154, 36};
  L.memoRingCx = 233;
  L.memoRingCy = 212;
  L.memoRingROuter = 84;
  L.memoRingRInner = 73;
  L.qtagRects[0] = {66, 122, 162, 102};
  L.qtagRects[1] = {238, 122, 162, 102};
  L.qtagRects[2] = {66, 234, 162, 102};
  L.qtagRects[3] = {238, 234, 162, 102};
  L.coachChips[0] = {66, 304, 106, 40};
  L.coachChips[1] = {180, 304, 106, 40};
  L.coachChips[2] = {294, 304, 106, 40};
  L.coachReplyBox = {66, 114, 334, 182};
  L.replayBtn = {96, 356, 274, 62};
#elif LCD_WIDTH <= 380
  // Compact rectangular 368x448 (1.8") scaled layout.
  L.linkPill = {14, 12, 114, 28};
  L.modePill = {134, 12, 92, 28};
  L.batPill = {232, 12, 122, 28};
  L.chromeTextY = 19;
  L.dotsY = 434;
  L.dotsStartX = 144;

  L.trailCard = {14, 48, 340, 38};
  L.speedCard = {14, 94, 165, 166};
  L.edgeCard = {189, 94, 165, 166};
  L.tileY = 268;
  L.tileH = 68;
  L.tileW = 108;
  L.tileXs[0] = 14;
  L.tileXs[1] = 130;
  L.tileXs[2] = 246;
  L.speakBtn = {14, 348, 340, 66};

  L.headerTitleX = 16;
  L.headerTitleY = 56;
  L.srcBadge = {144, 48, 66, 28};
  L.lensPill = {216, 48, 138, 30};
  L.mapBox = {14, 86, 340, 274};
  L.legendBox = {14, 368, 340, 48};

  L.symPill = {226, 48, 128, 30};
  L.chartBox = {14, 86, 340, 194};
  L.maxBarH = 58;
  L.coachCard = {14, 288, 340, 128};
  L.coachVisLines = 3;
  L.coachLineChars = 24;

  L.recCard = {14, 48, 340, 46};
  L.ringCx = 102;
  L.ringCy = 190;
  L.ringROuter = 72;
  L.ringRInner = 63;
  L.volUpBtn = {190, 106, 164, 50};
  L.volModeBtn = {190, 162, 164, 58};
  L.volDownBtn = {190, 226, 164, 50};
  L.liftCard = {14, 288, 108, 46};
  L.netCard = {128, 288, 112, 46};
  L.brightCard = {246, 288, 108, 46};
  L.creditCard = {14, 344, 340, 72};

  L.voiceModePill = {14, 48, 176, 36};
  L.storagePill = {198, 48, 156, 36};
  L.memoRingCx = 184;
  L.memoRingCy = 192;
  L.memoRingROuter = 82;
  L.memoRingRInner = 72;
  L.qtagRects[0] = {14, 98, 164, 112};
  L.qtagRects[1] = {190, 98, 164, 112};
  L.qtagRects[2] = {14, 222, 164, 112};
  L.qtagRects[3] = {190, 222, 164, 112};
  L.coachChips[0] = {14, 294, 108, 42};
  L.coachChips[1] = {130, 294, 108, 42};
  L.coachChips[2] = {246, 294, 108, 42};
  L.coachReplyBox = {14, 92, 340, 194};
  L.replayBtn = {14, 348, 340, 66};
#else
  // Canonical 410x502 (2.06") AMOLED layout.
  L.linkPill = {24, 16, 132, 30};
  L.modePill = {166, 16, 98, 30};
  L.batPill = {274, 16, 112, 30};
  L.chromeTextY = 24;
  L.dotsY = 486;
  L.dotsStartX = 165;

  L.trailCard = {24, 56, 362, 42};
  L.speedCard = {24, 108, 175, 184};
  L.edgeCard = {211, 108, 175, 184};
  L.tileY = 304;
  L.tileH = 74;
  L.tileW = 114;
  L.tileXs[0] = 24;
  L.tileXs[1] = 148;
  L.tileXs[2] = 272;
  L.speakBtn = {24, 392, 362, 74};

  L.headerTitleX = 24;
  L.headerTitleY = 62;
  L.srcBadge = {148, 54, 66, 30};
  L.lensPill = {222, 54, 164, 32};
  L.mapBox = {24, 96, 362, 310};
  L.legendBox = {24, 416, 362, 54};

  L.symPill = {256, 54, 130, 32};
  L.chartBox = {24, 96, 362, 218};
  L.maxBarH = 68;
  L.coachCard = {24, 326, 362, 144};
  L.coachVisLines = 4;
  L.coachLineChars = 26;

  L.recCard = {24, 56, 362, 50};
  L.ringCx = 114;
  L.ringCy = 214;
  L.ringROuter = 80;
  L.ringRInner = 70;
  L.volUpBtn = {210, 122, 176, 54};
  L.volModeBtn = {210, 182, 176, 64};
  L.volDownBtn = {210, 252, 176, 54};
  L.liftCard = {24, 320, 114, 50};
  L.netCard = {146, 320, 122, 50};
  L.brightCard = {276, 320, 110, 50};
  L.creditCard = {24, 382, 362, 84};

  L.voiceModePill = {24, 56, 184, 40};
  L.storagePill = {218, 56, 168, 40};
  L.memoRingCx = 205;
  L.memoRingCy = 222;
  L.memoRingROuter = 94;
  L.memoRingRInner = 82;
  L.qtagRects[0] = {24, 114, 174, 126};
  L.qtagRects[1] = {212, 114, 174, 126};
  L.qtagRects[2] = {24, 252, 174, 126};
  L.qtagRects[3] = {212, 252, 174, 126};
  L.coachChips[0] = {24, 332, 114, 46};
  L.coachChips[1] = {148, 332, 114, 46};
  L.coachChips[2] = {272, 332, 114, 46};
  L.coachReplyBox = {24, 106, 362, 218};
  L.replayBtn = {24, 392, 362, 74};
#endif
  return L;
}
