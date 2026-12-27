#pragma once
#include <Arduino.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

static constexpr size_t MAX_TRACK_POINTS = 32;
static constexpr size_t MAX_TURN_SAMPLES = 40;

struct SnowTrackPoint {
  uint16_t x;       // 0..1000 normalized
  uint16_t y;       // 0..1000 normalized
  uint16_t speedKmh;
};

struct CharmRunData {
  uint16_t ordinal = 4;
  char sport[16] = "snowboard";
  bool imperial = false;
  char trail[40] = "Flying Mile";
  char diff[16] = "blue";
  float topSpeedKmh = 68.4f;
  uint16_t turnCount = 32;
  uint16_t toeCount = 16;
  uint16_t heelCount = 16;
  uint16_t switchCount = 4;
  uint16_t dropM = 312;
  uint16_t distM = 1840;
  uint16_t durSec = 142;
  float peakG = 2.1f;
  float chatterG = 0.18f;

  uint8_t trackLen = 0;
  SnowTrackPoint track[MAX_TRACK_POINTS];

  uint8_t turnLen = 0;
  char turnKinds[MAX_TURN_SAMPLES + 1];
  uint8_t turnLoads10[MAX_TURN_SAMPLES]; // G * 10 (e.g. 21 = 2.1 G)

  uint32_t updatedAtMs = 0;
};

enum RecStatus : uint8_t {
  REC_IDLE = 0,
  REC_RECORDING = 1,
  REC_PAUSED = 2,
  REC_LIFT = 3,
};

struct CharmRecState {
  RecStatus status = REC_IDLE;
  uint32_t elapsedSec = 0;
  uint16_t runsToday = 4;
  bool canEndRun = false;
};

struct CharmHwStatus {
  bool pmuOk = false;
  bool displayOk = false;
  bool touchOk = false;
  bool imuOk = false;
  bool audioOk = false;
  bool bleOk = false;
  bool bleConnected = false;
  int batteryPct = 100;
  bool usbVbus = true;
  float accelX = 0.0f;
  float accelY = 0.0f;
  float accelZ = 1.0f;
};

struct RunCoachInsight {
  float toeAvgG;
  float heelAvgG;
  int symmetryPct;
  const char* headline;
  const char* detail;
  uint8_t voiceStingerId; // maps to VoiceClipId
};

inline void seedTremblantDemoRun(CharmRunData& r) {
  r.ordinal = 4;
  strlcpy(r.sport, "snowboard", sizeof(r.sport));
  r.imperial = false;
  strlcpy(r.trail, "Flying Mile", sizeof(r.trail));
  strlcpy(r.diff, "blue", sizeof(r.diff));
  r.topSpeedKmh = 68.4f;
  r.turnCount = 32;
  r.toeCount = 16;
  r.heelCount = 16;
  r.switchCount = 4;
  r.dropM = 312;
  r.distM = 1840;
  r.durSec = 142;
  r.peakG = 2.1f;
  r.chatterG = 0.18f;

  // Realistic linked S-turn snow track down Flying Mile (24 normalized points)
  static const uint16_t kDemoTrk[24][3] = {
    {520,  30, 22}, {420,  75, 31}, {610, 120, 39}, {360, 170, 46},
    {660, 220, 52}, {330, 270, 56}, {690, 320, 61}, {310, 375, 65},
    {710, 430, 68}, {330, 485, 68}, {680, 535, 64}, {360, 585, 60},
    {650, 635, 58}, {380, 685, 55}, {630, 735, 52}, {410, 780, 48},
    {600, 825, 45}, {440, 865, 41}, {570, 900, 36}, {480, 930, 30},
    {530, 955, 24}, {505, 975, 18}, {500, 988, 12}, {500, 995,  6},
  };
  r.trackLen = 24;
  for (uint8_t i = 0; i < r.trackLen; i++) {
    r.track[i] = {kDemoTrk[i][0], kDemoTrk[i][1], kDemoTrk[i][2]};
  }

  // 28 alternating toe/heel turns with realistic mid-run carve peak + 4 switch turns
  const char* kinds = "THTHTHTHTHTHTHTHTHTHthTHTHTH";
  static const uint8_t kLoads[28] = {
    11, 12, 14, 13, 16, 15, 18, 17, 20, 19, 21, 20, 19, 18,
    18, 17, 17, 16, 16, 15, 13, 12, 16, 15, 15, 14, 12, 10
  };
  r.turnLen = 28;
  strlcpy(r.turnKinds, kinds, sizeof(r.turnKinds));
  memcpy(r.turnLoads10, kLoads, r.turnLen);
  r.updatedAtMs = millis();
}

inline RunCoachInsight analyzeRunCoaching(const CharmRunData& r, uint8_t idMach, uint8_t idLocked,
                                          uint8_t idDriveHeel, uint8_t idPressToe, uint8_t idSmooth) {
  float toeSum = 0.0f, heelSum = 0.0f;
  int toeN = 0, heelN = 0;
  for (uint8_t i = 0; i < r.turnLen; i++) {
    char k = r.turnKinds[i];
    float g = r.turnLoads10[i] / 10.0f;
    if (k == 'T' || k == 't' || k == 'L') {
      toeSum += g;
      toeN++;
    } else if (k == 'H' || k == 'h' || k == 'R') {
      heelSum += g;
      heelN++;
    }
  }
  float toeAvg = toeN > 0 ? toeSum / toeN : r.peakG * 0.72f;
  float heelAvg = heelN > 0 ? heelSum / heelN : r.peakG * 0.70f;
  float maxSide = fmaxf(toeAvg, heelAvg);
  float minSide = fminf(toeAvg, heelAvg);
  int sym = maxSide > 0.05f ? (int)lroundf((minSide / maxSide) * 100.0f) : 100;
  sym = constrain(sym, 0, 100);

  if (toeAvg > heelAvg * 1.20f) {
    return {toeAvg, heelAvg, sym, "HEEL EDGE LIGHTER", "Sink hips & tip early on heel entry", idDriveHeel};
  }
  if (heelAvg > toeAvg * 1.20f) {
    return {toeAvg, heelAvg, sym, "TOE EDGE LIGHTER", "Press front shin into toe apex", idPressToe};
  }
  if (r.topSpeedKmh >= 65.0f) {
    return {toeAvg, heelAvg, sym, "MACH CHICKEN!", "High-speed carve with even edge load", idMach};
  }
  if (sym >= 85 && r.peakG >= 1.6f) {
    return {toeAvg, heelAvg, sym, "LOCKED IN ON EDGE", "Balanced toe & heel carve pressure", idLocked};
  }
  return {toeAvg, heelAvg, sym, "SMOOTH RHYTHM", "Consistent linked turns down the fall line", idSmooth};
}
