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

class CharmDisplayUi {
 public:
  bool begin() {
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
    canvas_->fillScreen(COL_BLACK);
    canvas_->flush();
    ok_ = true;
    screenOn_ = true;
    return true;
  }

  bool isOk() const { return ok_; }
  bool isScreenOn() const { return screenOn_; }
  const CharmLayout& layout() const { return layout_; }

  void setScreenOn(bool on) {
    if (!ok_ || screenOn_ == on) return;
    screenOn_ = on;
    if (on) {
      panel_->displayOn();
    } else {
      panel_->displayOff();
    }
  }

  void render(
      uint8_t page,
      const CharmRunData& run,
      const CharmRecState& rec,
      const CharmHwStatus& hw,
      bool speaking,
      uint8_t audioLevel,
      TrackLensMode trackLens,
      bool liftWakeOn,
      uint32_t holdMs) {
    if (!ok_ || !screenOn_) return;
    canvas_->fillScreen(COL_BLACK);

    drawTopChrome(page, hw);

    switch (page % 4) {
      case 0:
        drawSpeedHeroPage(run, speaking, audioLevel);
        break;
      case 1:
        drawSnowTrackPage(run, trackLens);
        break;
      case 2:
        drawMoveGraphPage(run);
        break;
      default:
        drawGloveControlPage(rec, hw, liftWakeOn, holdMs);
        break;
    }

    drawPageDots(page % 4);
    canvas_->flush();
  }

 private:
  void drawTopChrome(uint8_t page, const CharmHwStatus& hw) {
    const CharmRect& lp = layout_.linkPill;
    uint16_t dotCol = hw.bleConnected ? COL_EMERALD : COL_TOE;
    const char* linkTxt = hw.bleConnected ? "LINKED" : "READY";
    canvas_->fillRoundRect(lp.x, lp.y, lp.w, lp.h, lp.h / 2, COL_CARD);
    canvas_->drawRoundRect(lp.x, lp.y, lp.w, lp.h, lp.h / 2, hw.bleConnected ? COL_EMERALD : COL_BORDER);
    canvas_->fillCircle(lp.x + 18, lp.y + lp.h / 2, 5, dotCol);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setTextSize(2);
    canvas_->setCursor(lp.x + 32, layout_.chromeTextY);
    canvas_->print(linkTxt);

    const CharmRect& bp = layout_.batPill;
    char batBuf[16];
    snprintf(batBuf, sizeof(batBuf), "%s%d%%", hw.usbVbus ? "+" : "", hw.batteryPct);
    canvas_->fillRoundRect(bp.x, bp.y, bp.w, bp.h, bp.h / 2, COL_CARD);
    canvas_->drawRoundRect(bp.x, bp.y, bp.w, bp.h, bp.h / 2, COL_BORDER);
    uint16_t batCol = hw.batteryPct > 25 ? COL_EMERALD : COL_RED;
    canvas_->fillRoundRect(bp.x + 12, bp.y + (bp.h - 12) / 2, 18, 12, 2, batCol);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setTextSize(2);
    canvas_->setCursor(bp.x + 38, layout_.chromeTextY);
    canvas_->print(batBuf);
    (void)page;
  }

  void drawPageDots(uint8_t activePage) {
    const int cy = layout_.dotsY;
    const int startX = layout_.dotsStartX;
    for (uint8_t i = 0; i < 4; i++) {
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

  // Thick circular arc helper (deg: 0 = 3 o'clock, clockwise)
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

  // SCREEN 0: TOP SPEED HERO + VOICE COACH BUTTON
  void drawSpeedHeroPage(const CharmRunData& run, bool speaking, uint8_t audioLevel) {
    const CharmRect& tc = layout_.trailCard;
    uint16_t diffCol = COL_BLUE_TRL;
    if (strcmp(run.diff, "green") == 0) diffCol = COL_GREEN_TRL;
    else if (strcmp(run.diff, "black") == 0 || strcmp(run.diff, "double-black") == 0) diffCol = COL_WHITE;

    canvas_->fillRoundRect(tc.x, tc.y, tc.w, tc.h, 14, COL_CARD);
    canvas_->fillRoundRect(tc.x + 14, tc.y + (tc.h - 18) / 2, 18, 18, 4, diffCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(tc.x + 42, tc.y + (tc.h - 14) / 2);
    char trailLine[44];
    int maxTrailChars = max(10, (tc.w - 60) / 12 - 4);
    snprintf(trailLine, sizeof(trailLine), "R%u %.*s", run.ordinal, maxTrailChars, run.trail);
    canvas_->print(trailLine);

    const int cx = layout_.gaugeCx;
    const int cy = layout_.gaugeCy;
    const float displaySpd = run.imperial ? (run.topSpeedKmh * 0.621371f) : run.topSpeedKmh;
    const float frac = constrain(run.topSpeedKmh / 90.0f, 0.05f, 1.0f);
    uint16_t heroCol = speedColor(run.topSpeedKmh);

    drawArcBand(cx, cy, layout_.gaugeROuter, layout_.gaugeRInner, 145.0f, 395.0f, COL_CARD_HI);
    drawArcBand(cx, cy, layout_.gaugeROuter, layout_.gaugeRInner, 145.0f, 145.0f + frac * 250.0f, heroCol);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(cx - 54, layout_.speedLabelY);
    canvas_->print("TOP SPEED");

    char spdBuf[12];
    snprintf(spdBuf, sizeof(spdBuf), "%.1f", displaySpd);
    canvas_->setTextSize(layout_.speedTextSize);
    canvas_->setTextColor(COL_WHITE);
    int textW = (int)strlen(spdBuf) * layout_.speedCharW;
    canvas_->setCursor(cx - textW / 2, layout_.speedValueY);
    canvas_->print(spdBuf);

    canvas_->setTextSize(layout_.unitTextSize);
    canvas_->setTextColor(heroCol);
    const char* unitTxt = run.imperial ? "MPH" : "KM/H";
    int uW = (int)strlen(unitTxt) * 6 * layout_.unitTextSize;
    canvas_->setCursor(cx - uW / 2, layout_.unitY);
    canvas_->print(unitTxt);

    char vals[3][16];
    const char* labels[3] = {"TURNS", run.imperial ? "VERT FT" : "VERT M", "PEAK G"};
    uint16_t accents[3] = {COL_TOE, COL_EMERALD, COL_HEEL};
    snprintf(vals[0], sizeof(vals[0]), "%u", run.turnCount);
    snprintf(vals[1], sizeof(vals[1]), "%u",
             run.imperial ? (unsigned)lroundf(run.dropM * 3.28084f) : run.dropM);
    snprintf(vals[2], sizeof(vals[2]), "%.1fG", run.peakG);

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

    const CharmRect& sb = layout_.speakBtn;
    uint16_t btnBg = speaking ? COL_EMERALD_DK : COL_CARD_HI;
    uint16_t btnBorder = speaking ? COL_EMERALD : COL_TOE;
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
      canvas_->fillCircle(iconCx, btnMidY, 17, COL_EMERALD);
      canvas_->fillTriangle(iconCx - 6, btnMidY - 8, iconCx - 6, btnMidY + 8, iconCx + 9, btnMidY, COL_BLACK);
      uint8_t ts = sb.w < 300 ? 2 : 3;
      canvas_->setTextSize(ts);
      canvas_->setTextColor(COL_WHITE);
      int tx = iconCx + (ts == 3 ? 34 : 28);
      canvas_->setCursor(tx, btnMidY - (ts == 3 ? 11 : 7));
      canvas_->print("TAP TO SPEAK");
    }
  }

  // SCREEN 1: TURN SHAPE / SNOW TRACK 2D CARVE MAP
  void drawSnowTrackPage(const CharmRunData& run, TrackLensMode lens) {
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(layout_.headerTitleX, layout_.headerTitleY);
    canvas_->print("TURN SHAPE");

    const CharmRect& lp = layout_.lensPill;
    const char* lensTxt = (lens == LENS_SPEED) ? "SPEED HEAT" : "TOE / HEEL";
    canvas_->fillRoundRect(lp.x, lp.y, lp.w, lp.h, 14, COL_CARD_HI);
    canvas_->drawRoundRect(lp.x, lp.y, lp.w, lp.h, 14, (lens == LENS_SPEED) ? COL_HEEL : COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(lp.x + (lp.w - (int)strlen(lensTxt) * 12) / 2, lp.y + (lp.h - 14) / 2);
    canvas_->print(lensTxt);

    const CharmRect& mb = layout_.mapBox;
    canvas_->fillRoundRect(mb.x, mb.y, mb.w, mb.h, 22, COL_CARD);
    canvas_->drawRoundRect(mb.x, mb.y, mb.w, mb.h, 22, COL_BORDER);

    for (int gy = mb.y + 46; gy < mb.y + mb.h - 18; gy += 48) {
      for (int gx = mb.x + 18; gx < mb.x + mb.w - 18; gx += 16) {
        canvas_->drawPixel(gx, gy, COL_DIM);
      }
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

      auto mapX = [&](uint16_t nx) -> int { return mb.x + 28 + (int)((nx * (mb.w - 56)) / 1000); };
      auto mapY = [&](uint16_t ny) -> int { return mb.y + 22 + (int)((ny * (mb.h - 44)) / 1000); };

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
      canvas_->fillCircle(lb.x + 18, ly, 5, COL_TOE);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(lb.x + 28, ly - 7);
      canvas_->print("CRUISE");
      canvas_->fillCircle(lb.x + step + 18, ly, 5, COL_HEEL);
      canvas_->setCursor(lb.x + step + 28, ly - 7);
      canvas_->print("FAST");
      canvas_->fillCircle(lb.x + step * 2 + 12, ly, 5, COL_RED);
      canvas_->setCursor(lb.x + step * 2 + 22, ly - 7);
      canvas_->print("APEX");
    } else {
      char toeBuf[20], heelBuf[20];
      snprintf(toeBuf, sizeof(toeBuf), "TOE %u", run.toeCount);
      snprintf(heelBuf, sizeof(heelBuf), "HEEL %u", run.heelCount);
      canvas_->fillCircle(lb.x + 22, ly, 5, COL_TOE);
      canvas_->setTextColor(COL_TOE);
      canvas_->setCursor(lb.x + 34, ly - 7);
      canvas_->print(toeBuf);
      canvas_->fillCircle(lb.x + lb.w / 2 + 12, ly, 5, COL_HEEL);
      canvas_->setTextColor(COL_HEEL);
      canvas_->setCursor(lb.x + lb.w / 2 + 24, ly - 7);
      canvas_->print(heelBuf);
    }
  }

  // SCREEN 2: HOW TO MOVE — BILATERAL TOE/HEEL G-LOAD GRAPH + CASI COACHING CUE
  void drawMoveGraphPage(const CharmRunData& run) {
    RunCoachInsight insight = analyzeRunCoaching(
        run, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(layout_.headerTitleX, layout_.headerTitleY);
    canvas_->print("HOW TO MOVE");

    const CharmRect& sp = layout_.symPill;
    char symTxt[20];
    snprintf(symTxt, sizeof(symTxt), "SYM %d%%", insight.symmetryPct);
    uint16_t symCol = insight.symmetryPct >= 82 ? COL_EMERALD : COL_AMBER;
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
    snprintf(toeLbl, sizeof(toeLbl), "TOE %.1fG", insight.toeAvgG);
    canvas_->print(toeLbl);

    canvas_->setTextColor(COL_HEEL);
    canvas_->setCursor(cb.x + 14, cb.y + cb.h - 24);
    char heelLbl[24];
    snprintf(heelLbl, sizeof(heelLbl), "HEEL %.1fG", insight.heelAvgG);
    canvas_->print(heelLbl);

    char chatLbl[20];
    snprintf(chatLbl, sizeof(chatLbl), "CHAT %.2fG", run.chatterG);
    canvas_->setTextColor(run.chatterG <= 0.25f ? COL_EMERALD : COL_AMBER);
    canvas_->setCursor(cb.x + cb.w - 134, cb.y + 10);
    canvas_->print(chatLbl);

    canvas_->drawFastHLine(cb.x + 14, midY, cb.w - 28, COL_DIM);

    uint8_t count = min<uint8_t>(run.turnLen, 32);
    if (count > 0) {
      int availW = cb.w - 32;
      int slotW = max(6, availW / (int)count);
      int barW = max(4, slotW - 3);
      int startX = cb.x + 16 + (availW - slotW * (int)count) / 2;
      for (uint8_t i = 0; i < count; i++) {
        char k = run.turnKinds[i];
        float g = run.turnLoads10[i] / 10.0f;
        int h = constrain((int)((g / 2.6f) * layout_.maxBarH), 8, layout_.maxBarH);
        int x = startX + i * slotW;
        bool isToe = (k == 'T' || k == 't' || k == 'L');
        bool isSwitch = (k == 't' || k == 'h');
        uint16_t col = isSwitch ? COL_SWITCH : (isToe ? COL_TOE : COL_HEEL);
        if (isToe) {
          canvas_->fillRoundRect(x, midY - h - 2, barW, h, 2, col);
        } else {
          canvas_->fillRoundRect(x, midY + 3, barW, h, 2, col);
        }
      }
    }

    const CharmRect& cc = layout_.coachCard;
    canvas_->fillRoundRect(cc.x, cc.y, cc.w, cc.h, 22, COL_CARD_HI);
    canvas_->drawRoundRect(cc.x, cc.y, cc.w, cc.h, 22, symCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(symCol);
    canvas_->setCursor(cc.x + 18, cc.y + 16);
    canvas_->print("COACH CUE");
    canvas_->setTextSize(cc.w < 340 ? 2 : 3);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(cc.x + 18, cc.y + 42);
    canvas_->print(insight.headline);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(cc.x + 18, cc.y + cc.h - 30);
    int maxChars = max(16, (cc.w - 30) / 12);
    char detailBuf[48];
    snprintf(detailBuf, sizeof(detailBuf), "%.*s", maxChars, insight.detail);
    canvas_->print(detailBuf);
  }

  // SCREEN 3: GLOVE CONTROL (2S HOLD SAFETY RING + LIVE QMI8658 G-BUBBLE + PAUL CREDIT)
  void drawGloveControlPage(
      const CharmRecState& rec,
      const CharmHwStatus& hw,
      bool liftWakeOn,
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
    canvas_->fillRoundRect(rc.x, rc.y, rc.w, rc.h, 18, COL_CARD);
    canvas_->drawRoundRect(rc.x, rc.y, rc.w, rc.h, 18, stCol);
    canvas_->fillCircle(rc.x + 24, rc.y + rc.h / 2, 8, stCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(rc.x + 44, rc.y + (rc.h - 14) / 2);
    canvas_->print(stLabel);

    const int ringCx = layout_.ringCx, ringCy = layout_.ringCy;
    const float holdFrac = constrain((float)holdMs / 2000.0f, 0.0f, 1.0f);
    canvas_->fillCircle(ringCx, ringCy, layout_.ringRInner + 8, holdMs > 0 ? COL_RED_DK : COL_CARD);
    drawArcBand(ringCx, ringCy, layout_.ringROuter, layout_.ringRInner, -90.0f, 270.0f, COL_BORDER);
    if (holdFrac > 0.01f) {
      drawArcBand(ringCx, ringCy, layout_.ringROuter, layout_.ringRInner, -90.0f, -90.0f + holdFrac * 360.0f, COL_EMERALD);
    }
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(ringCx - 54, ringCy - 20);
    canvas_->print("HOLD 2.0s");
    canvas_->setTextColor(COL_EMERALD);
    const char* actLabel = (rec.status == REC_RECORDING)
                               ? "PAUSE"
                               : (rec.status == REC_PAUSED ? "RESUME" : "SPEAK RUN");
    int aW = (int)strlen(actLabel) * 12;
    canvas_->setCursor(ringCx - aW / 2, ringCy + 6);
    canvas_->print(actLabel);

    const int imuCx = layout_.imuCx, imuCy = layout_.imuCy, imuR = layout_.imuR;
    canvas_->fillCircle(imuCx, imuCy, imuR, COL_CARD);
    canvas_->drawCircle(imuCx, imuCy, imuR, COL_BORDER);
    canvas_->drawCircle(imuCx, imuCy, imuR / 2, COL_DIM);
    canvas_->drawFastHLine(imuCx - imuR, imuCy, imuR * 2, COL_DIM);
    canvas_->drawFastVLine(imuCx, imuCy - imuR, imuR * 2, COL_DIM);
    int bx = imuCx + constrain((int)(hw.accelX * (imuR * 0.54f)), -imuR + 10, imuR - 10);
    int by = imuCy + constrain((int)(hw.accelY * (imuR * 0.54f)), -imuR + 10, imuR - 10);
    canvas_->fillCircle(bx, by, 9, COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(imuCx - 42, imuCy + imuR + 8);
    canvas_->print("IMU 6AX");

    const CharmRect& lc = layout_.liftCard;
    canvas_->fillRoundRect(lc.x, lc.y, lc.w, lc.h, 16, COL_CARD);
    canvas_->drawRoundRect(lc.x, lc.y, lc.w, lc.h, 16, liftWakeOn ? COL_EMERALD : COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(lc.x + 18, lc.y + (lc.h - 14) / 2);
    canvas_->print("LIFT & FLICK WAKE");
    canvas_->setTextColor(liftWakeOn ? COL_EMERALD : COL_DIM);
    canvas_->setCursor(lc.x + lc.w - 56, lc.y + (lc.h - 14) / 2);
    canvas_->print(liftWakeOn ? "ON" : "OFF");

    const CharmRect& cr = layout_.creditCard;
    canvas_->fillRoundRect(cr.x, cr.y, cr.w, cr.h, 18, COL_CARD_HI);
    canvas_->drawRoundRect(cr.x, cr.y, cr.w, cr.h, 18, COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(cr.x + 16, cr.y + 10);
    canvas_->print("CHARM v" CHARM_FW_VERSION);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(cr.x + 16, cr.y + cr.h - 24);
    canvas_->print(cr.w < 300 ? "Thx Paul O'Brien" : "Thx Paul O'Brien · MoDaCo");
  }

  CharmLayout layout_{};
  Arduino_DataBus* bus_ = nullptr;
  Arduino_OLED* panel_ = nullptr;
  Arduino_Canvas* canvas_ = nullptr;
  bool ok_ = false;
  bool screenOn_ = false;
};
