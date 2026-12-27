#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <math.h>
#include "charm_config.h"
#include "charm_state.h"
#include "voice_bank.h"

enum TrackLensMode : uint8_t {
  LENS_SPEED = 0,
  LENS_POLARITY = 1,
};

class CharmDisplayUi {
 public:
  bool begin() {
    bus_ = new Arduino_ESP32QSPI(
        LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
    panel_ = new Arduino_CO5300(
        bus_, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, LCD_COL_OFFSET, 0, 0, 0);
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
    // Left pill: BLE status
    uint16_t dotCol = hw.bleConnected ? COL_EMERALD : COL_TOE;
    const char* linkTxt = hw.bleConnected ? "LINKED" : "READY";
    canvas_->fillRoundRect(24, 16, 132, 30, 15, COL_CARD);
    canvas_->drawRoundRect(24, 16, 132, 30, 15, hw.bleConnected ? COL_EMERALD : COL_BORDER);
    canvas_->fillCircle(42, 31, 5, dotCol);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setTextSize(2);
    canvas_->setCursor(56, 24);
    canvas_->print(linkTxt);

    // Right pill: Battery + USB indicator
    char batBuf[16];
    snprintf(batBuf, sizeof(batBuf), "%s%d%%", hw.usbVbus ? "+" : "", hw.batteryPct);
    canvas_->fillRoundRect(274, 16, 112, 30, 15, COL_CARD);
    canvas_->drawRoundRect(274, 16, 112, 30, 15, COL_BORDER);
    uint16_t batCol = hw.batteryPct > 25 ? COL_EMERALD : COL_RED;
    canvas_->fillRoundRect(286, 25, 18, 12, 2, batCol);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setTextSize(2);
    canvas_->setCursor(312, 24);
    canvas_->print(batBuf);
    (void)page;
  }

  void drawPageDots(uint8_t activePage) {
    const int cy = 486;
    const int startX = 175;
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
    // Trail & run badge
    uint16_t diffCol = COL_BLUE_TRL;
    if (strcmp(run.diff, "green") == 0) diffCol = COL_GREEN_TRL;
    else if (strcmp(run.diff, "black") == 0 || strcmp(run.diff, "double-black") == 0) diffCol = COL_WHITE;

    canvas_->fillRoundRect(24, 58, 362, 42, 14, COL_CARD);
    canvas_->fillRoundRect(38, 70, 18, 18, 4, diffCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(66, 72);
    char trailLine[44];
    snprintf(trailLine, sizeof(trailLine), "R%u %.18s", run.ordinal, run.trail);
    canvas_->print(trailLine);

    // Speed gauge arc centered at (205, 224)
    const int cx = 205, cy = 224;
    const float displaySpd = run.imperial ? (run.topSpeedKmh * 0.621371f) : run.topSpeedKmh;
    const float frac = constrain(run.topSpeedKmh / 90.0f, 0.05f, 1.0f);
    uint16_t heroCol = speedColor(run.topSpeedKmh);

    drawArcBand(cx, cy, 114, 102, 145.0f, 395.0f, COL_CARD_HI);
    drawArcBand(cx, cy, 114, 102, 145.0f, 145.0f + frac * 250.0f, heroCol);

    // Label: TOP SPEED
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(151, 144);
    canvas_->print("TOP SPEED");

    // Massive Speed Number
    char spdBuf[12];
    snprintf(spdBuf, sizeof(spdBuf), "%.1f", displaySpd);
    canvas_->setTextSize(7);
    canvas_->setTextColor(COL_WHITE);
    int textW = (int)strlen(spdBuf) * 42;
    canvas_->setCursor(cx - textW / 2, 182);
    canvas_->print(spdBuf);

    // Unit badge
    canvas_->setTextSize(3);
    canvas_->setTextColor(heroCol);
    const char* unitTxt = run.imperial ? "MPH" : "KM/H";
    int uW = (int)strlen(unitTxt) * 18;
    canvas_->setCursor(cx - uW / 2, 250);
    canvas_->print(unitTxt);

    // 3 Stat Tiles: TURNS | VERTICAL | PEAK G
    const int tileY = 304, tileH = 74, tileW = 114;
    const int xs[3] = {24, 148, 272};
    char vals[3][16];
    const char* labels[3] = {"TURNS", run.imperial ? "VERT FT" : "VERT M", "PEAK G"};
    uint16_t accents[3] = {COL_TOE, COL_EMERALD, COL_HEEL};
    snprintf(vals[0], sizeof(vals[0]), "%u", run.turnCount);
    snprintf(vals[1], sizeof(vals[1]), "%u",
             run.imperial ? (unsigned)lroundf(run.dropM * 3.28084f) : run.dropM);
    snprintf(vals[2], sizeof(vals[2]), "%.1fG", run.peakG);

    for (int i = 0; i < 3; i++) {
      canvas_->fillRoundRect(xs[i], tileY, tileW, tileH, 16, COL_CARD);
      canvas_->drawRoundRect(xs[i], tileY, tileW, tileH, 16, COL_BORDER);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(xs[i] + 12, tileY + 12);
      canvas_->print(labels[i]);
      canvas_->setTextSize(3);
      canvas_->setTextColor(accents[i]);
      canvas_->setCursor(xs[i] + 12, tileY + 38);
      canvas_->print(vals[i]);
    }

    // Bottom Interactive Voice Pill (tap to speak / tap while speaking to interrupt)
    uint16_t btnBg = speaking ? COL_EMERALD_DK : COL_CARD_HI;
    uint16_t btnBorder = speaking ? COL_EMERALD : COL_TOE;
    canvas_->fillRoundRect(24, 394, 362, 72, 24, btnBg);
    canvas_->drawRoundRect(24, 394, 362, 72, 24, btnBorder);

    if (speaking) {
      // Live voice equalizer bars
      int base = 10 + (audioLevel / 4);
      for (int i = 0; i < 7; i++) {
        int h = constrain(base + ((i % 2 == 0) ? 10 : -4) + (int)((millis() / 60 + i * 7) % 14), 8, 42);
        canvas_->fillRoundRect(54 + i * 16, 430 - h / 2, 8, h, 4, COL_EMERALD);
      }
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(184, 422);
      canvas_->print("SPEAKING · STOP");
    } else {
      canvas_->fillCircle(64, 430, 18, COL_EMERALD);
      // Speaker triangle icon
      canvas_->fillTriangle(57, 422, 57, 438, 72, 430, COL_BLACK);
      canvas_->setTextSize(3);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(98, 419);
      canvas_->print("TAP TO SPEAK");
    }
  }

  // SCREEN 1: TURN SHAPE / SNOW TRACK 2D CARVE MAP
  void drawSnowTrackPage(const CharmRunData& run, TrackLensMode lens) {
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(28, 62);
    canvas_->print("TURN SHAPE");

    // Lens toggle pill on right
    const char* lensTxt = (lens == LENS_SPEED) ? "SPEED HEAT" : "TOE / HEEL";
    canvas_->fillRoundRect(216, 54, 170, 32, 14, COL_CARD_HI);
    canvas_->drawRoundRect(216, 54, 170, 32, 14, (lens == LENS_SPEED) ? COL_HEEL : COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(236, 63);
    canvas_->print(lensTxt);

    // Map viewport box
    const int bx = 24, by = 96, bw = 362, bh = 310;
    canvas_->fillRoundRect(bx, by, bw, bh, 22, COL_CARD);
    canvas_->drawRoundRect(bx, by, bw, bh, 22, COL_BORDER);

    // Subtle elevation contour grid lines
    for (int gy = by + 52; gy < by + bh - 20; gy += 52) {
      for (int gx = bx + 18; gx < bx + bw - 18; gx += 16) {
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

      auto mapX = [&](uint16_t nx) -> int { return bx + 32 + (int)((nx * (bw - 64)) / 1000); };
      auto mapY = [&](uint16_t ny) -> int { return by + 26 + (int)((ny * (bh - 52)) / 1000); };

      for (uint8_t i = 0; i + 1 < run.trackLen; i++) {
        int x0 = mapX(run.track[i].x), y0 = mapY(run.track[i].y);
        int x1 = mapX(run.track[i + 1].x), y1 = mapY(run.track[i + 1].y);

        uint16_t segCol;
        if (lens == LENS_SPEED) {
          segCol = speedColor(run.track[i].speedKmh);
        } else {
          // Alternate/derive toe vs heel from turnKinds or horizontal direction
          bool isToe = (x1 >= x0);
          if (run.turnLen > 0) {
            uint8_t ti = (uint8_t)((i * run.turnLen) / run.trackLen);
            char k = run.turnKinds[min<uint8_t>(ti, run.turnLen - 1)];
            if (k == 'T' || k == 't' || k == 'L') isToe = true;
            else if (k == 'H' || k == 'h' || k == 'R') isToe = false;
          }
          segCol = isToe ? COL_TOE : COL_HEEL;
        }

        // Draw thick 5-px glowing ribbon
        for (int ox = -2; ox <= 2; ox++) {
          for (int oy = -1; oy <= 1; oy++) {
            canvas_->drawLine(x0 + ox, y0 + oy, x1 + ox, y1 + oy, segCol);
          }
        }
      }

      // Start & Finish nodes
      canvas_->fillCircle(mapX(run.track[0].x), mapY(run.track[0].y), 7, COL_EMERALD);
      canvas_->fillCircle(mapX(run.track[run.trackLen - 1].x), mapY(run.track[run.trackLen - 1].y), 7, COL_WHITE);

      // Pulsing Top-Speed Apex Callout
      int px = mapX(run.track[peakIdx].x);
      int py = mapY(run.track[peakIdx].y);
      int pulseR = 11 + (int)((millis() / 90) % 6);
      canvas_->drawCircle(px, py, pulseR, COL_RED);
      canvas_->fillCircle(px, py, 7, COL_RED);
      canvas_->fillCircle(px, py, 3, COL_WHITE);

      char apexTxt[20];
      float spd = run.imperial ? (run.topSpeedKmh * 0.621371f) : run.topSpeedKmh;
      snprintf(apexTxt, sizeof(apexTxt), "MAX %.0f", spd);
      int lx = constrain(px + 14, bx + 12, bx + bw - 104);
      int ly = constrain(py - 12, by + 12, by + bh - 28);
      canvas_->fillRoundRect(lx - 4, ly - 4, 92, 24, 8, COL_BLACK);
      canvas_->drawRoundRect(lx - 4, ly - 4, 92, 24, 8, COL_RED);
      canvas_->setTextSize(2);
      canvas_->setTextColor(COL_WHITE);
      canvas_->setCursor(lx + 2, ly);
      canvas_->print(apexTxt);
    }

    // Bottom legend bar
    canvas_->fillRoundRect(24, 416, 362, 54, 16, COL_CARD);
    canvas_->setTextSize(2);
    if (lens == LENS_SPEED) {
      canvas_->fillCircle(46, 443, 6, COL_TOE);
      canvas_->setTextColor(COL_MUTED);
      canvas_->setCursor(58, 436);
      canvas_->print("CRUISE");
      canvas_->fillCircle(156, 443, 6, COL_HEEL);
      canvas_->setCursor(168, 436);
      canvas_->print("FAST");
      canvas_->fillCircle(244, 443, 6, COL_RED);
      canvas_->setCursor(256, 436);
      canvas_->print("APEX");
    } else {
      char toeBuf[20], heelBuf[20];
      snprintf(toeBuf, sizeof(toeBuf), "TOE %u", run.toeCount);
      snprintf(heelBuf, sizeof(heelBuf), "HEEL %u", run.heelCount);
      canvas_->fillCircle(48, 443, 6, COL_TOE);
      canvas_->setTextColor(COL_TOE);
      canvas_->setCursor(62, 436);
      canvas_->print(toeBuf);
      canvas_->fillCircle(206, 443, 6, COL_HEEL);
      canvas_->setTextColor(COL_HEEL);
      canvas_->setCursor(220, 436);
      canvas_->print(heelBuf);
    }
  }

  // SCREEN 2: HOW TO MOVE — BILATERAL TOE/HEEL G-LOAD GRAPH + CASI COACHING CUE
  void drawMoveGraphPage(const CharmRunData& run) {
    RunCoachInsight insight = analyzeRunCoaching(
        run, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);

    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(28, 62);
    canvas_->print("HOW TO MOVE");

    // Symmetry badge on right
    char symTxt[20];
    snprintf(symTxt, sizeof(symTxt), "SYM %d%%", insight.symmetryPct);
    uint16_t symCol = insight.symmetryPct >= 82 ? COL_EMERALD : COL_AMBER;
    canvas_->fillRoundRect(256, 54, 130, 32, 14, COL_CARD_HI);
    canvas_->drawRoundRect(256, 54, 130, 32, 14, symCol);
    canvas_->setTextColor(symCol);
    canvas_->setCursor(274, 63);
    canvas_->print(symTxt);

    // Bilateral turn-load chart box
    const int bx = 24, by = 96, bw = 362, bh = 232;
    const int midY = by + bh / 2;
    canvas_->fillRoundRect(bx, by, bw, bh, 22, COL_CARD);
    canvas_->drawRoundRect(bx, by, bw, bh, 22, COL_BORDER);

    // Labels for top (TOE) and bottom (HEEL)
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_TOE);
    canvas_->setCursor(bx + 14, by + 12);
    char toeLbl[24];
    snprintf(toeLbl, sizeof(toeLbl), "TOE AVG %.1fG", insight.toeAvgG);
    canvas_->print(toeLbl);

    canvas_->setTextColor(COL_HEEL);
    canvas_->setCursor(bx + 14, by + bh - 26);
    char heelLbl[24];
    snprintf(heelLbl, sizeof(heelLbl), "HEEL AVG %.1fG", insight.heelAvgG);
    canvas_->print(heelLbl);

    // Chatter badge top-right of chart
    char chatLbl[20];
    snprintf(chatLbl, sizeof(chatLbl), "CHAT %.2fG", run.chatterG);
    canvas_->setTextColor(run.chatterG <= 0.25f ? COL_EMERALD : COL_AMBER);
    canvas_->setCursor(bx + bw - 134, by + 12);
    canvas_->print(chatLbl);

    // Center axis line
    canvas_->drawFastHLine(bx + 14, midY, bw - 28, COL_DIM);

    // Draw turn load bars
    uint8_t count = min<uint8_t>(run.turnLen, 32);
    if (count > 0) {
      int availW = bw - 32;
      int slotW = max(6, availW / (int)count);
      int barW = max(4, slotW - 3);
      int startX = bx + 16 + (availW - slotW * (int)count) / 2;
      const int maxBarH = 74;

      for (uint8_t i = 0; i < count; i++) {
        char k = run.turnKinds[i];
        float g = run.turnLoads10[i] / 10.0f;
        int h = constrain((int)((g / 2.6f) * maxBarH), 8, maxBarH);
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

    // Coaching Cue Card at bottom
    canvas_->fillRoundRect(24, 342, 362, 126, 22, COL_CARD_HI);
    canvas_->drawRoundRect(24, 342, 362, 126, 22, symCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(symCol);
    canvas_->setCursor(42, 360);
    canvas_->print("COACH CUE");
    canvas_->setTextSize(3);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(42, 386);
    canvas_->print(insight.headline);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(42, 424);
    canvas_->print(insight.detail);
  }

  // SCREEN 3: GLOVE CONTROL (2S HOLD SAFETY RING + LIVE QMI8658 G-BUBBLE + PAUL CREDIT)
  void drawGloveControlPage(
      const CharmRecState& rec,
      const CharmHwStatus& hw,
      bool liftWakeOn,
      uint32_t holdMs) {
    // Ride status header card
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
    canvas_->fillRoundRect(24, 56, 362, 54, 18, COL_CARD);
    canvas_->drawRoundRect(24, 56, 362, 54, 18, stCol);
    canvas_->fillCircle(48, 83, 8, stCol);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(68, 75);
    canvas_->print(stLabel);

    // 2.0-second Hold Safety Ring (Center-Left) + Live IMU G-Bubble (Center-Right)
    const int ringCx = 128, ringCy = 224;
    const float holdFrac = constrain((float)holdMs / 2000.0f, 0.0f, 1.0f);
    canvas_->fillCircle(ringCx, ringCy, 86, holdMs > 0 ? COL_RED_DK : COL_CARD);
    drawArcBand(ringCx, ringCy, 88, 78, -90.0f, 270.0f, COL_BORDER);
    if (holdFrac > 0.01f) {
      drawArcBand(ringCx, ringCy, 88, 78, -90.0f, -90.0f + holdFrac * 360.0f, COL_EMERALD);
    }
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(ringCx - 48, ringCy - 24);
    canvas_->print("HOLD 2.0s");
    canvas_->setTextColor(COL_EMERALD);
    const char* actLabel = (rec.status == REC_RECORDING)
                               ? "PAUSE"
                               : (rec.status == REC_PAUSED ? "RESUME" : "SPEAK RUN");
    int aW = (int)strlen(actLabel) * 12;
    canvas_->setCursor(ringCx - aW / 2, ringCy + 6);
    canvas_->print(actLabel);

    // Live QMI8658 6-axis G-meter bullseye on right
    const int imuCx = 308, imuCy = 224, imuR = 66;
    canvas_->fillCircle(imuCx, imuCy, imuR, COL_CARD);
    canvas_->drawCircle(imuCx, imuCy, imuR, COL_BORDER);
    canvas_->drawCircle(imuCx, imuCy, imuR / 2, COL_DIM);
    canvas_->drawFastHLine(imuCx - imuR, imuCy, imuR * 2, COL_DIM);
    canvas_->drawFastVLine(imuCx, imuCy - imuR, imuR * 2, COL_DIM);
    int bx = imuCx + constrain((int)(hw.accelX * 36.0f), -imuR + 10, imuR - 10);
    int by = imuCy + constrain((int)(hw.accelY * 36.0f), -imuR + 10, imuR - 10);
    canvas_->fillCircle(bx, by, 10, COL_TOE);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(imuCx - 38, imuCy + imuR + 10);
    canvas_->print("IMU 6AX");

    // Lift-to-Wake toggle row
    canvas_->fillRoundRect(24, 330, 362, 54, 16, COL_CARD);
    canvas_->drawRoundRect(24, 330, 362, 54, 16, liftWakeOn ? COL_EMERALD : COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_WHITE);
    canvas_->setCursor(42, 349);
    canvas_->print("LIFT & FLICK WAKE");
    canvas_->setTextColor(liftWakeOn ? COL_EMERALD : COL_DIM);
    canvas_->setCursor(326, 349);
    canvas_->print(liftWakeOn ? "ON" : "OFF");

    // Credit Card thanking Paul O'Brien (@paulobrien / MoDaCo)
    canvas_->fillRoundRect(24, 396, 362, 74, 18, COL_CARD_HI);
    canvas_->drawRoundRect(24, 396, 362, 74, 18, COL_BORDER);
    canvas_->setTextSize(2);
    canvas_->setTextColor(COL_EMERALD);
    canvas_->setCursor(40, 410);
    canvas_->print("THE CHARM v" CHARM_FW_VERSION);
    canvas_->setTextColor(COL_MUTED);
    canvas_->setCursor(40, 438);
    canvas_->print("Thx Paul O'Brien · MoDaCo");
  }

  Arduino_DataBus* bus_ = nullptr;
  Arduino_CO5300* panel_ = nullptr;
  Arduino_Canvas* canvas_ = nullptr;
  bool ok_ = false;
  bool screenOn_ = false;
};
