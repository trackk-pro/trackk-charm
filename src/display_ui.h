#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <math.h>
#include "charm_config.h"
#include "charm_state.h"
#include "hal/display_layout.h"
#include "voice_bank.h"

enum TrackLensMode : uint8_t {
  LENS_SPEED = 0,
  LENS_POLARITY = 1,
};

struct CoachWrappedLines {
  static constexpr uint8_t kMaxLines = 18;
  char lines[kMaxLines][34];
  uint8_t count = 0;
};

inline CoachWrappedLines wrapCoachText(const char* text, uint8_t maxChars) {
  CoachWrappedLines res{};
  if (!text || text[0] == '\0') return res;
  uint8_t limit = constrain((int)maxChars, 14, 32);
  const char* p = text;
  while (*p && res.count < CoachWrappedLines::kMaxLines) {
    while (*p == ' ') p++;
    if (!*p) break;
    size_t rem = strlen(p);
    size_t take = rem;
    if (rem > limit) {
      take = limit;
      while (take > 0 && p[take] != ' ') take--;
      if (take == 0) take = limit;
    }
    size_t copyLen = min<size_t>(take, sizeof(res.lines[0]) - 1);
    memcpy(res.lines[res.count], p, copyLen);
    res.lines[res.count][copyLen] = '\0';
    res.count++;
    p += take;
  }
  return res;
}

class CharmDisplayUi {
 public:
  bool begin(bool initialDim = false) {
    layout_ = makeCharmLayout();
    bus_ = new Arduino_ESP32QSPI(
        LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
#if CHARM_DISPLAY_DRIVER == CHARM_DISP_SH8601
    panel_ = new Arduino_SH8601(
        bus_, LCD_RESET >= 0 ? LCD_RESET : GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT,
        LCD_COL_OFFSET, 0, 0, 0);
#else
    panel_ = new Arduino_CO5300(
        bus_, LCD_RESET >= 0 ? LCD_RESET : GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT,
        LCD_COL_OFFSET, 0, 0, 0);
#endif
    canvas_ = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, panel_);

    if (!canvas_->begin()) {
      ok_ = false;
      return false;
    }
    panel_->displayOn();
    dimMode_ = initialDim;
    panel_->setBrightness(dimMode_ ? 88 : 255);
    canvas_->fillScreen(COL_BLACK);
    canvas_->flush();
    ok_ = true;
    screenOn_ = true;
    return true;
  }

  bool isOk() const { return ok_; }
  bool isScreenOn() const { return screenOn_; }
  bool isFlipped180() const { return flipped180_; }
  const CharmLayout& layout() const { return layout_; }

  void setScreenOn(bool on) {
    if (!ok_ || screenOn_ == on) return;
    screenOn_ = on;
    if (on) {
      panel_->displayOn();
      panel_->setBrightness(dimMode_ ? 88 : 255);
    } else {
      panel_->displayOff();
    }
  }

  void setDimMode(bool dim) {
    dimMode_ = dim;
    if (ok_ && screenOn_) {
      panel_->setBrightness(dimMode_ ? 88 : 255);
    }
  }

  void setFlipped180(bool flip) {
    flipped180_ = flip;
  }

  void showShutdownSplash(const char* title, const char* sub, uint16_t borderCol = COL_RED) {
    if (!ok_) return;
    if (!screenOn_) {
      screenOn_ = true;
      panel_->displayOn();
      panel_->setBrightness(dimMode_ ? 88 : 255);
    }
    canvas_->fillScreen(COL_BLACK);
    int cw = min<int>(layout_.w - 48, 300);
    int ch = 124;
    int cx = (layout_.w - cw) / 2;
    int cy = (layout_.h - ch) / 2;
    canvas_->fillRoundRect(cx, cy, cw, ch, 22, COL_CARD_HI);
    canvas_->drawRoundRect(cx, cy, cw, ch, 22, borderCol);
    canvas_->setTextSize(3);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(cx + (cw - (int)strlen(title) * 18) / 2, cy + 34);
    canvas_->print(title);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(cx + (cw - (int)strlen(sub) * 12) / 2, cy + 78);
    canvas_->print(sub);
    applyFlip180IfNeeded();
    canvas_->flush();
  }

  void showPowerOffSplash() {
    showShutdownSplash("POWER OFF", "Click PWR to wake", COL_RED);
  }

  void render(
      uint8_t page,
      const CharmRunData& run,
      uint8_t runIdx,
      uint8_t runCount,
      const CharmRecState& rec,
      const CharmHwStatus& hw,
      const CharmSettings& settings,
      const CharmVoiceUiState& voice,
      bool speaking,
      uint8_t audioLevel,
      TrackLensMode trackLens,
      uint8_t coachScrollLine,
      uint32_t holdMs) {
    if (!ok_ || !screenOn_) return;
    canvas_->fillScreen(COL_BLACK);

    drawTopChrome(hw, settings);

    switch (page % CHARM_NUM_PAGES) {
      case 0:
        drawSpeedHeroPage(run, runIdx, runCount, settings, speaking, audioLevel);
        break;
      case 1:
        drawSnowTrackPage(run, trackLens);
        break;
      case 2:
        drawMoveGraphPage(run, coachScrollLine);
        break;
      case 3:
        drawGloveControlPage(rec, hw, settings, runCount, holdMs);
        break;
      default:
        drawVoiceCoachPage(hw, settings, voice, speaking, audioLevel);
        break;
    }

    drawPageDots(page % CHARM_NUM_PAGES);
    applyFlip180IfNeeded();
    canvas_->flush();
  }

 private:
  void applyFlip180IfNeeded() {
    // Software 180-deg framebuffer flip avoids panel col_offset2 drift across CO5300/SH8601/175C.
    if (flipped180_) {
      uint16_t* fb = canvas_->getFramebuffer();
      if (fb) {
        const size_t total = (size_t)LCD_WIDTH * (size_t)LCD_HEIGHT;
        const size_t half = total / 2;
        for (size_t i = 0; i < half; i++) {
          uint16_t tmp = fb[i];
          fb[i] = fb[total - 1 - i];
          fb[total - 1 - i] = tmp;
        }
      }
    }
  }
  void drawTopChrome(const CharmHwStatus& hw, const CharmSettings& settings) {
    const CharmRect& lp = layout_.linkPill;
    uint16_t dotCol = hw.bleConnected ? COL_EMERALD : COL_TOE;
    const char* linkTxt = hw.bleConnected ? "LINK" : "RDY";
    if (lp.w >= 120) linkTxt = hw.bleConnected ? "LINKED" : "READY";
    canvas_->fillRoundRect(lp.x, lp.y, lp.w, lp.h, lp.h / 2, COL_CARD);
    canvas_->drawRoundRect(lp.x, lp.y, lp.w, lp.h, lp.h / 2, hw.bleConnected ? COL_EMERALD : COL_BORDER);
    canvas_->fillCircle(lp.x + 15, lp.y + lp.h / 2, 4, dotCol);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setTextSize(2);
    canvas_->setCursor(lp.x + 26, layout_.chromeTextY);
    canvas_->print(linkTxt);

    const CharmRect& mp = layout_.modePill;
    char modeBuf[12];
    uint16_t modeCol = COL_MUTED;
    if (settings.audioMode == AUDIO_MODE_MUTE || settings.volumePct == 0) {
      strlcpy(modeBuf, "MUTE", sizeof(modeBuf));
      modeCol = COL_RED;
    } else if (settings.audioMode == AUDIO_MODE_CHIME) {
      strlcpy(modeBuf, mp.w < 75 ? "CHM" : "CHIME", sizeof(modeBuf));
      modeCol = COL_AMBER;
    } else {
      snprintf(modeBuf, sizeof(modeBuf), "V%u", settings.volumePct);
      modeCol = COL_TOE;
    }
    canvas_->fillRoundRect(mp.x, mp.y, mp.w, mp.h, mp.h / 2, COL_CARD);
    canvas_->drawRoundRect(mp.x, mp.y, mp.w, mp.h, mp.h / 2,
                           settings.audioMode == AUDIO_MODE_MUTE ? COL_RED : COL_BORDER);
    canvas_->setTextColor(modeCol);
    canvas_->setTextSize(2);
    int mw = (int)strlen(modeBuf) * 12;
    canvas_->setCursor(mp.x + (mp.w - mw) / 2, layout_.chromeTextY);
    canvas_->print(modeBuf);

    const CharmRect& bp = layout_.batPill;
    char batBuf[16];
    uint16_t batBorder = COL_BORDER;
    uint16_t batCol = hw.batteryPct > 25 ? COL_EMERALD : COL_RED;
    uint16_t batTextCol = COL_WHITE;
    if (!hw.battConnected && hw.usbVbus) {
      strlcpy(batBuf, "USB", sizeof(batBuf));
      batBorder = COL_EMERALD;
      batCol = COL_EMERALD;
      batTextCol = COL_WHITE;
    } else if (hw.charging) {
      snprintf(batBuf, sizeof(batBuf), "+%d%%", hw.batteryPct);
      batBorder = COL_AMBER;
      batCol = COL_AMBER;
      batTextCol = COL_AMBER;
    } else if (hw.usbVbus && hw.chargerStatus == 4) {
      snprintf(batBuf, sizeof(batBuf), "%d%%", hw.batteryPct);
      batBorder = COL_EMERALD;
      batCol = COL_EMERALD;
      batTextCol = COL_EMERALD;
    } else if (hw.usbVbus) {
      snprintf(batBuf, sizeof(batBuf), "!%d%%", hw.batteryPct);
      batBorder = COL_RED;
      batCol = COL_AMBER;
      batTextCol = COL_RED;
    } else {
      snprintf(batBuf, sizeof(batBuf), "%d%%", hw.batteryPct);
      batBorder = COL_BORDER;
      batCol = hw.batteryPct > 25 ? COL_EMERALD : COL_RED;
      batTextCol = COL_WHITE;
    }
    canvas_->fillRoundRect(bp.x, bp.y, bp.w, bp.h, bp.h / 2, COL_CARD);
    canvas_->drawRoundRect(bp.x, bp.y, bp.w, bp.h, bp.h / 2, batBorder);
    canvas_->fillRoundRect(bp.x + 10, bp.y + (bp.h - 10) / 2, 14, 10, 2, batCol);
    canvas_->setTextColor(batTextCol);
    canvas_->setTextSize(2);
    canvas_->setCursor(bp.x + 30, layout_.chromeTextY);
    canvas_->print(batBuf);
  }

  void drawPageDots(uint8_t activePage) {
    const int cy = layout_.dotsY;
    const int startX = layout_.dotsStartX;
    for (uint8_t i = 0; i < CHARM_NUM_PAGES; i++) {
      int cx = startX + i * 20;
      if (i == activePage) {
        canvas_->fillRoundRect(cx - 8, cy - 4, 16, 8, 4, COL_EMERALD);
      } else {
        canvas_->fillCircle(cx, cy, 4, COL_DIM);
      }
    }
  }

  uint16_t speedColor(float kmh) const {
    if (kmh >= 65.0f) return COL_RED;
    if (kmh >= 48.0f) return COL_HEEL;
    if (kmh >= 30.0f) return COL_EMERALD;
    return COL_TOE;
  }

  void drawDegreeMark(int x, int y, int r, uint16_t col) {
    canvas_->drawCircle(x, y, r, col);
    if (r >= 3) canvas_->drawCircle(x, y, r - 1, col);
  }

  void drawArcBand(int cx, int cy, int rOuter, int rInner, float startDeg, float endDeg, uint16_t col) {
    float step = 3.0f;
    for (float a = startDeg; a <= endDeg; a += step) {
      float rad = a * (float)M_PI / 180.0f;
      float c = cosf(rad), s = sinf(rad);
      for (int r = rInner; r <= rOuter; r += 2) {
        int x = cx + (int)(c * r);
        int y = cy + (int)(s * r);
        canvas_->fillCircle(x, y, 2, col);
      }
    }
  }

  // SCREEN 0: SPLIT HERO (TOP + AVG SPEED | TOE & HEEL MEDIAN EDGE + PEAK LINE)
  void drawSpeedHeroPage(
      const CharmRunData& run,
      uint8_t runIdx,
      uint8_t runCount,
      const CharmSettings& settings,
      bool speaking,
      uint8_t audioLevel) {
    const CharmRect& tc = layout_.trailCard;
    uint16_t diffCol = COL_BLUE_TRL;
    if (strcmp(run.diff, "green") == 0) diffCol = COL_GREEN_TRL;
    else if (strcmp(run.diff, "black") == 0 || strcmp(run.diff, "double-black") == 0) diffCol = COL_WHITE;

    canvas_->fillRoundRect(tc.x, tc.y, tc.w, tc.h, 14, COL_CARD);
    canvas_->drawRoundRect(tc.x, tc.y, tc.w, tc.h, 14, COL_BORDER);
    canvas_->fillRoundRect(tc.x + 12, tc.y + (tc.h - 16) / 2, 16, 16, 4, diffCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(tc.x + 36, tc.y + (tc.h - 14) / 2);

    char slotBuf[12];
    snprintf(slotBuf, sizeof(slotBuf), "%u/%u>", (unsigned)(runIdx + 1), (unsigned)max<uint8_t>(1, runCount));
    int slotW = (int)strlen(slotBuf) * 12 + 12;
    int maxTrailChars = max(8, (tc.w - 46 - slotW) / 12 - 3);
    char trailLine[44];
    snprintf(trailLine, sizeof(trailLine), "R%u %.*s", run.ordinal, maxTrailChars, run.trail);
    canvas_->print(trailLine);

    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(tc.x + tc.w - slotW, tc.y + (tc.h - 14) / 2);
    canvas_->print(slotBuf);

    // LEFT HALF: TOP SPEED + AVG SPEED
    const CharmRect& sc = layout_.speedCard;
    const float topDisp = run.imperial ? (run.topSpeedKmh * 0.621371f) : run.topSpeedKmh;
    const float avgDisp = run.imperial ? (effectiveAvgSpeedKmh(run) * 0.621371f) : effectiveAvgSpeedKmh(run);
    const uint16_t heroCol = speedColor(run.topSpeedKmh);
    const char* unitTxt = run.imperial ? "MPH" : "KM/H";

    canvas_->fillRoundRect(sc.x, sc.y, sc.w, sc.h, 18, COL_CARD);
    canvas_->drawRoundRect(sc.x, sc.y, sc.w, sc.h, 18, heroCol);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(sc.x + 12, sc.y + 10);
    canvas_->print("TOP SPD");

    int scaledTop = (int)lroundf(max(0.0f, topDisp) * 10.0f);
    int topWhole = scaledTop / 10;
    int topDec = scaledTop % 10;
    char wholeBuf[8], decBuf[6];
    snprintf(wholeBuf, sizeof(wholeBuf), "%d", topWhole);
    snprintf(decBuf, sizeof(decBuf), ".%d", topDec);

    uint8_t bigSz = (sc.w >= 170 && topWhole < 100) ? 5 : 4;
    int bigY = sc.y + (sc.h >= 176 ? 36 : 32);
    canvas_->setTextSize(bigSz);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(sc.x + 12, bigY);
    canvas_->print(wholeBuf);

    int afterWholeX = sc.x + 12 + (int)strlen(wholeBuf) * 6 * bigSz;
    canvas_->setTextSize(3);
    canvas_->setTextColor(heroCol);
    canvas_->setCursor(afterWholeX + 2, bigY + (bigSz == 5 ? 12 : 6));
    canvas_->print(decBuf);

    int unitY = bigY + bigSz * 8 + 4;
    canvas_->setTextSize(2);
    canvas_->setTextColor(heroCol);
    canvas_->setCursor(sc.x + 12, unitY);
    canvas_->print(unitTxt);

    int barX = sc.x + 12;
    int barW = sc.w - 24;
    int barY = unitY + 20;
    float frac = constrain(run.topSpeedKmh / 90.0f, 0.06f, 1.0f);
    canvas_->fillRoundRect(barX, barY, barW, 9, 4, COL_CARD_HI);
    canvas_->fillRoundRect(barX, barY, max(8, (int)lroundf(barW * frac)), 9, 4, heroCol);

    int avgDivY = sc.y + sc.h - 40;
    canvas_->drawFastHLine(sc.x + 12, avgDivY, sc.w - 24, COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(sc.x + 12, avgDivY + 12);
    canvas_->print("AVG");
    char avgBuf[12];
    snprintf(avgBuf, sizeof(avgBuf), "%.1f", avgDisp);
    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(sc.x + 56, avgDivY + 12);
    canvas_->print(avgBuf);

    // RIGHT HALF: TOE & HEEL MEDIAN EDGE ANGLE + PEAK MARKER LINE (OR GPS RIDE FALLBACK)
    const CharmRect& ec = layout_.edgeCard;
    bool hasEdge = (run.toeEdgeMedDeg > 0.5f || run.heelEdgeMedDeg > 0.5f);
    canvas_->fillRoundRect(ec.x, ec.y, ec.w, ec.h, 18, COL_CARD);
    canvas_->drawRoundRect(ec.x, ec.y, ec.w, ec.h, 18, hasEdge ? COL_TOE : COL_BORDER);

    if (hasEdge) {
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(ec.x + 12, ec.y + 10);
      canvas_->print("EDGE MED");

      const float maxScale = 65.0f;
      int ebX = ec.x + 12;
      int ebW = ec.w - 24;
      int toeRowY = ec.y + (ec.h >= 176 ? 34 : 30);
      int toeBarY = toeRowY + 20;
      int heelRowY = toeBarY + (ec.h >= 176 ? 24 : 19);
      int heelBarY = heelRowY + 20;

      // Toe row
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_TOE);
      canvas_->setCursor(ebX, toeRowY);
      canvas_->print("TOE");
      char toeVal[8];
      snprintf(toeVal, sizeof(toeVal), "%d", (int)lroundf(run.toeEdgeMedDeg));
      int tw = (int)strlen(toeVal) * 12;
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(ebX + ebW - tw - 10, toeRowY);
      canvas_->print(toeVal);
      drawDegreeMark(ebX + ebW - 4, toeRowY + 3, 2, COL_TOE);

      canvas_->fillRoundRect(ebX, toeBarY, ebW, 13, 4, COL_CARD_HI);
      int toeW = max(8, (int)lroundf(constrain(run.toeEdgeMedDeg / maxScale, 0.0f, 1.0f) * ebW));
      canvas_->fillRoundRect(ebX, toeBarY, toeW, 13, 4, COL_TOE);

      // Heel row
      canvas_->setTextColor(COL_HEEL);
      canvas_->setCursor(ebX, heelRowY);
      canvas_->print("HEEL");
      char heelVal[8];
      snprintf(heelVal, sizeof(heelVal), "%d", (int)lroundf(run.heelEdgeMedDeg));
      int hw = (int)strlen(heelVal) * 12;
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(ebX + ebW - hw - 10, heelRowY);
      canvas_->print(heelVal);
      drawDegreeMark(ebX + ebW - 4, heelRowY + 3, 2, COL_HEEL);

      canvas_->fillRoundRect(ebX, heelBarY, ebW, 13, 4, COL_CARD_HI);
      int heelW = max(8, (int)lroundf(constrain(run.heelEdgeMedDeg / maxScale, 0.0f, 1.0f) * ebW));
      canvas_->fillRoundRect(ebX, heelBarY, heelW, 13, 4, COL_HEEL);

      // Vertical PEAK marker line spanning both bars
      if (run.peakEdgeDeg > 1.0f) {
        int pkX = ebX + (int)lroundf(constrain(run.peakEdgeDeg / maxScale, 0.05f, 0.98f) * ebW);
        canvas_->drawFastVLine(pkX, toeBarY - 3, (heelBarY + 16) - (toeBarY - 3), COL_AMBER);
        canvas_->drawFastVLine(pkX + 1, toeBarY - 3, (heelBarY + 16) - (toeBarY - 3), COL_AMBER);
        canvas_->fillTriangle(pkX - 3, toeBarY - 6, pkX + 4, toeBarY - 6, pkX, toeBarY - 1, COL_AMBER);
      }

      int pkDivY = ec.y + ec.h - 40;
      canvas_->drawFastHLine(ebX, pkDivY, ebW, COL_BORDER);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_AMBER);
      canvas_->setCursor(ebX, pkDivY + 12);
      canvas_->print("PEAK");
      char pkVal[8];
      snprintf(pkVal, sizeof(pkVal), "%d", (int)lroundf(run.peakEdgeDeg));
      int pw = (int)strlen(pkVal) * 12;
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(ebX + ebW - pw - 10, pkDivY + 12);
      canvas_->print(pkVal);
      drawDegreeMark(ebX + ebW - 4, pkDivY + 15, 2, COL_AMBER);
    } else {
      // Honest phone-only GPS fallback when no board pods were worn
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_TOE);
      canvas_->setCursor(ec.x + 12, ec.y + 10);
      canvas_->print("GPS RIDE");

      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(ec.x + 12, ec.y + 38);
      canvas_->print("TIME");
      char durBuf[14];
      uint16_t mins = run.durSec / 60;
      uint16_t secs = run.durSec % 60;
      if (mins > 0) snprintf(durBuf, sizeof(durBuf), "%um%02us", mins, secs);
      else snprintf(durBuf, sizeof(durBuf), "%us", secs);
      canvas_->setTextSize(3);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(ec.x + 12, ec.y + 58);
      canvas_->print(durBuf);

      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(ec.x + 12, ec.y + 96);
      canvas_->print("DIST");
      char distBuf[14];
      if (run.imperial) {
        snprintf(distBuf, sizeof(distBuf), "%.1fmi", run.distM / 1609.34f);
      } else {
        snprintf(distBuf, sizeof(distBuf), "%.1fkm", run.distM / 1000.0f);
      }
      canvas_->setTextColor(COL_EMERALD);
      canvas_->setCursor(ec.x + 12, ec.y + 116);
      canvas_->print(distBuf);

      canvas_->setTextColor(COL_DIM);
      canvas_->setCursor(ec.x + 12, ec.y + ec.h - 26);
      canvas_->print("NO PODS");
    }

    // Bottom 3 stat tiles
    char vals[3][16];
    const char* labels[3] = {"TURNS", run.imperial ? "VERT FT" : "VERT M", "PEAK G"};
    uint16_t accents[3] = {COL_TOE, COL_EMERALD, COL_HEEL};
    if (run.turnCount > 0) snprintf(vals[0], sizeof(vals[0]), "%u", run.turnCount);
    else strlcpy(vals[0], "--", sizeof(vals[0]));
    if (run.dropM > 0) {
      snprintf(vals[1], sizeof(vals[1]), "%u",
               run.imperial ? (unsigned)lroundf(run.dropM * 3.28084f) : run.dropM);
    } else {
      strlcpy(vals[1], "--", sizeof(vals[1]));
    }
    if (run.peakG > 0.1f) snprintf(vals[2], sizeof(vals[2]), "%.1fG", run.peakG);
    else strlcpy(vals[2], "--", sizeof(vals[2]));

    for (int i = 0; i < 3; i++) {
      int tx = layout_.tileXs[i];
      canvas_->fillRoundRect(tx, layout_.tileY, layout_.tileW, layout_.tileH, 16, COL_CARD);
      canvas_->drawRoundRect(tx, layout_.tileY, layout_.tileW, layout_.tileH, 16, COL_BORDER);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(tx + 10, layout_.tileY + 11);
      canvas_->print(labels[i]);
      canvas_->setTextSize(layout_.w <= 380 || layout_.isRound ? 2 : 3);
      canvas_->setTextColor(accents[i]);
      canvas_->setCursor(tx + 10, layout_.tileY + (layout_.tileH >= 72 ? 38 : 36));
      canvas_->print(vals[i]);
    }

    // Speak button
    const CharmRect& sb = layout_.speakBtn;
    bool muted = (settings.audioMode == AUDIO_MODE_MUTE || settings.volumePct == 0);
    uint16_t btnBg = speaking ? COL_EMERALD_DK : COL_CARD_HI;
    uint16_t btnBorder = speaking ? COL_EMERALD : (muted ? COL_RED : COL_TOE);
    int btnMidY = sb.y + sb.h / 2;
    canvas_->fillRoundRect(sb.x, sb.y, sb.w, sb.h, 24, btnBg);
    canvas_->drawRoundRect(sb.x, sb.y, sb.w, sb.h, 24, btnBorder);

    if (speaking) {
      int base = 10 + (audioLevel / 4);
      int eqStartX = sb.x + 24;
      for (int i = 0; i < 6; i++) {
        int h = constrain(base + ((i % 2 == 0) ? 10 : -4) + (int)((millis() / 60 + i * 7) % 14), 8, sb.h - 24);
        canvas_->fillRoundRect(eqStartX + i * 14, btnMidY - h / 2, 8, h, 4, COL_EMERALD);
      }
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(eqStartX + 94, btnMidY - 8);
      canvas_->print("SPEAKING");
    } else {
      int iconCx = sb.x + 36;
      canvas_->fillCircle(iconCx, btnMidY, 17, muted ? COL_RED : COL_EMERALD);
      canvas_->fillTriangle(iconCx - 6, btnMidY - 8, iconCx - 6, btnMidY + 8, iconCx + 9, btnMidY, COL_BLACK);
      uint8_t ts = sb.w < 300 ? 2 : 3;
      canvas_->setTextSize(ts);
      canvas_->setTextColor(COL_WHITE);
      int tx = iconCx + (ts == 3 ? 30 : 26);
      canvas_->setCursor(tx, btnMidY - (ts == 3 ? 11 : 7));
      canvas_->print(muted ? "MUTED" : "TAP TO SPEAK");
    }
  }

  // SCREEN 1: TURN SHAPE / 64-POINT CORRIDOR-DETRENDED + IMU-FUSED SNOW TRACK
  void drawSnowTrackPage(const CharmRunData& run, TrackLensMode lens) {
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(layout_.headerTitleX, layout_.headerTitleY);
    canvas_->print(layout_.w <= 380 ? "TURNS" : "TURN SHAPE");

    const CharmRect& sb = layout_.srcBadge;
    const char* srcTxt = run.trackImuFused ? "G+I" : "GPS";
    if (sb.w >= 80 && run.trackImuFused) srcTxt = "GPS+IMU";
    uint16_t srcCol = run.trackImuFused ? COL_EMERALD : COL_TOE;
    canvas_->fillRoundRect(sb.x, sb.y, sb.w, sb.h, 10, COL_CARD);
    canvas_->drawRoundRect(sb.x, sb.y, sb.w, sb.h, 10, srcCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(srcCol);
    int sw = (int)strlen(srcTxt) * 12;
    canvas_->setCursor(sb.x + (sb.w - sw) / 2, sb.y + (sb.h - 14) / 2);
    canvas_->print(srcTxt);

    const CharmRect& lp = layout_.lensPill;
    const char* lensTxt = (lens == LENS_SPEED) ? "SPEED HEAT" : "TOE / HEEL";
    if (lp.w < 142) lensTxt = (lens == LENS_SPEED) ? "SPEED" : "TOE/HEEL";
    canvas_->fillRoundRect(lp.x, lp.y, lp.w, lp.h, 14, COL_CARD_HI);
    canvas_->drawRoundRect(lp.x, lp.y, lp.w, lp.h, 14, (lens == LENS_SPEED) ? COL_HEEL : COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(lp.x + (lp.w - (int)strlen(lensTxt) * 12) / 2, lp.y + (lp.h - 14) / 2);
    canvas_->print(lensTxt);

    const CharmRect& mb = layout_.mapBox;
    canvas_->fillRoundRect(mb.x, mb.y, mb.w, mb.h, 22, COL_CARD);
    canvas_->drawRoundRect(mb.x, mb.y, mb.w, mb.h, 22, COL_BORDER);

    // Subtle fall-line guide dots
    int midX = mb.x + mb.w / 2;
    for (int gy = mb.y + 20; gy < mb.y + mb.h - 18; gy += 12) {
      canvas_->drawPixel(midX, gy, COL_DIM);
    }

    if (run.trackLen >= 2) {
      int peakIdx = 0;
      uint16_t peakSpd = 0;
      for (uint8_t i = 0; i < run.trackLen; i++) {
        if (run.track[i].speedKmh > peakSpd) {
          peakSpd = run.track[i].speedKmh;
          peakIdx = i;
        }
      }

      auto mapX = [&](uint16_t nx) -> int { return mb.x + 24 + (int)((nx * (mb.w - 48)) / 1000); };
      auto mapY = [&](uint16_t ny) -> int { return mb.y + 20 + (int)((ny * (mb.h - 40)) / 1000); };

      for (uint8_t i = 0; i + 1 < run.trackLen; i++) {
        int x0 = mapX(run.track[i].x), y0 = mapY(run.track[i].y);
        int x1 = mapX(run.track[i + 1].x), y1 = mapY(run.track[i + 1].y);

        uint16_t segCol;
        if (lens == LENS_SPEED) {
          segCol = speedColor(run.track[i].speedKmh);
        } else {
          bool isToe = (x1 >= x0);
          if (run.turnLen > 0) {
            uint8_t ti = (uint8_t)((i * run.turnLen) / run.trackLen);
            char k = run.turnKinds[min<uint8_t>(ti, run.turnLen - 1)];
            if (k == 'T' || k == 't' || k == 'L') isToe = true;
            else if (k == 'H' || k == 'h' || k == 'R') isToe = false;
          }
          segCol = isToe ? COL_TOE : COL_HEEL;
        }

        for (int ox = -2; ox <= 2; ox++) {
          for (int oy = -1; oy <= 1; oy++) {
            canvas_->drawLine(x0 + ox, y0 + oy, x1 + ox, y1 + oy, segCol);
          }
        }
      }

      canvas_->fillCircle(mapX(run.track[0].x), mapY(run.track[0].y), 7, COL_EMERALD);
      canvas_->fillCircle(mapX(run.track[run.trackLen - 1].x), mapY(run.track[run.trackLen - 1].y), 7, COL_WHITE);

      int px = mapX(run.track[peakIdx].x);
      int py = mapY(run.track[peakIdx].y);
      int pulseR = 11 + (int)((millis() / 90) % 6);
      canvas_->drawCircle(px, py, pulseR, COL_RED);
      canvas_->fillCircle(px, py, 7, COL_RED);
      canvas_->fillCircle(px, py, 3, COL_WHITE);

      char apexTxt[20];
      float spd = run.imperial ? (run.topSpeedKmh * 0.621371f) : run.topSpeedKmh;
      snprintf(apexTxt, sizeof(apexTxt), "MAX %.0f", spd);
      int lx = constrain(px + 14, mb.x + 12, mb.x + mb.w - 102);
      int ly = constrain(py - 12, mb.y + 12, mb.y + mb.h - 28);
      canvas_->fillRoundRect(lx - 4, ly - 4, 92, 24, 8, COL_BLACK);
      canvas_->drawRoundRect(lx - 4, ly - 4, 92, 24, 8, COL_RED);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(lx + 2, ly);
      canvas_->print(apexTxt);
    }

    const CharmRect& lb = layout_.legendBox;
    int ly = lb.y + lb.h / 2;
    canvas_->fillRoundRect(lb.x, lb.y, lb.w, lb.h, 16, COL_CARD);
    canvas_->setTextSize(2);
    if (lens == LENS_SPEED) {
      int step = lb.w / 3;
      canvas_->fillCircle(lb.x + 16, ly, 5, COL_TOE);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(lb.x + 26, ly - 7);
      canvas_->print("CRUISE");
      canvas_->fillCircle(lb.x + step + 16, ly, 5, COL_HEEL);
      canvas_->setCursor(lb.x + step + 26, ly - 7);
      canvas_->print("FAST");
      canvas_->fillCircle(lb.x + step * 2 + 12, ly, 5, COL_RED);
      canvas_->setCursor(lb.x + step * 2 + 22, ly - 7);
      canvas_->print("APEX");
    } else {
      char toeBuf[20], heelBuf[20];
      snprintf(toeBuf, sizeof(toeBuf), "TOE %u", run.toeCount);
      snprintf(heelBuf, sizeof(heelBuf), "HEEL %u", run.heelCount);
      canvas_->fillCircle(lb.x + 20, ly, 5, COL_TOE);
      canvas_->setTextColor(COL_TOE);
      canvas_->setCursor(lb.x + 32, ly - 7);
      canvas_->print(toeBuf);
      canvas_->fillCircle(lb.x + lb.w / 2 + 12, ly, 5, COL_HEEL);
      canvas_->setTextColor(COL_HEEL);
      canvas_->setCursor(lb.x + lb.w / 2 + 24, ly - 7);
      canvas_->print(heelBuf);
    }
  }

  // SCREEN 2: HOW TO MOVE — DURATION-WEIGHTED VARIABLE-WIDTH BARS + SCROLLABLE COACH CUE
  void drawMoveGraphPage(const CharmRunData& run, uint8_t coachScrollLine) {
    RunCoachInsight insight = analyzeRunCoaching(
        run, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(layout_.headerTitleX, layout_.headerTitleY);
    canvas_->print("HOW TO MOVE");

    const CharmRect& sp = layout_.symPill;
    bool hasTurns = run.turnLen > 0;
    char symTxt[20];
    if (hasTurns) snprintf(symTxt, sizeof(symTxt), "SYM %d%%", insight.symmetryPct);
    else strlcpy(symTxt, "GPS ONLY", sizeof(symTxt));
    uint16_t symCol = !hasTurns ? COL_DIM : (insight.symmetryPct >= 82 ? COL_EMERALD : COL_AMBER);
    canvas_->fillRoundRect(sp.x, sp.y, sp.w, sp.h, 14, COL_CARD_HI);
    canvas_->drawRoundRect(sp.x, sp.y, sp.w, sp.h, 14, symCol);
    canvas_->setTextColor(symCol);
    canvas_->setCursor(sp.x + (sp.w - (int)strlen(symTxt) * 12) / 2, sp.y + (sp.h - 14) / 2);
    canvas_->print(symTxt);

    const CharmRect& cb = layout_.chartBox;
    const int midY = cb.y + cb.h / 2;
    canvas_->fillRoundRect(cb.x, cb.y, cb.w, cb.h, 22, COL_CARD);
    canvas_->drawRoundRect(cb.x, cb.y, cb.w, cb.h, 22, COL_BORDER);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_TOE);
    canvas_->setCursor(cb.x + 14, cb.y + 10);
    char toeLbl[24];
    if (hasTurns) snprintf(toeLbl, sizeof(toeLbl), "TOE %.1fG", insight.toeAvgG);
    else strlcpy(toeLbl, "TOE --", sizeof(toeLbl));
    canvas_->print(toeLbl);

    canvas_->setTextColor(COL_HEEL);
    canvas_->setCursor(cb.x + 14, cb.y + cb.h - 24);
    char heelLbl[24];
    if (hasTurns) snprintf(heelLbl, sizeof(heelLbl), "HEEL %.1fG", insight.heelAvgG);
    else strlcpy(heelLbl, "HEEL --", sizeof(heelLbl));
    canvas_->print(heelLbl);

    char chatLbl[20];
    if (run.chatterG > 0.01f) snprintf(chatLbl, sizeof(chatLbl), "CHAT %.2fG", run.chatterG);
    else strlcpy(chatLbl, "NO PODS", sizeof(chatLbl));
    canvas_->setTextColor(run.chatterG <= 0.35f ? COL_EMERALD : COL_AMBER);
    canvas_->setCursor(cb.x + cb.w - (int)strlen(chatLbl) * 12 - 14, cb.y + 10);
    canvas_->print(chatLbl);

    canvas_->setTextSize(1);
    canvas_->setTextColor(COL_DIM);
    const char* wHint = "WIDTH = TURN TIME";
    canvas_->setCursor(cb.x + cb.w - (int)strlen(wHint) * 6 - 14, cb.y + cb.h - 16);
    canvas_->print(wHint);

    canvas_->drawFastHLine(cb.x + 14, midY, cb.w - 28, COL_DIM);

    uint8_t count = min<uint8_t>(run.turnLen, 36);
    if (count > 0) {
      uint32_t totalDur = 0;
      for (uint8_t i = 0; i < count; i++) {
        uint8_t d = run.turnDurs10[i];
        totalDur += (d >= 4 ? d : 20);
      }
      if (totalDur == 0) totalDur = count * 20;

      int availW = cb.w - 32;
      float gap = (count > 24) ? 1.5f : 2.5f;
      float usableW = max((float)count * 3.0f, (float)availW - gap * (float)(count - 1));
      float curX = (float)(cb.x + 16);
      float rightEdge = (float)(cb.x + cb.w - 16);

      for (uint8_t i = 0; i < count; i++) {
        uint8_t d = run.turnDurs10[i];
        float dur = (float)(d >= 4 ? d : 20);
        float rawW = (usableW * dur) / (float)totalDur;
        int barW = max(3, (int)lroundf(rawW));
        int x = (int)lroundf(curX);
        if (x + barW > (int)rightEdge) barW = max(2, (int)rightEdge - x);
        if (x >= (int)rightEdge) break;

        char k = run.turnKinds[i];
        float g = run.turnLoads10[i] / 10.0f;
        int h = constrain((int)((g / 2.8f) * layout_.maxBarH), 8, layout_.maxBarH);
        bool isToe = (k == 'T' || k == 't' || k == 'L');
        bool isSwitch = (k == 't' || k == 'h');
        uint16_t col = isSwitch ? COL_SWITCH : (isToe ? COL_TOE : COL_HEEL);
        if (isToe) {
          canvas_->fillRoundRect(x, midY - h - 2, barW, h, 2, col);
        } else {
          canvas_->fillRoundRect(x, midY + 3, barW, h, 2, col);
        }
        curX += rawW + gap;
      }
    }

    // Scrollable Multi-Sentence COACH CUE Card
    const CharmRect& cc = layout_.coachCard;
    canvas_->fillRoundRect(cc.x, cc.y, cc.w, cc.h, 20, COL_CARD_HI);
    canvas_->drawRoundRect(cc.x, cc.y, cc.w, cc.h, 20, symCol);

    char fullCoach[MAX_COACH_TEXT];
    buildDefaultCoachText(run, insight, fullCoach, sizeof(fullCoach));
    CoachWrappedLines wrapped = wrapCoachText(fullCoach, layout_.coachLineChars);
    uint8_t vis = layout_.coachVisLines;
    uint8_t maxOff = (wrapped.count > vis) ? (wrapped.count - vis) : 0;
    uint8_t off = min<uint8_t>(coachScrollLine, maxOff);

    canvas_->setTextSize(2);
    canvas_->setTextColor(symCol);
    canvas_->setCursor(cc.x + 14, cc.y + 12);
    canvas_->print("COACH CUE");

    char pgBuf[16];
    if (maxOff > 0) {
      uint8_t totalPg = (wrapped.count + 1) / 2;
      uint8_t curPg = min<uint8_t>(totalPg, (off / 2) + 1);
      snprintf(pgBuf, sizeof(pgBuf), "%u/%u TAP", curPg, totalPg);
    } else {
      strlcpy(pgBuf, "1/1", sizeof(pgBuf));
    }
    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(cc.x + cc.w - (int)strlen(pgBuf) * 12 - 14, cc.y + 12);
    canvas_->print(pgBuf);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    int lineStartY = cc.y + 38;
    int lineStepY = (cc.h >= 136) ? 24 : 22;
    for (uint8_t r = 0; r < vis && (off + r) < wrapped.count; r++) {
      canvas_->setCursor(cc.x + 14, lineStartY + r * lineStepY);
      canvas_->print(wrapped.lines[off + r]);
    }

    // Right-edge scroll thumb
    if (maxOff > 0) {
      int tx = cc.x + cc.w - 10;
      int ty = cc.y + 38;
      int th = cc.h - 50;
      canvas_->fillRoundRect(tx, ty, 5, th, 2, COL_BLACK);
      int thumbH = max(18, (int)((vis * th) / max<uint8_t>(1, wrapped.count)));
      int thumbY = ty + (int)((off * (th - thumbH)) / maxOff);
      canvas_->fillRoundRect(tx, thumbY, 5, thumbH, 2, COL_EMERALD);
    }
  }

  // SCREEN 3: GLOVE CONTROL (2.0s HOLD RING + VOLUME/MODE + WAKE/FLIP + BRIGHTNESS)
  void drawGloveControlPage(
      const CharmRecState& rec,
      const CharmHwStatus& hw,
      const CharmSettings& settings,
      uint8_t runCount,
      uint32_t holdMs) {
    const char* stLabel = "PHONE IDLE";
    uint16_t stCol = COL_MUTED;
    if (rec.status == REC_RECORDING) {
      stLabel = "RECORDING LIVE";
      stCol = COL_RED;
    } else if (rec.status == REC_PAUSED) {
      stLabel = "RIDE PAUSED";
      stCol = COL_AMBER;
    } else if (rec.status == REC_LIFT) {
      stLabel = "ON CHAIRLIFT";
      stCol = COL_TOE;
    }
    const CharmRect& rc = layout_.recCard;
    canvas_->fillRoundRect(rc.x, rc.y, rc.w, rc.h, 16, COL_CARD);
    canvas_->drawRoundRect(rc.x, rc.y, rc.w, rc.h, 16, stCol);
    canvas_->fillCircle(rc.x + 22, rc.y + rc.h / 2, 7, stCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(rc.x + 40, rc.y + (rc.h - 14) / 2);
    canvas_->print(stLabel);

    // Left: 2.0s Hold Safety Ring
    const int ringCx = layout_.ringCx, ringCy = layout_.ringCy;
    const float holdFrac = constrain((float)holdMs / 2000.0f, 0.0f, 1.0f);
    canvas_->fillCircle(ringCx, ringCy, layout_.ringRInner + 6, holdMs > 0 ? COL_RED_DK : COL_CARD);
    drawArcBand(ringCx, ringCy, layout_.ringROuter, layout_.ringRInner, -90.0f, 270.0f, COL_BORDER);
    if (holdFrac > 0.01f) {
      drawArcBand(ringCx, ringCy, layout_.ringROuter, layout_.ringRInner, -90.0f, -90.0f + holdFrac * 360.0f, COL_EMERALD);
    }
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(ringCx - 54, ringCy - 18);
    canvas_->print("HOLD 2.0s");
    canvas_->setTextColor(COL_EMERALD);
    const char* actLabel = (rec.status == REC_RECORDING)
                               ? "PAUSE"
                               : (rec.status == REC_PAUSED ? "RESUME" : "SPEAK");
    int aW = (int)strlen(actLabel) * 12;
    canvas_->setCursor(ringCx - aW / 2, ringCy + 6);
    canvas_->print(actLabel);

    // Right: Glove-Sized Volume + Audio Mode Stack (replaces IMU 6AX)
    const CharmRect& vu = layout_.volUpBtn;
    canvas_->fillRoundRect(vu.x, vu.y, vu.w, vu.h, 14, COL_CARD_HI);
    canvas_->drawRoundRect(vu.x, vu.y, vu.w, vu.h, 14, COL_EMERALD);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    const char* vuTxt = "VOL +";
    canvas_->setCursor(vu.x + (vu.w - (int)strlen(vuTxt) * 12) / 2, vu.y + (vu.h - 14) / 2);
    canvas_->print(vuTxt);

    const CharmRect& vm = layout_.volModeBtn;
    uint16_t modeCol = (settings.audioMode == AUDIO_MODE_MUTE || settings.volumePct == 0)
                           ? COL_RED
                           : (settings.audioMode == AUDIO_MODE_CHIME ? COL_AMBER : COL_TOE);
    canvas_->fillRoundRect(vm.x, vm.y, vm.w, vm.h, 14, COL_CARD);
    canvas_->drawRoundRect(vm.x, vm.y, vm.w, vm.h, 14, modeCol);
    char vmTxt[16];
    if (settings.audioMode == AUDIO_MODE_MUTE || settings.volumePct == 0) {
      strlcpy(vmTxt, "MUTED", sizeof(vmTxt));
    } else if (settings.audioMode == AUDIO_MODE_CHIME) {
      snprintf(vmTxt, sizeof(vmTxt), "CHM %u%%", settings.volumePct);
    } else {
      snprintf(vmTxt, sizeof(vmTxt), "VOL %u%%", settings.volumePct);
    }
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(vm.x + (vm.w - (int)strlen(vmTxt) * 12) / 2, vm.y + 10);
    canvas_->print(vmTxt);

    // 5-bar segmented volume indicator
    int filled = (settings.audioMode == AUDIO_MODE_MUTE || settings.volumePct == 0)
                     ? 0
                     : (int)ceilf((float)settings.volumePct / 20.0f);
    int segGap = 6;
    int segW = (vm.w - 24 - segGap * 4) / 5;
    for (int b = 0; b < 5; b++) {
      int bx = vm.x + 12 + b * (segW + segGap);
      canvas_->fillRoundRect(bx, vm.y + vm.h - 18, segW, 9, 3, b < filled ? modeCol : COL_CARD_HI);
    }

    const CharmRect& vd = layout_.volDownBtn;
    canvas_->fillRoundRect(vd.x, vd.y, vd.w, vd.h, 14, COL_CARD_HI);
    canvas_->drawRoundRect(vd.x, vd.y, vd.w, vd.h, 14, COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    const char* vdTxt = "VOL -";
    canvas_->setCursor(vd.x + (vd.w - (int)strlen(vdTxt) * 12) / 2, vd.y + (vd.h - 14) / 2);
    canvas_->print(vdTxt);

    // Wake+Auto-Flip toggle, Offline/Online Coach toggle & Sun/Dim brightness toggle
    const CharmRect& lc = layout_.liftCard;
    canvas_->fillRoundRect(lc.x, lc.y, lc.w, lc.h, 14, COL_CARD);
    canvas_->drawRoundRect(lc.x, lc.y, lc.w, lc.h, 14, settings.wakeAndFlip ? COL_EMERALD : COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(settings.wakeAndFlip ? COL_EMERALD : COL_DIM);
    const char* wkTxt = settings.wakeAndFlip ? "FLP ON" : "FLP OFF";
    canvas_->setCursor(lc.x + (lc.w - (int)strlen(wkTxt) * 12) / 2, lc.y + (lc.h - 14) / 2);
    canvas_->print(wkTxt);

    const CharmRect& nc = layout_.netCard;
    canvas_->fillRoundRect(nc.x, nc.y, nc.w, nc.h, 14, settings.onlineCoach ? COL_CARD_HI : COL_CARD);
    canvas_->drawRoundRect(nc.x, nc.y, nc.w, nc.h, 14, settings.onlineCoach ? COL_SWITCH : COL_EMERALD);
    canvas_->setTextSize(2);
    canvas_->setTextColor(settings.onlineCoach ? COL_SWITCH : COL_EMERALD);
    const char* netTxt = settings.onlineCoach ? "ONLINE" : "OFFLINE";
    canvas_->setCursor(nc.x + (nc.w - (int)strlen(netTxt) * 12) / 2, nc.y + (nc.h - 14) / 2);
    canvas_->print(netTxt);

    const CharmRect& bc = layout_.brightCard;
    canvas_->fillRoundRect(bc.x, bc.y, bc.w, bc.h, 14, COL_CARD);
    canvas_->drawRoundRect(bc.x, bc.y, bc.w, bc.h, 14, settings.dimMode ? COL_AMBER : COL_TOE);
    canvas_->setTextColor(settings.dimMode ? COL_AMBER : COL_TOE);
    const char* brTxt = settings.dimMode ? "DIM" : "SUN";
    canvas_->setCursor(bc.x + (bc.w - (int)strlen(brTxt) * 12) / 2, bc.y + (bc.h - 14) / 2);
    canvas_->print(brTxt);

    // Footer credit + live PMU voltage/state + NVS saved runs counter (pure ASCII, no CP437 corruption)
    const CharmRect& cr = layout_.creditCard;
    canvas_->fillRoundRect(cr.x, cr.y, cr.w, cr.h, 18, COL_CARD_HI);
    canvas_->drawRoundRect(cr.x, cr.y, cr.w, cr.h, 18, COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(cr.x + 14, cr.y + 10);
    char verBuf[32];
    snprintf(verBuf, sizeof(verBuf), "CHARM v" CHARM_FW_VERSION "  %u/5", (unsigned)runCount);
    canvas_->print(verBuf);

    char pwrBuf[32];
    uint16_t pwrCol = COL_WHITE;
    if (!hw.battConnected) {
      strlcpy(pwrBuf, hw.usbVbus ? "NO BATT  USB" : "NO BATT", sizeof(pwrBuf));
      pwrCol = COL_AMBER;
    } else if (hw.charging) {
      float v = hw.battMv / 1000.0f;
      const char* st = chargerStatusLabel(hw.chargerStatus);
      char stUp[6];
      size_t k = 0;
      for (; st[k] && k + 1 < sizeof(stUp); k++) stUp[k] = (char)toupper(st[k]);
      stUp[k] = '\0';
      snprintf(pwrBuf, sizeof(pwrBuf), "%.2fV %s %umA", v, stUp, (unsigned)hw.ichgMa);
      pwrCol = COL_AMBER;
    } else if (hw.usbVbus && hw.chargerStatus == 4) {
      snprintf(pwrBuf, sizeof(pwrBuf), "%.2fV FULL USB", hw.battMv / 1000.0f);
      pwrCol = COL_EMERALD;
    } else if (hw.usbVbus) {
      snprintf(pwrBuf, sizeof(pwrBuf), "%.2fV USB STOP", hw.battMv / 1000.0f);
      pwrCol = COL_RED;
    } else {
      snprintf(pwrBuf, sizeof(pwrBuf), "%.2fV ON BATT", hw.battMv / 1000.0f);
      pwrCol = hw.batteryPct > 25 ? COL_TOE : COL_RED;
    }
    canvas_->setTextColor(pwrCol);
    canvas_->setCursor(cr.x + 14, cr.y + (cr.h >= 78 ? 34 : 30));
    canvas_->print(pwrBuf);

    canvas_->setTextSize(1);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(cr.x + 14, cr.y + cr.h - (cr.h >= 78 ? 16 : 14));
    canvas_->print(cr.w < 300 ? "Thx Paul O'Brien / PWR 2.5s" : "Thx Paul O'Brien - PWR 2.5s OFF");
  }

  // SCREEN 4: DUAL-MIC CHAIRLIFT VOICE MEMO + 5s QUICK-TAGS + OFFLINE ASK COACH
  void drawVoiceCoachPage(
      const CharmHwStatus& hw,
      const CharmSettings& settings,
      const CharmVoiceUiState& voice,
      bool speaking,
      uint8_t audioLevel) {
    const bool coachMode = (voice.mode == VOICE_MODE_COACH);
    const uint16_t modeAccent = coachMode ? COL_SWITCH : COL_EMERALD;

    // Top-left 2-tab segmented switcher: [ MEMO | COACH ]
    const CharmRect& mp = layout_.voiceModePill;
    const CharmRect memoTab = layout_.memoTabRect();
    const CharmRect coachTab = layout_.coachTabRect();
    canvas_->fillRoundRect(mp.x, mp.y, mp.w, mp.h, 14, COL_CARD);
    canvas_->drawRoundRect(mp.x, mp.y, mp.w, mp.h, 14, COL_BORDER);
    if (!coachMode) {
      canvas_->fillRoundRect(memoTab.x + 2, memoTab.y + 2, memoTab.w - 3, memoTab.h - 4, 12, COL_EMERALD_DK);
      canvas_->drawRoundRect(memoTab.x + 2, memoTab.y + 2, memoTab.w - 3, memoTab.h - 4, 12, COL_EMERALD);
    } else {
      canvas_->fillRoundRect(coachTab.x + 1, coachTab.y + 2, coachTab.w - 3, coachTab.h - 4, 12, COL_CARD_HI);
      canvas_->drawRoundRect(coachTab.x + 1, coachTab.y + 2, coachTab.w - 3, coachTab.h - 4, 12, COL_SWITCH);
    }
    canvas_->setTextSize(2);
    const char* memoTxt = "MEMO";
    canvas_->setTextColor(!coachMode ? COL_WHITE : COL_MUTED);
    canvas_->setCursor(
        memoTab.x + (memoTab.w - (int)strlen(memoTxt) * 12) / 2,
        memoTab.y + (memoTab.h - 14) / 2);
    canvas_->print(memoTxt);

    const char* coachTxt = "COACH";
    canvas_->setTextColor(coachMode ? COL_SWITCH : COL_MUTED);
    canvas_->setCursor(
        coachTab.x + (coachTab.w - (int)strlen(coachTxt) * 12) / 2,
        coachTab.y + (coachTab.h - 14) / 2);
    canvas_->print(coachTxt);

    // Top-right storage & offline queue pill (tappable to re-probe MicroSD)
    const CharmRect& sp = layout_.storagePill;
    char stTxt[20];
    uint16_t stCol = hw.sdOk ? COL_EMERALD : COL_TOE;
    if (voice.syncing) {
      snprintf(stTxt, sizeof(stTxt), "SYNC %u%%", (unsigned)voice.syncPct);
      stCol = COL_AMBER;
    } else if (voice.unsyncedCount > 0) {
      snprintf(stTxt, sizeof(stTxt), "%s Q:%u", hw.sdOk ? "SD" : "FL", (unsigned)voice.unsyncedCount);
      stCol = COL_AMBER;
    } else if (hw.sdOk) {
      strlcpy(stTxt, sp.w >= 160 ? "SD VAULT" : "SD OK", sizeof(stTxt));
      stCol = COL_EMERALD;
    } else {
      unsigned freeMb = (unsigned)((hw.lfsFreeKb + 512U) / 1024U);
      snprintf(stTxt, sizeof(stTxt), "%uM FLASH", freeMb);
      stCol = COL_TOE;
    }
    canvas_->fillRoundRect(sp.x, sp.y, sp.w, sp.h, 14, COL_CARD);
    canvas_->drawRoundRect(sp.x, sp.y, sp.w, sp.h, 14, stCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(stCol);
    canvas_->setCursor(sp.x + (sp.w - (int)strlen(stTxt) * 12) / 2, sp.y + (sp.h - 14) / 2);
    canvas_->print(stTxt);

    // Tier 2: 5-second post-memo 2x2 glove Quick-Tag overlay
    if (voice.showQuickTags && !voice.recording) {
      int barX = layout_.qtagRects[0].x;
      int barW = (layout_.qtagRects[1].x + layout_.qtagRects[1].w) - barX;
      int barY = mp.y + mp.h + 5;
      float frac = constrain((float)voice.quickTagRemainMs / 5000.0f, 0.0f, 1.0f);
      canvas_->fillRoundRect(barX, barY, barW, 7, 3, COL_CARD_HI);
      canvas_->fillRoundRect(barX, barY, max(6, (int)lroundf(barW * frac)), 7, 3, COL_EMERALD);

      static const char* kTagNames[4] = {"SNOW", "CARVE", "GEAR", "LINE"};
      static const char* kTagSubs[4] = {"CONDITION", "TURN TECH", "BOARD/SET", "TRAIL/RUN"};
      const uint16_t kTagCols[4] = {COL_TOE, COL_EMERALD, COL_AMBER, COL_HEEL};
      for (int i = 0; i < 4; i++) {
        const CharmRect& qr = layout_.qtagRects[i];
        canvas_->fillRoundRect(qr.x, qr.y, qr.w, qr.h, 18, COL_CARD_HI);
        canvas_->drawRoundRect(qr.x, qr.y, qr.w, qr.h, 18, kTagCols[i]);
        canvas_->setTextSize(3);
        canvas_->setTextColor(kTagCols[i]);
        int tw = (int)strlen(kTagNames[i]) * 18;
        canvas_->setCursor(qr.x + (qr.w - tw) / 2, qr.y + qr.h / 2 - 20);
        canvas_->print(kTagNames[i]);
        canvas_->setTextSize(2);
        canvas_->setTextColor(COL_MUTED);
        int sw = (int)strlen(kTagSubs[i]) * 12;
        canvas_->setCursor(qr.x + (qr.w - sw) / 2, qr.y + qr.h / 2 + 12);
        canvas_->print(kTagSubs[i]);
      }

      const CharmRect& rb = layout_.replayBtn;
      canvas_->fillRoundRect(rb.x, rb.y, rb.w, rb.h, 22, COL_CARD);
      canvas_->drawRoundRect(rb.x, rb.y, rb.w, rb.h, 22, COL_BORDER);
      char skipBuf[28];
      snprintf(skipBuf, sizeof(skipBuf), "SAVED %us - TAP TAG", (unsigned)voice.lastMemoDurSec);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(rb.x + (rb.w - (int)strlen(skipBuf) * 12) / 2, rb.y + (rb.h - 14) / 2);
      canvas_->print(skipBuf);
      return;
    }

    // Center area: Ask Coach reply card (when populated) OR giant glove mic puck
    const bool showCoachCard = coachMode && !voice.recording && (voice.coachReply[0] != '\0');
    if (showCoachCard) {
      const CharmRect& cb = layout_.coachReplyBox;
      canvas_->fillRoundRect(cb.x, cb.y, cb.w, cb.h, 20, COL_CARD_HI);
      canvas_->drawRoundRect(cb.x, cb.y, cb.w, cb.h, 20, COL_SWITCH);

      const CharmRect micBtn = layout_.coachAskMicRect();
      canvas_->fillRoundRect(micBtn.x, micBtn.y, micBtn.w, micBtn.h, 12, COL_CARD);
      canvas_->drawRoundRect(micBtn.x, micBtn.y, micBtn.w, micBtn.h, 12, hw.micOk ? COL_EMERALD : COL_DIM);
      canvas_->setTextSize(2);
      canvas_->setTextColor(hw.micOk ? COL_EMERALD : COL_DIM);
      const char* micLbl = "MIC";
      canvas_->setCursor(
          micBtn.x + (micBtn.w - (int)strlen(micLbl) * 12) / 2,
          micBtn.y + (micBtn.h - 14) / 2);
      canvas_->print(micLbl);

      char hdr[28];
      const char* qSrc = (voice.coachQuestion[0] != '\0') ? voice.coachQuestion : "COACH REPLY";
      int maxHdrChars = max(8, (micBtn.x - (cb.x + 14) - 8) / 12);
      size_t hCap = min<size_t>((size_t)maxHdrChars, sizeof(hdr) - 1);
      size_t hLen = min<size_t>(strlen(qSrc), hCap);
      memcpy(hdr, qSrc, hLen);
      hdr[hLen] = '\0';
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_SWITCH);
      canvas_->setCursor(cb.x + 14, cb.y + 15);
      canvas_->print(hdr);

      canvas_->drawFastHLine(cb.x + 12, cb.y + 44, cb.w - 24, COL_BORDER);

      uint8_t charsPerLine = (uint8_t)constrain((cb.w - 28) / 12, 18, 30);
      CoachWrappedLines wrapped = wrapCoachText(voice.coachReply, charsPerLine);
      int lineStep = (cb.h >= 200) ? 24 : 21;
      int maxLines = max(1, (cb.h - 68) / lineStep);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      int shown = min<int>(maxLines, (int)wrapped.count);
      for (int r = 0; r < shown; r++) {
        canvas_->setCursor(cb.x + 14, cb.y + 52 + r * lineStep);
        if (r == shown - 1 && (int)wrapped.count > maxLines) {
          char ell[36];
          strlcpy(ell, wrapped.lines[r], sizeof(ell));
          size_t n = strlen(ell);
          size_t cap = min<size_t>((size_t)charsPerLine, sizeof(ell) - 1);
          if (n + 3 > cap && cap >= 3) {
            n = cap - 3;
          }
          ell[n] = '.';
          ell[n + 1] = '.';
          ell[n + 2] = '.';
          ell[n + 3] = '\0';
          canvas_->print(ell);
        } else {
          canvas_->print(wrapped.lines[r]);
        }
      }
      canvas_->setTextSize(1);
      canvas_->setTextColor(COL_DIM);
      const char* dismissHint = "TAP CARD FOR MIC PUCK";
      canvas_->setCursor(cb.x + (cb.w - (int)strlen(dismissHint) * 6) / 2, cb.y + cb.h - 12);
      canvas_->print(dismissHint);
    } else {
      const int cx = layout_.memoRingCx;
      const int cy = layout_.memoRingCy;
      const int rOut = layout_.memoRingROuter;
      const int rIn = layout_.memoRingRInner;

      uint16_t ringCol = voice.recording ? COL_RED : (hw.micOk ? modeAccent : COL_DIM);
      uint16_t fillCol = voice.recording ? COL_RED_DK : COL_CARD;
      canvas_->fillCircle(cx, cy, rIn + 4, fillCol);
      drawArcBand(cx, cy, rOut, rIn, -90.0f, 270.0f, COL_BORDER);

      if (voice.recording) {
        float recFrac = constrain((float)voice.recElapsedMs / 30000.0f, 0.02f, 1.0f);
        drawArcBand(cx, cy, rOut, rIn, -90.0f, -90.0f + recFrac * 360.0f, COL_RED);

        // Live dual-mic VU bars inside upper half of puck
        int vuBase = 8 + (voice.micLevel / 3);
        for (int i = 0; i < 7; i++) {
          int dist = abs(i - 3);
          int h = constrain(vuBase - dist * 5 + (int)((millis() / 55 + i * 5) % 10), 6, 42);
          int bx = cx - 42 + i * 13;
          canvas_->fillRoundRect(bx, cy - 28 - h / 2, 8, h, 4, (i % 2 == 0) ? COL_RED : COL_AMBER);
        }

        char timeBuf[16];
        snprintf(timeBuf, sizeof(timeBuf), "%02us / 30s", (unsigned)(voice.recElapsedMs / 1000UL));
        canvas_->setTextSize(2);
        canvas_->setTextColor(COL_WHITE);
        canvas_->setCursor(cx - (int)strlen(timeBuf) * 6, cy + 4);
        canvas_->print(timeBuf);

        char windBuf[18];
        if (voice.windCutPct >= 5) {
          snprintf(windBuf, sizeof(windBuf), "WIND -%u%%", (unsigned)voice.windCutPct);
        } else {
          strlcpy(windBuf, "DUAL MIC", sizeof(windBuf));
        }
        canvas_->setTextColor(COL_TOE);
        canvas_->setCursor(cx - (int)strlen(windBuf) * 6, cy + 28);
        canvas_->print(windBuf);
      } else {
        drawArcBand(cx, cy, rOut, rIn, -90.0f, 270.0f, ringCol);
        // Crisp microphone icon
        canvas_->fillRoundRect(cx - 10, cy - 48, 20, 32, 10, ringCol);
        canvas_->drawCircle(cx, cy - 24, 17, ringCol);
        canvas_->fillRect(cx - 18, cy - 44, 37, 20, fillCol);
        canvas_->fillRoundRect(cx - 10, cy - 48, 20, 32, 10, ringCol);
        canvas_->drawFastVLine(cx, cy - 7, 10, ringCol);
        canvas_->drawFastHLine(cx - 10, cy + 3, 21, ringCol);

        const char* line1 = !hw.micOk ? "NO MIC"
                                      : (coachMode ? (settings.onlineCoach ? "ONLINE Q&A" : "OFFLINE Q&A")
                                                   : "HOLD / TAP");
        const char* line2 = !hw.micOk ? "CHECK HW" : (coachMode ? "HOLD / TAP" : "TO RECORD");
        canvas_->setTextSize(2);
        canvas_->setTextColor(COL_WHITE);
        canvas_->setCursor(cx - (int)strlen(line1) * 6, cy + 12);
        canvas_->print(line1);
        canvas_->setTextColor(ringCol);
        canvas_->setCursor(cx - (int)strlen(line2) * 6, cy + 34);
        canvas_->print(line2);
      }
    }

    // Middle strip: Ask Coach 1-tap offline chips OR Memo offline status strip
    if (coachMode) {
      static const char* kChipLbl[3] = {"VS PREV", "EDGES", "DAY BEST"};
      const uint16_t kChipCol[3] = {COL_TOE, COL_EMERALD, COL_AMBER};
      for (int i = 0; i < 3; i++) {
        const CharmRect& ch = layout_.coachChips[i];
        canvas_->fillRoundRect(ch.x, ch.y, ch.w, ch.h, 14, COL_CARD_HI);
        canvas_->drawRoundRect(ch.x, ch.y, ch.w, ch.h, 14, kChipCol[i]);
        canvas_->setTextSize(2);
        canvas_->setTextColor(COL_WHITE);
        const char* txt = kChipLbl[i];
        if (ch.w < 110 && i == 2) txt = "DAY";
        canvas_->setCursor(ch.x + (ch.w - (int)strlen(txt) * 12) / 2, ch.y + (ch.h - 14) / 2);
        canvas_->print(txt);
      }
    } else {
      int infoY = layout_.coachChips[0].y + 8;
      char subLine[36];
      if (voice.recording) {
        strlcpy(subLine, "TAP PUCK OR BOOT TO STOP", sizeof(subLine));
      } else if (voice.totalMemoCount > 0) {
        snprintf(subLine, sizeof(subLine), "%u SAVED - 2xBOOT QUICK REC", (unsigned)voice.totalMemoCount);
      } else {
        strlcpy(subLine, "OFFLINE SPOOL - 2xBOOT REC", sizeof(subLine));
      }
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_MUTED);
      int sw = (int)strlen(subLine) * 12;
      int sx = max<int>(12, (layout_.w - sw) / 2);
      canvas_->setCursor(sx, infoY);
      canvas_->print(subLine);
    }

    // Bottom button: Local offline replay of latest memo or Coach answer
    const CharmRect& rb = layout_.replayBtn;
    bool canReplay = coachMode ? voice.hasCoachReply : (voice.totalMemoCount > 0);
    uint16_t rbBorder = speaking ? COL_EMERALD : (canReplay ? modeAccent : COL_BORDER);
    canvas_->fillRoundRect(rb.x, rb.y, rb.w, rb.h, 22, speaking ? COL_EMERALD_DK : COL_CARD_HI);
    canvas_->drawRoundRect(rb.x, rb.y, rb.w, rb.h, 22, rbBorder);

    int midY = rb.y + rb.h / 2;
    if (speaking) {
      int eqStartX = rb.x + 22;
      for (int i = 0; i < 5; i++) {
        int h = constrain(10 + (audioLevel / 4) + ((i % 2) ? 8 : -2), 8, rb.h - 24);
        canvas_->fillRoundRect(eqStartX + i * 14, midY - h / 2, 8, h, 4, COL_EMERALD);
      }
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(eqStartX + 82, midY - 8);
      canvas_->print("PLAYING...");
    } else {
      char rTxt[28];
      if (coachMode) {
        if (voice.hasCoachReply) {
          strlcpy(rTxt, "REPLAY COACH REPLY", sizeof(rTxt));
        } else {
          strlcpy(rTxt, "TAP CHIP OR SPEAK", sizeof(rTxt));
        }
      } else {
        if (voice.totalMemoCount > 0) {
          snprintf(rTxt, sizeof(rTxt), "REPLAY MEMO (%us)", (unsigned)max<uint16_t>(1, voice.lastMemoDurSec));
        } else {
          strlcpy(rTxt, "NO MEMOS YET", sizeof(rTxt));
        }
      }
      canvas_->setTextSize(2);
      canvas_->setTextColor(canReplay ? COL_WHITE : COL_DIM);
      canvas_->setCursor(rb.x + (rb.w - (int)strlen(rTxt) * 12) / 2, midY - 7);
      canvas_->print(rTxt);
    }
  }

  CharmLayout layout_{};
  Arduino_DataBus* bus_ = nullptr;
  Arduino_OLED* panel_ = nullptr;
  Arduino_Canvas* canvas_ = nullptr;
  bool ok_ = false;
  bool screenOn_ = false;
  bool dimMode_ = false;
  bool flipped180_ = false;
};
