#pragma once
#include <Arduino.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

static constexpr size_t MAX_TRACK_POINTS = 64;
static constexpr size_t MAX_TURN_SAMPLES = 40;
static constexpr size_t MAX_COACH_TEXT = 288;

enum CharmAudioMode : uint8_t {
  AUDIO_MODE_VOICE = 0,
  AUDIO_MODE_CHIME = 1,
  AUDIO_MODE_MUTE = 2,
};

enum CharmVoiceMode : uint8_t {
  VOICE_MODE_MEMO = 0,
  VOICE_MODE_COACH = 1,
};

enum CharmQuickTag : uint8_t {
  QTAG_NONE = 0,
  QTAG_SNOW = 1,
  QTAG_CARVE = 2,
  QTAG_GEAR = 3,
  QTAG_LINE = 4,
};

inline const char* quickTagSlug(uint8_t tag) {
  switch (tag) {
    case QTAG_SNOW: return "snow";
    case QTAG_CARVE: return "carve";
    case QTAG_GEAR: return "gear";
    case QTAG_LINE: return "line";
    default: return "none";
  }
}

inline const char* quickTagLabel(uint8_t tag) {
  switch (tag) {
    case QTAG_SNOW: return "SNOW";
    case QTAG_CARVE: return "CARVE";
    case QTAG_GEAR: return "GEAR";
    case QTAG_LINE: return "LINE";
    default: return "NONE";
  }
}

struct CharmVoiceUiState {
  CharmVoiceMode mode = VOICE_MODE_MEMO;
  bool recording = false;
  uint32_t recElapsedMs = 0;
  uint8_t micLevel = 0;
  uint8_t windCutPct = 0;
  bool showQuickTags = false;
  uint32_t quickTagRemainMs = 0;
  uint8_t lastTag = QTAG_NONE;
  uint16_t unsyncedCount = 0;
  uint16_t totalMemoCount = 0;
  uint16_t lastMemoDurSec = 0;
  bool syncing = false;
  uint8_t syncPct = 0;
  bool hasCoachReply = false;
  char coachQuestion[64] = "";
  char coachReply[MAX_COACH_TEXT] = "";
};

inline uint32_t charmCrc32Update(uint32_t state, const uint8_t* data, size_t len) {
  uint32_t crc = state;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc & 1UL) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
    }
  }
  return crc;
}

inline uint32_t charmCrc32(const uint8_t* data, size_t len) {
  return ~charmCrc32Update(0xFFFFFFFFUL, data, len);
}

struct CharmSettings {
  uint8_t volumePct = 65;
  uint8_t audioMode = AUDIO_MODE_VOICE;
  bool wakeAndFlip = true;
  bool dimMode = false;
  bool onlineCoach = false;
};

struct SnowTrackPoint {
  uint16_t x;       // 0..1000 normalized
  uint16_t y;       // 0..1000 normalized
  uint16_t speedKmh;
};

struct CharmRunData {
  uint16_t ordinal = 5;
  char sport[16] = "snowboard";
  bool imperial = false;
  char trail[40] = "Catedral 2000";
  char diff[16] = "blue";
  float topSpeedKmh = 48.5f;
  float avgSpeedKmh = 37.6f;
  float toeEdgeMedDeg = 38.4f;
  float heelEdgeMedDeg = 31.2f;
  float peakEdgeDeg = 51.0f;
  bool trackImuFused = true;

  uint16_t turnCount = 22;
  uint16_t toeCount = 12;
  uint16_t heelCount = 10;
  uint16_t switchCount = 0;
  uint16_t dropM = 0;
  uint16_t distM = 366;
  uint16_t durSec = 35;
  float peakG = 2.8f;
  float chatterG = 0.79f;

  uint8_t trackLen = 0;
  SnowTrackPoint track[MAX_TRACK_POINTS];

  uint8_t turnLen = 0;
  char turnKinds[MAX_TURN_SAMPLES + 1];
  uint8_t turnLoads10[MAX_TURN_SAMPLES]; // G * 10 (e.g. 21 = 2.1 G)
  uint8_t turnDurs10[MAX_TURN_SAMPLES];  // duration * 10 (e.g. 24 = 2.4 s)

  char coachText[MAX_COACH_TEXT];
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
  bool micOk = false;
  bool lfsOk = false;
  bool sdOk = false;
  bool bleOk = false;
  bool bleConnected = false;
  uint32_t lfsFreeKb = 0;
  uint32_t sdTotalMb = 0;
  int batteryPct = 100;
  bool usbVbus = true;
  bool battConnected = false;
  bool charging = false;
  uint8_t chargerStatus = 5; // 0=tri, 1=pre, 2=cc, 3=cv, 4=done, 5=stop
  uint16_t battMv = 0;
  uint16_t vbusMv = 0;
  uint16_t sysMv = 0;
  uint16_t ichgMa = 0;
  float accelX = 0.0f;
  float accelY = 0.0f;
  float accelZ = 1.0f;
};

inline const char* chargerStatusLabel(uint8_t st) {
  switch (st) {
    case 0: return "tri";
    case 1: return "pre";
    case 2: return "cc";
    case 3: return "cv";
    case 4: return "done";
    default: return "stop";
  }
}

struct RunCoachInsight {
  float toeAvgG;
  float heelAvgG;
  int symmetryPct;
  const char* headline;
  const char* detail;
  uint8_t voiceStingerId; // maps to VoiceClipId
};

// Sanitize incoming UTF-8 strings into printable ASCII for Arduino_GFX 5x7 CP437 font.
inline void sanitizeAscii(char* dst, size_t dstCap, const char* src) {
  if (!dst || dstCap == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t out = 0;
  const uint8_t* p = (const uint8_t*)src;
  while (*p && out + 1 < dstCap) {
    uint8_t c = *p;
    if (c >= 0x20 && c <= 0x7E) {
      dst[out++] = (char)c;
      p++;
    } else if (c == '\n' || c == '\r' || c == '\t') {
      dst[out++] = ' ';
      p++;
    } else if (c == 0xC2 && p[1] == 0xB0) {
      // UTF-8 degree sign -> " deg"
      const char* rep = " deg";
      for (size_t k = 0; rep[k] && out + 1 < dstCap; k++) dst[out++] = rep[k];
      p += 2;
    } else if (c == 0xC2 && p[1] == 0xB7) {
      // UTF-8 middle dot -> "/"
      dst[out++] = '/';
      p += 2;
    } else if (c == 0xC2 && p[1] == 0xA0) {
      // UTF-8 NBSP -> space
      dst[out++] = ' ';
      p += 2;
    } else if (c == 0xE2 && p[1] == 0x80 && (p[2] == 0x93 || p[2] == 0x94)) {
      dst[out++] = '-';
      p += 3;
    } else if (c == 0xE2 && p[1] == 0x80 && (p[2] == 0x98 || p[2] == 0x99)) {
      dst[out++] = '\'';
      p += 3;
    } else if ((c & 0xE0) == 0xC0 && p[1]) {
      p += 2;
    } else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
      p += 3;
    } else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
      p += 4;
    } else {
      p++;
    }
  }
  dst[out] = '\0';
}

inline float effectiveAvgSpeedKmh(const CharmRunData& r) {
  if (r.avgSpeedKmh > 0.5f) return r.avgSpeedKmh;
  if (r.distM > 20 && r.durSec > 2) {
    float computed = ((float)r.distM / (float)r.durSec) * 3.6f;
    return fminf(computed, r.topSpeedKmh);
  }
  return r.topSpeedKmh * 0.65f;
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

inline void buildDefaultCoachText(const CharmRunData& r, const RunCoachInsight& insight,
                                  char* out, size_t outCap) {
  if (r.coachText[0] != '\0') {
    strlcpy(out, r.coachText, outCap);
    return;
  }
  float spd = r.imperial ? (r.topSpeedKmh * 0.621371f) : r.topSpeedKmh;
  float avg = r.imperial ? (effectiveAvgSpeedKmh(r) * 0.621371f) : effectiveAvgSpeedKmh(r);
  const char* unit = r.imperial ? "mph" : "km/h";
  if (r.toeEdgeMedDeg > 0.5f || r.heelEdgeMedDeg > 0.5f) {
    snprintf(
        out, outCap,
        "%s. Top %.1f %s, avg %.1f %s. Toe med %.0f deg vs Heel %.0f deg (peak %.0f deg). %s.",
        insight.headline, spd, unit, avg, unit,
        r.toeEdgeMedDeg, r.heelEdgeMedDeg, r.peakEdgeDeg, insight.detail);
  } else {
    snprintf(
        out, outCap,
        "%s. Top %.1f %s, avg %.1f %s over %u s. %s.",
        insight.headline, spd, unit, avg, unit, r.durSec, insight.detail);
  }
}

inline void seedCatedralDemoRun(CharmRunData& r) {
  memset(&r, 0, sizeof(r));
  r.ordinal = 5;
  strlcpy(r.sport, "snowboard", sizeof(r.sport));
  r.imperial = false;
  strlcpy(r.trail, "Catedral 2000", sizeof(r.trail));
  strlcpy(r.diff, "blue", sizeof(r.diff));
  r.topSpeedKmh = 48.5f;
  r.avgSpeedKmh = 37.6f;
  r.toeEdgeMedDeg = 38.4f;
  r.heelEdgeMedDeg = 31.2f;
  r.peakEdgeDeg = 51.0f;
  r.trackImuFused = true;
  r.turnCount = 22;
  r.toeCount = 12;
  r.heelCount = 10;
  r.switchCount = 0;
  r.dropM = 0;
  r.distM = 366;
  r.durSec = 35;
  r.peakG = 2.8f;
  r.chatterG = 0.79f;

  const char* kinds = "TTHTHTHTHTHTHTHTHTHTHT";
  static const uint8_t kLoads[22] = {
      13, 22, 18, 18, 21, 20, 16, 16, 20, 16, 24,
      15, 20, 18, 24, 18, 28, 22, 27, 24, 27, 16};
  static const uint8_t kDurs[22] = {
      14, 18, 15, 17, 22, 16, 13, 15, 19, 14, 24,
      14, 18, 16, 23, 15, 27, 19, 25, 20, 24, 13};
  r.turnLen = 22;
  strlcpy(r.turnKinds, kinds, sizeof(r.turnKinds));
  memcpy(r.turnLoads10, kLoads, r.turnLen);
  memcpy(r.turnDurs10, kDurs, r.turnLen);

  // Synthesize 56 corridor-detrended + IMU-fused S-turn track points matching the 22 real turns.
  uint32_t totalDur = 0;
  for (uint8_t i = 0; i < r.turnLen; i++) totalDur += kDurs[i];
  r.trackLen = 56;
  for (uint8_t i = 0; i < r.trackLen; i++) {
    float u = (float)i / (float)(r.trackLen - 1);
    float target = u * totalDur;
    uint32_t acc = 0;
    uint8_t ti = 0;
    for (uint8_t k = 0; k < r.turnLen; k++) {
      if (acc + kDurs[k] >= target || k == r.turnLen - 1) {
        ti = k;
        break;
      }
      acc += kDurs[k];
    }
    float phase = constrain((target - acc) / (float)max<uint8_t>(1, kDurs[ti]), 0.0f, 1.0f);
    float sign = (kinds[ti] == 'T') ? 1.0f : -1.0f;
    float gNorm = constrain(kLoads[ti] / 20.0f, 0.55f, 1.25f);
    float macroX = -65.0f * sinf(u * (float)M_PI);
    float x = constrain(500.0f + macroX + sinf(phase * (float)M_PI) * sign * 245.0f * gNorm, 110.0f, 890.0f);
    float y = 20.0f + u * 960.0f;
    float spd = 22.0f + sinf(u * (float)M_PI * 0.85f) * 26.5f;
    r.track[i] = {(uint16_t)lroundf(x), (uint16_t)lroundf(y), (uint16_t)lroundf(spd)};
  }

  strlcpy(
      r.coachText,
      "Run 5 on Catedral 2000: 35s, avg 37.6 km/h, top 48.5 km/h. Toe med 38 deg vs Heel 31 deg (peak 51 deg), chatter 0.79G firm snow. Heel turns ran narrower than toe. Sink hips earlier and stack pressure on the heel edge.",
      sizeof(r.coachText));
  r.updatedAtMs = millis();
}

inline void seedTremblantDemoRun(CharmRunData& r) {
  memset(&r, 0, sizeof(r));
  r.ordinal = 4;
  strlcpy(r.sport, "snowboard", sizeof(r.sport));
  r.imperial = false;
  strlcpy(r.trail, "Flying Mile", sizeof(r.trail));
  strlcpy(r.diff, "blue", sizeof(r.diff));
  r.topSpeedKmh = 68.4f;
  r.avgSpeedKmh = 46.6f;
  r.toeEdgeMedDeg = 41.5f;
  r.heelEdgeMedDeg = 39.8f;
  r.peakEdgeDeg = 56.0f;
  r.trackImuFused = true;
  r.turnCount = 28;
  r.toeCount = 14;
  r.heelCount = 14;
  r.switchCount = 2;
  r.dropM = 312;
  r.distM = 1840;
  r.durSec = 142;
  r.peakG = 2.1f;
  r.chatterG = 0.18f;

  const char* kinds = "THTHTHTHTHTHTHTHTHTHthTHTHTH";
  static const uint8_t kLoads[28] = {
      11, 12, 14, 13, 16, 15, 18, 17, 20, 19, 21, 20, 19, 18,
      18, 17, 17, 16, 16, 15, 13, 12, 16, 15, 15, 14, 12, 10};
  static const uint8_t kDurs[28] = {
      26, 28, 31, 29, 34, 32, 38, 36, 41, 39, 44, 40, 35, 34,
      32, 31, 29, 28, 26, 24, 20, 19, 31, 30, 27, 25, 22, 18};
  r.turnLen = 28;
  strlcpy(r.turnKinds, kinds, sizeof(r.turnKinds));
  memcpy(r.turnLoads10, kLoads, r.turnLen);
  memcpy(r.turnDurs10, kDurs, r.turnLen);

  uint32_t totalDur = 0;
  for (uint8_t i = 0; i < r.turnLen; i++) totalDur += kDurs[i];
  r.trackLen = 60;
  for (uint8_t i = 0; i < r.trackLen; i++) {
    float u = (float)i / (float)(r.trackLen - 1);
    float target = u * totalDur;
    uint32_t acc = 0;
    uint8_t ti = 0;
    for (uint8_t k = 0; k < r.turnLen; k++) {
      if (acc + kDurs[k] >= target || k == r.turnLen - 1) {
        ti = k;
        break;
      }
      acc += kDurs[k];
    }
    float phase = constrain((target - acc) / (float)max<uint8_t>(1, kDurs[ti]), 0.0f, 1.0f);
    char ck = kinds[ti];
    float sign = (ck == 'T' || ck == 't') ? 1.0f : -1.0f;
    float gNorm = constrain(kLoads[ti] / 18.0f, 0.55f, 1.25f);
    float x = constrain(500.0f + sinf(phase * (float)M_PI) * sign * 240.0f * gNorm, 110.0f, 890.0f);
    float y = 20.0f + u * 960.0f;
    float spd = 22.0f + sinf(u * (float)M_PI) * 46.4f;
    r.track[i] = {(uint16_t)lroundf(x), (uint16_t)lroundf(y), (uint16_t)lroundf(spd)};
  }

  strlcpy(
      r.coachText,
      "Run 4 on Flying Mile: 2m 22s, 312 m vert, avg 46.6 km/h, top 68.4 km/h. Toe med 42 deg vs Heel 40 deg (peak 56 deg) on smooth 0.18G snow. Mach Chicken pace with 95% symmetry. Hold front-knee flexion on the switch pair.",
      sizeof(r.coachText));
  r.updatedAtMs = millis();
}
