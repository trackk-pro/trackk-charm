#include <Arduino.h>
#include <ArduinoJson.h>
#include <Wire.h>

#include "audio_coach.h"
#include "ble_usb_link.h"
#include "charm_config.h"
#include "charm_prefs.h"
#include "charm_state.h"
#include "display_ui.h"
#include "pmu_axp2101.h"
#include "storage_vault.h"
#include "touch_imu.h"

// Trackk "The Charm" v0.4.0 hardware-agnostic ESP32-S3 AMOLED firmware.
// Dual-mic chairlift voice memos + quick-tags + offline Ask Coach + 19.9 MB LittleFS + auto-SD Vault.
// Inspired by Paul O'Brien (@paulobrien / MoDaCo) and his Waveshare Muse Gadget work.

static constexpr uint32_t POCKET_SLEEP_BAT_MS = 30000;
static constexpr uint32_t POCKET_SLEEP_USB_MS = 60000;
static constexpr uint32_t AUTO_OFF_UNLINKED_MS = 30UL * 60UL * 1000UL;
static constexpr uint16_t LOW_BAT_SHUTDOWN_MV = 3400;
static constexpr int LOW_BAT_SHUTDOWN_PCT = 4;
static constexpr uint8_t LOW_BAT_STRIKES_REQUIRED = 3;
static constexpr uint32_t QUICK_TAG_WINDOW_MS = 5000;
static constexpr uint32_t BLE_UPLINK_CHUNK_INTERVAL_MS = 12;
static constexpr size_t BLE_UPLINK_CHUNK_PAYLOAD = 176;
static constexpr uint8_t kVolSteps[5] = {0, 35, 55, 75, 95};

static CharmPmu gPmu;
static CharmDisplayUi gUi;
static CharmTouchImu gInput;
static CharmAudioCoach gAudio;
static CharmBleUsbLink gLink;
static CharmPrefs gPrefs;
static CharmStorageVault gVault;

static CharmSettings gSettings;
static CharmRunData gRuns[CharmPrefs::kMaxSavedRuns];
static uint8_t gRunCount = 0;
static uint8_t gRunIdx = 0;
static bool gHasRealRuns = false;

static CharmRecState gRec;
static CharmHwStatus gHw;
static CharmVoiceUiState gVoice;

static uint8_t gPage = 0;
static TrackLensMode gTrackLens = LENS_SPEED;
static uint8_t gCoachScroll = 0;
static bool gFlipped180 = false;
static bool gSwallowWakeTouch = false;

static uint32_t gLastActivityMs = 0;
static uint32_t gLastKeepaliveMs = 0;
static uint32_t gLastRenderMs = 0;
static uint32_t gLastPmuMs = 0;
static uint8_t gLowBatStrikes = 0;
static uint8_t gHoldBeepStep = 0;
static bool gDirty = true;

// Screen 5 voice memo capture & Quick-Tag state
static bool gScreen4TouchActive = false;
static bool gPuckHitMic = false;
static bool gPuckStartedRec = false;
static bool gPuckStopOnRelease = false;
static int16_t gPuckStartX = 0;
static int16_t gPuckStartY = 0;
static uint32_t gPuckDownAtMs = 0;
static uint32_t gPendingTagMemoId = 0;
static uint32_t gQuickTagStartMs = 0;
static uint8_t gLastCoachChip = 0xFF;
static bool gLastCoachReplyWasStream = false;
static volatile bool gCoachStreamPacketSeen = false;
static uint32_t gCoachFallbackAtMs = 0;
static uint8_t gCoachFallbackChip = 0xFF;
static uint32_t gCoachVoiceTimeoutAtMs = 0;
static constexpr uint32_t COACH_PHONE_REPLY_TIMEOUT_MS = 3200;
static constexpr uint32_t COACH_VOICE_REPLY_TIMEOUT_MS = 15000;

// Non-blocking BLE memo uplink state machine
enum UplinkPhase : uint8_t {
  UPLINK_IDLE = 0,
  UPLINK_OFFERED = 1,
  UPLINK_STREAMING = 2,
  UPLINK_WAIT_ACK = 3,
};
static UplinkPhase gUplinkPhase = UPLINK_IDLE;
static CharmMemoMeta gUplinkMeta{};
static uint32_t gUplinkOffset = 0;
static uint16_t gUplinkSeq = 0;
static uint32_t gUplinkLastStepMs = 0;
static uint32_t gUplinkPhaseStartMs = 0;
static uint32_t gUplinkBackoffUntilMs = 0;
static uint8_t gUplinkNotifyRetries = 0;
static uint32_t gLastUplinkTriedId = 0;
static constexpr uint8_t kSdMirrorQueueCap = 8;
static uint32_t gSdMirrorQueue[kSdMirrorQueueCap] = {};
static uint8_t gSdMirrorCount = 0;

static void enqueueSdMirror(uint32_t id) {
  if (id == 0) return;
  for (uint8_t i = 0; i < gSdMirrorCount; i++) {
    if (gSdMirrorQueue[i] == id) return;
  }
  if (gSdMirrorCount >= kSdMirrorQueueCap) {
    uint32_t flushId = gSdMirrorQueue[0];
    for (uint8_t i = 0; i + 1 < gSdMirrorCount; i++) {
      gSdMirrorQueue[i] = gSdMirrorQueue[i + 1];
    }
    gSdMirrorCount--;
    gVault.mirrorMemoByIdToSd(flushId);
  }
  gSdMirrorQueue[gSdMirrorCount++] = id;
}

static uint32_t popSdMirror() {
  if (gSdMirrorCount == 0) return 0;
  uint32_t id = gSdMirrorQueue[0];
  for (uint8_t i = 0; i + 1 < gSdMirrorCount; i++) {
    gSdMirrorQueue[i] = gSdMirrorQueue[i + 1];
  }
  gSdMirrorCount--;
  return id;
}

static CharmRunData& activeRun() {
  return gRuns[gRunIdx < gRunCount ? gRunIdx : 0];
}

static void refreshVoiceVaultCounts() {
  gVoice.totalMemoCount = gVault.totalMemoCount();
  gVoice.unsyncedCount = gVault.unsyncedMemoCount();
  gVoice.lastMemoDurSec = gVault.latestMemoDurSec();
  gVoice.hasCoachReply = gVault.hasSavedCoachReply() || (gVoice.coachReply[0] != '\0');
}

static uint8_t currentCoachMaxScroll() {
  const CharmRunData& r = activeRun();
  RunCoachInsight insight = analyzeRunCoaching(
      r, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
  char fullCoach[MAX_COACH_TEXT];
  buildDefaultCoachText(r, insight, fullCoach, sizeof(fullCoach));
  CoachWrappedLines wrapped = wrapCoachText(fullCoach, gUi.layout().coachLineChars);
  uint8_t vis = gUi.layout().coachVisLines;
  return (wrapped.count > vis) ? (wrapped.count - vis) : 0;
}

static void markActive() {
  gLastActivityMs = millis();
  gLastKeepaliveMs = gLastActivityMs;
  if (!gUi.isScreenOn()) {
    gUi.setScreenOn(true);
    gDirty = true;
  }
}

static void finishVoiceCapture(bool allowQuickTag = true);
static void resetUplinkState(uint32_t backoffMs = 0);

static void shutdownWithSplash(const char* title, const char* sub, uint16_t borderCol) {
  if (gAudio.isRecording()) {
    finishVoiceCapture(false);
  }
  gAudio.stopSpeaking();
  gAudio.playTone(659, 80);
  gAudio.playTone(440, 120);
  gUi.showShutdownSplash(title, sub, borderCol);
  delay(700);
  gUi.setScreenOn(false);
  delay(80);
  gPmu.powerOff();
}

static void startVoiceCapture(bool playStartChirp = true) {
  if (!gHw.micOk || gAudio.isRecording()) return;
  markActive();
  gVoice.showQuickTags = false;
  if (gPendingTagMemoId > 0) {
    enqueueSdMirror(gPendingTagMemoId);
    gPendingTagMemoId = 0;
  }
  if (playStartChirp) {
    gAudio.playTone(784, 45);
    delay(65);
  }
  if (gAudio.startCapture()) {
    gVoice.recording = true;
    gVoice.recElapsedMs = 0;
    gVoice.micLevel = 0;
    gVoice.windCutPct = 0;
    gDirty = true;
  }
}

static void finishVoiceCapture(bool allowQuickTag) {
  const uint8_t* buf = nullptr;
  size_t bytes = 0;
  uint16_t durMs = 0;
  bool ok = gAudio.stopCapture(buf, bytes, durMs);
  gVoice.recording = false;
  gVoice.micLevel = 0;
  gDirty = true;

  if (!ok || durMs < 420 || bytes < 750) {
    gAudio.playTone(392, 70);
    return;
  }

  uint32_t memoId = gVault.saveMemo(
      buf, bytes, durMs, activeRun().ordinal, (uint8_t)gVoice.mode, QTAG_NONE, gHw);
  refreshVoiceVaultCounts();
  if (memoId == 0) {
    // Spool full of unsynced memos: warn rider instead of silently evicting prior unsynced audio
    gAudio.playTone(330, 90);
    gAudio.playTone(262, 130);
    return;
  }
  gAudio.playTone(880, 60);

  if (allowQuickTag && gVoice.mode == VOICE_MODE_MEMO) {
    gPendingTagMemoId = memoId;
    gVoice.showQuickTags = true;
    gQuickTagStartMs = millis();
    gVoice.quickTagRemainMs = QUICK_TAG_WINDOW_MS;
  } else {
    gPendingTagMemoId = 0;
    gVoice.showQuickTags = false;
    if (gVoice.mode == VOICE_MODE_COACH) {
      gVault.clearStaleUnsyncedCoachQuestions(memoId);
      refreshVoiceVaultCounts();
      if (gUplinkPhase != UPLINK_IDLE && gUplinkMeta.mode != VOICE_MODE_COACH) {
        resetUplinkState(0);
      }
      gLastUplinkTriedId = 0;
      gCoachFallbackAtMs = 0;
      gCoachFallbackChip = 0xFF;
      if (gHw.bleConnected) {
        strlcpy(gVoice.coachQuestion, "ASKING COACH...", sizeof(gVoice.coachQuestion));
        strlcpy(gVoice.coachReply,
                gSettings.onlineCoach ? "Sending voice question (Online mode)..."
                                      : "Sending voice question (Offline mode)...",
                sizeof(gVoice.coachReply));
        gCoachVoiceTimeoutAtMs = millis() + COACH_VOICE_REPLY_TIMEOUT_MS;
      } else {
        strlcpy(gVoice.coachQuestion, "PHONE OFFLINE", sizeof(gVoice.coachQuestion));
        strlcpy(gVoice.coachReply,
                "Link Trackk over Bluetooth for spoken Q&A, or tap VS PREV, EDGES, or DAY BEST.",
                sizeof(gVoice.coachReply));
        gCoachVoiceTimeoutAtMs = 0;
        gAudio.playTone(440, 60);
      }
      gDirty = true;
    }
    enqueueSdMirror(memoId);
    gUplinkBackoffUntilMs = 0;
  }
  gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
}

static void applyQuickTagAndClose(uint8_t tag) {
  uint32_t finalizedId = gPendingTagMemoId;
  if (finalizedId > 0 && tag != QTAG_NONE) {
    gVault.setMemoTag(finalizedId, tag);
    gVoice.lastTag = tag;
    gAudio.playTone(988, 45);
  }
  gPendingTagMemoId = 0;
  gVoice.showQuickTags = false;
  gVoice.quickTagRemainMs = 0;
  if (finalizedId > 0) {
    enqueueSdMirror(finalizedId);
  }
  gUplinkBackoffUntilMs = 0;
  gDirty = true;
}

static bool isShowingCoachReplyCard() {
  return (gVoice.mode == VOICE_MODE_COACH) && !gAudio.isRecording() && (gVoice.coachReply[0] != '\0');
}

static void populateLocalCoachCard(int chip) {
  const CharmRunData& cur = activeRun();
  const char* unit = cur.imperial ? "mph" : "km/h";
  const float scale = cur.imperial ? 0.621371f : 1.0f;
  RunCoachInsight insight = analyzeRunCoaching(
      cur, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);

  if (chip == 1) {
    strlcpy(gVoice.coachQuestion, "EDGES", sizeof(gVoice.coachQuestion));
    if (cur.toeEdgeMedDeg > 0.5f || cur.heelEdgeMedDeg > 0.5f) {
      snprintf(
          gVoice.coachReply, sizeof(gVoice.coachReply),
          "%s. Toe %.0f / Heel %.0f deg (pk %.0f). %s.",
          insight.headline, cur.toeEdgeMedDeg, cur.heelEdgeMedDeg, cur.peakEdgeDeg, insight.detail);
    } else {
      snprintf(
          gVoice.coachReply, sizeof(gVoice.coachReply),
          "%s. Toe %.1fG / Heel %.1fG, sym %d%%. %s.",
          insight.headline, insight.toeAvgG, insight.heelAvgG, insight.symmetryPct, insight.detail);
    }
  } else if (chip == 2) {
    strlcpy(gVoice.coachQuestion, "DAY BEST", sizeof(gVoice.coachQuestion));
    uint8_t bestIdx = 0;
    for (uint8_t i = 1; i < gRunCount; i++) {
      if (gRuns[i].topSpeedKmh > gRuns[bestIdx].topSpeedKmh) bestIdx = i;
    }
    const CharmRunData& best = gRuns[bestIdx];
    snprintf(
        gVoice.coachReply, sizeof(gVoice.coachReply),
        "Run %u (%s) %.1f %s, %u turns, %.1fG (%u saved).",
        (unsigned)best.ordinal, best.trail, best.topSpeedKmh * scale, unit,
        (unsigned)best.turnCount, best.peakG, (unsigned)gRunCount);
  } else {
    strlcpy(gVoice.coachQuestion, "VS PREV RUN", sizeof(gVoice.coachQuestion));
    if (gRunCount >= 2) {
      uint8_t prevIdx = (uint8_t)((gRunIdx + 1) % gRunCount);
      const CharmRunData& prev = gRuns[prevIdx];
      float delta = (cur.topSpeedKmh - prev.topSpeedKmh) * scale;
      int turnDiff = (int)cur.turnCount - (int)prev.turnCount;
      snprintf(
          gVoice.coachReply, sizeof(gVoice.coachReply),
          "Run %u %.1f %s (%+.1f vs Run %u). %u turns (%+d). %s.",
          (unsigned)cur.ordinal, cur.topSpeedKmh * scale, unit, delta,
          (unsigned)prev.ordinal, (unsigned)cur.turnCount, turnDiff, insight.headline);
    } else {
      snprintf(
          gVoice.coachReply, sizeof(gVoice.coachReply),
          "Run %u: %.1f %s, %u turns, sym %d%%. Send another run from Trackk to compare.",
          (unsigned)cur.ordinal, cur.topSpeedKmh * scale, unit,
          (unsigned)cur.turnCount, insight.symmetryPct);
    }
  }
  gVoice.hasCoachReply = true;
  gLastCoachChip = (uint8_t)chip;
  gLastCoachReplyWasStream = false;
}

static void replaySavedVoiceAudio() {
  if (gAudio.isRecording()) return;
  if (gAudio.isSpeaking()) {
    gAudio.stopSpeaking();
    gDirty = true;
    return;
  }
  static uint8_t* sReplayScratch = nullptr;
  if (!sReplayScratch) {
    sReplayScratch = (uint8_t*)ps_malloc(CharmAudioCoach::kStreamCap);
  }
  if (!sReplayScratch) return;
  size_t len = 0;
  if (gVoice.mode == VOICE_MODE_COACH) {
    if (gLastCoachReplyWasStream || gLastCoachChip == 0xFF) {
      len = gVault.loadLatestCoachReply(sReplayScratch, CharmAudioCoach::kStreamCap);
    }
    if (len > 0) {
      gAudio.playAdpcmBuffer(sReplayScratch, len);
      gDirty = true;
    } else {
      uint8_t chip = (gLastCoachChip <= 2) ? gLastCoachChip : 0;
      gAudio.speakCoachTopic(chip, gRuns, gRunCount, gRunIdx);
      gDirty = true;
    }
    return;
  }
  len = gVault.loadLatestMemo(sReplayScratch, CharmAudioCoach::kStreamCap);
  if (len > 0) {
    gAudio.playAdpcmBuffer(sReplayScratch, len);
    gDirty = true;
  } else {
    gAudio.playTone(440, 50);
  }
}

static void resetUplinkState(uint32_t backoffMs) {
  gUplinkPhase = UPLINK_IDLE;
  gUplinkOffset = 0;
  gUplinkSeq = 0;
  gUplinkNotifyRetries = 0;
  gVoice.syncing = false;
  gVoice.syncPct = 0;
  if (backoffMs > 0) {
    gUplinkBackoffUntilMs = millis() + backoffMs;
  }
  gDirty = true;
}

static void pumpBleMemoUplink(uint32_t now) {
  if (!gHw.bleConnected) {
    gLastUplinkTriedId = 0;
  }
  if (!gHw.bleConnected || gAudio.isRecording()) {
    if (gUplinkPhase != UPLINK_IDLE) {
      resetUplinkState(2000);
    }
    return;
  }

  if (gUplinkPhase == UPLINK_IDLE) {
    if (gVoice.showQuickTags) return;
    if ((int32_t)(now - gUplinkBackoffUntilMs) < 0) return;
    CharmMemoMeta next{};
    if (!gVault.nextUnsyncedMemo(next, gPendingTagMemoId, gLastUplinkTriedId)) return;

    gUplinkMeta = next;
    gUplinkOffset = 0;
    gUplinkSeq = 0;
    gUplinkPhase = UPLINK_OFFERED;
    gUplinkPhaseStartMs = now;
    gVoice.syncing = true;
    gVoice.syncPct = 0;
    gDirty = true;

    JsonDocument doc;
    doc["t"] = "memo_start";
    doc["id"] = gUplinkMeta.id;
    doc["ord"] = gUplinkMeta.runOrd;
    doc["mode"] = (gUplinkMeta.mode == VOICE_MODE_COACH) ? "coach" : "memo";
    doc["tag"] = quickTagSlug(gUplinkMeta.quickTag);
    doc["dur"] = gUplinkMeta.durMs;
    doc["bytes"] = gUplinkMeta.bytes;
    doc["crc"] = gUplinkMeta.crc32;
    String out;
    serializeJson(doc, out);
    gLink.sendJson(out);
    return;
  }

  if (gUplinkPhase == UPLINK_OFFERED) {
    if (now - gUplinkPhaseStartMs > 6000) {
      gLastUplinkTriedId = gUplinkMeta.id;
      uint32_t backoff = (gVault.otherUnsyncedCount(gUplinkMeta.id, gPendingTagMemoId) > 0) ? 500 : 15000;
      resetUplinkState(backoff);
    }
    return;
  }

  if (gUplinkPhase == UPLINK_STREAMING) {
    uint32_t paceMs = (gUplinkNotifyRetries > 0) ? 25 : BLE_UPLINK_CHUNK_INTERVAL_MS;
    if (now - gUplinkLastStepMs < paceMs) return;
    gUplinkLastStepMs = now;

    if (gUplinkOffset < gUplinkMeta.bytes) {
      size_t payloadCap = min<size_t>(BLE_UPLINK_CHUNK_PAYLOAD, gLink.maxBinaryPayloadBytes());
      uint8_t pkt[3 + BLE_UPLINK_CHUNK_PAYLOAD];
      size_t want = min<size_t>(payloadCap, gUplinkMeta.bytes - gUplinkOffset);
      size_t got = gVault.readMemoChunk(gUplinkMeta.id, gUplinkOffset, pkt + 3, want);
      if (got == 0) {
        resetUplinkState(8000);
        return;
      }
      pkt[0] = 0xAE;
      pkt[1] = (uint8_t)(gUplinkSeq & 0xFF);
      pkt[2] = (uint8_t)((gUplinkSeq >> 8) & 0xFF);
      if (!gLink.sendBinaryNotify(pkt, 3 + got)) {
        if (++gUplinkNotifyRetries >= 5) {
          resetUplinkState(4000);
        }
        return;
      }
      gUplinkNotifyRetries = 0;
      gUplinkOffset += got;
      gUplinkSeq++;
      uint8_t pct = (uint8_t)min<uint32_t>(100UL, (gUplinkOffset * 100UL) / max<uint32_t>(1UL, gUplinkMeta.bytes));
      if (pct != gVoice.syncPct) {
        gVoice.syncPct = pct;
        gDirty = true;
      }
    } else {
      gUplinkPhase = UPLINK_WAIT_ACK;
      gUplinkPhaseStartMs = now;
      JsonDocument doc;
      doc["t"] = "memo_end";
      doc["id"] = gUplinkMeta.id;
      doc["crc"] = gUplinkMeta.crc32;
      String out;
      serializeJson(doc, out);
      gLink.sendJson(out);
    }
    return;
  }

  if (gUplinkPhase == UPLINK_WAIT_ACK) {
    if (now - gUplinkPhaseStartMs > 12000) {
      gLastUplinkTriedId = gUplinkMeta.id;
      uint32_t backoff = (gVault.otherUnsyncedCount(gUplinkMeta.id, gPendingTagMemoId) > 0) ? 500 : 10000;
      resetUplinkState(backoff);
    }
  }
}

static void applyAndSaveVolume(int dir) {
  uint8_t nextVol = gSettings.volumePct;
  if (dir > 0) {
    if (gSettings.audioMode == AUDIO_MODE_MUTE) {
      gSettings.audioMode = AUDIO_MODE_VOICE;
    }
    nextVol = (gSettings.volumePct >= kVolSteps[4]) ? gSettings.volumePct : kVolSteps[4];
    for (int i = 0; i < 5; i++) {
      if (kVolSteps[i] > gSettings.volumePct) {
        nextVol = kVolSteps[i];
        break;
      }
    }
  } else if (dir < 0) {
    nextVol = kVolSteps[0];
    for (int i = 4; i >= 0; i--) {
      if (kVolSteps[i] < gSettings.volumePct) {
        nextVol = kVolSteps[i];
        break;
      }
    }
  }
  gSettings.volumePct = nextVol;
  if (gSettings.volumePct == 0) {
    gSettings.audioMode = AUDIO_MODE_MUTE;
  }
  gAudio.applyAudioSettings(gSettings.volumePct, (CharmAudioMode)gSettings.audioMode);
  gPrefs.saveSettings(gSettings);
  gAudio.playTone(dir > 0 ? 880 : 587, 55);
  gDirty = true;
}

static void cycleAndSaveAudioMode() {
  gSettings.audioMode = (uint8_t)((gSettings.audioMode + 1) % 3);
  if (gSettings.audioMode != AUDIO_MODE_MUTE && gSettings.volumePct == 0) {
    gSettings.volumePct = 55;
  }
  gAudio.applyAudioSettings(gSettings.volumePct, (CharmAudioMode)gSettings.audioMode);
  gPrefs.saveSettings(gSettings);
  gAudio.playTone(740, 55);
  gDirty = true;
}

static void cycleSavedRun() {
  if (gRunCount <= 1) return;
  gRunIdx = (uint8_t)((gRunIdx + 1) % gRunCount);
  gCoachScroll = 0;
  gPrefs.saveActiveIndex(gRunIdx, gHasRealRuns);
  gAudio.playTone(700, 30);
  gDirty = true;
}

static void applyIncomingJson(const char* raw, size_t len) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, raw, len);
  if (err) return;

  const char* t = doc["t"] | "";
  if (strcmp(t, "ping") == 0) {
    gPmu.readStatus(gHw);
    gVault.refreshLfsStats(gHw);
    gHw.bleConnected = gLink.isConnected();
    gLink.sendHello(gHw, gSettings, gRunCount);
    gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
    gLink.sendNetStatus(gSettings.onlineCoach);
    return;
  }
  if (strcmp(t, "net") == 0) {
    if (!doc["on"].is<bool>() && !doc["on"].is<int>()) {
      return;
    }
    bool nextOnline = doc["on"].is<bool>() ? doc["on"].as<bool>() : (doc["on"].as<int>() != 0);
    if (gSettings.onlineCoach != nextOnline) {
      gSettings.onlineCoach = nextOnline;
      gPrefs.saveSettings(gSettings);
      gDirty = true;
    }
    return;
  }
  if (strcmp(t, "pmu") == 0) {
    gPmu.readStatus(gHw);
    gLink.sendPmuStatus(gHw);
    return;
  }
  if (strcmp(t, "storage") == 0 || strcmp(t, "sd_probe") == 0) {
    if (strcmp(t, "sd_probe") == 0) {
      gAudio.stopSpeaking();
      gVault.probeSdCard(gHw);
    }
    gVault.refreshLfsStats(gHw);
    refreshVoiceVaultCounts();
    gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
    gDirty = true;
    return;
  }
  if (strcmp(t, "pmu_reset_gauge") == 0) {
    gPmu.resetFuelGauge();
    delay(150);
    gPmu.readStatus(gHw);
    gLink.sendPmuStatus(gHw);
    return;
  }
  if (strcmp(t, "memo_pull") == 0) {
    uint32_t reqId = doc["id"] | 0UL;
    if (gUplinkPhase == UPLINK_OFFERED && reqId == gUplinkMeta.id) {
      gUplinkPhase = UPLINK_STREAMING;
      gUplinkOffset = 0;
      gUplinkSeq = 0;
      gUplinkLastStepMs = 0;
      gUplinkPhaseStartMs = millis();
    }
    return;
  }
  if (strcmp(t, "memo_ack") == 0) {
    uint32_t ackId = doc["id"] | 0UL;
    bool ok = (doc["ok"] | 0) != 0;
    if ((gUplinkPhase == UPLINK_WAIT_ACK || gUplinkPhase == UPLINK_OFFERED) && ackId == gUplinkMeta.id) {
      if (ok && gUplinkPhase == UPLINK_WAIT_ACK) {
        bool wasCoach = (gUplinkMeta.mode == VOICE_MODE_COACH);
        gVault.markMemoSynced(ackId);
        refreshVoiceVaultCounts();
        resetUplinkState(250);
        if (wasCoach && gCoachVoiceTimeoutAtMs != 0) {
          gCoachVoiceTimeoutAtMs = millis() + COACH_VOICE_REPLY_TIMEOUT_MS;
        }
        gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
      } else if (!ok) {
        gLastUplinkTriedId = ackId;
        uint32_t backoff = (gVault.otherUnsyncedCount(ackId, gPendingTagMemoId) > 0) ? 350 : 10000;
        resetUplinkState(backoff);
      }
    }
    return;
  }
  if (strcmp(t, "coach_txt") == 0) {
    markActive();
    sanitizeAscii(gVoice.coachQuestion, sizeof(gVoice.coachQuestion), doc["q"] | "");
    sanitizeAscii(gVoice.coachReply, sizeof(gVoice.coachReply), doc["txt"] | "");
    gVoice.hasCoachReply = (gVoice.coachReply[0] != '\0') || gVault.hasSavedCoachReply();
    gVoice.mode = VOICE_MODE_COACH;
    gPage = 4;
    gCoachVoiceTimeoutAtMs = 0;
    if (gVoice.coachReply[0] != '\0') {
      gCoachFallbackAtMs = 0;
      gCoachFallbackChip = 0xFF;
    }
    gDirty = true;
    return;
  }
  if (strcmp(t, "say") == 0) {
    markActive();
    gAudio.speakRunReport(activeRun());
    gDirty = true;
    return;
  }
  if (strcmp(t, "mute") == 0) {
    gAudio.stopSpeaking();
    gDirty = true;
    return;
  }
  if (strcmp(t, "page") == 0) {
    markActive();
    gPage = (uint8_t)((doc["p"] | 0) % CHARM_NUM_PAGES);
    gDirty = true;
    return;
  }
  if (strcmp(t, "run_next") == 0) {
    markActive();
    cycleSavedRun();
    gLink.sendHello(gHw, gSettings, gRunCount);
    return;
  }
  if (strcmp(t, "vol") == 0) {
    markActive();
    if (!doc["v"].isNull()) {
      gSettings.volumePct = (uint8_t)constrain((int)(doc["v"] | gSettings.volumePct), 0, 100);
    }
    if (!doc["m"].isNull()) {
      int m = doc["m"] | gSettings.audioMode;
      if (m >= AUDIO_MODE_VOICE && m <= AUDIO_MODE_MUTE) gSettings.audioMode = (uint8_t)m;
    }
    gAudio.applyAudioSettings(gSettings.volumePct, (CharmAudioMode)gSettings.audioMode);
    gPrefs.saveSettings(gSettings);
    gAudio.playTone(784, 50);
    gDirty = true;
    gLink.sendHello(gHw, gSettings, gRunCount);
    return;
  }
  if (strcmp(t, "bright") == 0) {
    markActive();
    gSettings.dimMode = (doc["dim"] | 0) != 0;
    gUi.setDimMode(gSettings.dimMode);
    gPrefs.saveSettings(gSettings);
    gDirty = true;
    gLink.sendHello(gHw, gSettings, gRunCount);
    return;
  }
  if (strcmp(t, "flip") == 0) {
    markActive();
    gSettings.wakeAndFlip = (doc["on"] | 1) != 0;
    if (!gSettings.wakeAndFlip && gFlipped180) {
      gFlipped180 = false;
      gUi.setFlipped180(false);
    }
    gPrefs.saveSettings(gSettings);
    gDirty = true;
    gLink.sendHello(gHw, gSettings, gRunCount);
    return;
  }
  if (strcmp(t, "rec") == 0) {
    const char* st = doc["st"] | "idle";
    if (strcmp(st, "recording") == 0) gRec.status = REC_RECORDING;
    else if (strcmp(st, "paused") == 0) gRec.status = REC_PAUSED;
    else if (strcmp(st, "lift") == 0) gRec.status = REC_LIFT;
    else gRec.status = REC_IDLE;
    gRec.elapsedSec = doc["sec"] | 0u;
    gRec.runsToday = doc["runs"] | gRec.runsToday;
    gRec.canEndRun = (doc["canEnd"] | 0) != 0;
    gDirty = true;
    return;
  }
  if (strcmp(t, "run") == 0) {
    markActive();
    CharmRunData next{};
    next.ordinal = doc["ord"] | activeRun().ordinal;
    sanitizeAscii(next.sport, sizeof(next.sport), doc["sport"] | "snowboard");
    const char* u = doc["units"] | "metric";
    next.imperial = (strcmp(u, "imperial") == 0);
    sanitizeAscii(next.trail, sizeof(next.trail), doc["trail"] | "Last Run");
    sanitizeAscii(next.diff, sizeof(next.diff), doc["diff"] | "blue");

    next.topSpeedKmh = doc["spd"] | 0.0f;
    next.avgSpeedKmh = doc["avg"] | 0.0f;
    next.toeEdgeMedDeg = doc["tem"] | 0.0f;
    next.heelEdgeMedDeg = doc["hem"] | 0.0f;
    next.peakEdgeDeg = doc["epk"] | 0.0f;
    const char* tsrc = doc["tsrc"] | "";
    next.trackImuFused = (strcmp(tsrc, "gi") == 0);

    next.turnCount = doc["turns"] | 0;
    next.toeCount = doc["toe"] | 0;
    next.heelCount = doc["heel"] | 0;
    next.switchCount = doc["sw"] | 0;
    next.dropM = doc["drop"] | 0;
    next.distM = doc["dist"] | 0;
    next.durSec = doc["dur"] | 0;
    next.peakG = doc["g"] | 0.0f;
    next.chatterG = doc["chat"] | 0.0f;

    JsonArray trk = doc["trk"].as<JsonArray>();
    if (!trk.isNull() && trk.size() >= 6) {
      uint8_t pts = (uint8_t)min<size_t>(trk.size() / 3, MAX_TRACK_POINTS);
      next.trackLen = pts;
      for (uint8_t i = 0; i < pts; i++) {
        next.track[i].x = constrain((int)(trk[i * 3] | 500), 0, 1000);
        next.track[i].y = constrain((int)(trk[i * 3 + 1] | 500), 0, 1000);
        next.track[i].speedKmh = constrain((int)(trk[i * 3 + 2] | 0), 0, 200);
      }
    }

    const char* kinds = doc["kinds"] | "";
    JsonArray loads = doc["loads"].as<JsonArray>();
    JsonArray durs = doc["durs"].as<JsonArray>();
    if (strlen(kinds) > 0 && !loads.isNull()) {
      size_t n = min<size_t>(min<size_t>(strlen(kinds), loads.size()), MAX_TURN_SAMPLES);
      next.turnLen = (uint8_t)n;
      memcpy(next.turnKinds, kinds, n);
      next.turnKinds[n] = '\0';
      for (size_t i = 0; i < n; i++) {
        next.turnLoads10[i] = (uint8_t)constrain((int)(loads[i] | 10), 1, 45);
        if (!durs.isNull() && i < durs.size()) {
          next.turnDurs10[i] = (uint8_t)constrain((int)(durs[i] | 20), 4, 250);
        } else {
          next.turnDurs10[i] = 25;
        }
      }
    }

    const char* cue = doc["cue"] | "";
    if (cue[0] != '\0') {
      sanitizeAscii(next.coachText, sizeof(next.coachText), cue);
    }

    next.updatedAtMs = millis();
    gPrefs.upsertRun(next, gRuns, gRunCount, gRunIdx, gHasRealRuns);
    gVault.archiveRunJsonToSd(next.ordinal, raw, len);
    gCoachScroll = 0;
    gPage = 0;
    gDirty = true;

    if ((doc["speak"] | 1) != 0) {
      gAudio.speakRunReport(activeRun());
    } else {
      gAudio.playTone(880, 75);
    }
    gLink.sendHello(gHw, gSettings, gRunCount);
  }
}

void setup() {
  // Never block on while (!Serial) so the Charm boots standalone on LiPo battery.
  Serial.begin(115200);
  delay(250);

  gPrefs.loadAll(gSettings, gRuns, gRunCount, gRunIdx, gHasRealRuns);

  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 400000);

  // 1. Pulse TCA9554 panel/touch reset on boards using an I2C expander, then enable AXP2101 rails.
#if CHARM_HAS_TCA9554
  CharmPmu::resetTca9554(Wire);
#endif
  gHw.pmuOk = gPmu.begin(Wire);
  gPmu.readStatus(gHw);

  // 2. Display (board-profile QSPI AMOLED with PSRAM Arduino_Canvas + persisted brightness)
  gHw.displayOk = gUi.begin(gSettings.dimMode);

  // 3. Touch, 6-axis IMU, and physical BOOT button
  gHw.touchOk = gInput.beginTouch(Wire);
  gHw.imuOk = gInput.beginImu(Wire);
  gInput.beginBootButton();

  // 4. Two-layer Storage (internal LittleFS + optional hot-detected MicroSD Pro Vault)
  gVault.begin(gHw);
  refreshVoiceVaultCounts();
  gLastCoachReplyWasStream = gVault.hasSavedCoachReply();

  // 5. Audio Codec (ES8311 + ES7210 dual-mic ADC on Core 1 I2C, full-duplex I2S on Core 0)
  gHw.audioOk = gAudio.begin(Wire, gSettings.volumePct, (CharmAudioMode)gSettings.audioMode);
  gHw.micOk = gAudio.isMicOk();
  gAudio.setCustomClipLoader([](uint8_t clipId, uint8_t* dst, size_t cap) -> size_t {
    return gVault.loadCustomVoiceClip(clipId, dst, cap);
  });

  // 6. BLE 5.0 GATT Peripheral + USB Serial link
  gHw.bleOk = gLink.begin(
      applyIncomingJson,
      [](const uint8_t* data, size_t len) {
        if (len >= 5 && data[0] == 0xAD) {
          gCoachStreamPacketSeen = true;
        }
        gAudio.receiveStreamPacket(data, len);
      });

  gLastActivityMs = millis();
  gLastKeepaliveMs = gLastActivityMs;
  gUi.render(gPage, activeRun(), gRunIdx, gRunCount, gRec, gHw, gSettings, gVoice,
             false, 0, gTrackLens, gCoachScroll, 0);

  if (gHw.audioOk) {
    gAudio.playStartupChimeAndGreeting();
  }
  gLink.sendHello(gHw, gSettings, gRunCount);
  gLink.sendPmuStatus(gHw);
  gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
  gLink.sendNetStatus(gSettings.onlineCoach);
}

void loop() {
  uint32_t now = millis();

  // 1. Drain USB Serial & BLE JSON messages
  gLink.poll();
  bool conn = gLink.isConnected();
  if (conn != gHw.bleConnected) {
    gHw.bleConnected = conn;
    if (!conn && gRec.status != REC_IDLE) {
      gRec.status = REC_IDLE;
      gRec.canEndRun = false;
    }
    if (conn) {
      gUplinkBackoffUntilMs = now + 1200;
    } else {
      resetUplinkState(0);
    }
    gDirty = true;
  }

  if (gCoachStreamPacketSeen) {
    gCoachStreamPacketSeen = false;
    gCoachFallbackAtMs = 0;
    gCoachFallbackChip = 0xFF;
    gCoachVoiceTimeoutAtMs = 0;
    gLastCoachReplyWasStream = true;
  }

  if (gCoachVoiceTimeoutAtMs != 0) {
    if (gUplinkPhase != UPLINK_IDLE && gUplinkMeta.mode == VOICE_MODE_COACH) {
      gCoachVoiceTimeoutAtMs = now + COACH_VOICE_REPLY_TIMEOUT_MS;
    } else if ((int32_t)(now - gCoachVoiceTimeoutAtMs) >= 0) {
      gCoachVoiceTimeoutAtMs = 0;
      if (gVoice.mode == VOICE_MODE_COACH && !gAudio.isRecording()) {
        strlcpy(gVoice.coachQuestion, "NO PHONE REPLY", sizeof(gVoice.coachQuestion));
        strlcpy(gVoice.coachReply,
                "Check Trackk Bluetooth and Mic permission on phone, or tap a chip below.",
                sizeof(gVoice.coachReply));
        gAudio.playTone(392, 65);
        gDirty = true;
      }
    }
  }

  // Archive incoming streamed Coach voice replies to LittleFS + optional MicroSD
  const uint8_t* streamDoneBuf = nullptr;
  size_t streamDoneLen = 0;
  if (gAudio.consumeCompletedStream(streamDoneBuf, streamDoneLen)) {
    gLastCoachReplyWasStream = true;
    gVault.saveCoachReply(streamDoneBuf, streamDoneLen, gHw);
    refreshVoiceVaultCounts();
    gDirty = true;
  }

  // Fallback to onboard voice bank if phone did not stream Coach audio in time
  if (gCoachFallbackAtMs != 0 && (int32_t)(now - gCoachFallbackAtMs) >= 0) {
    uint8_t chip = gCoachFallbackChip;
    gCoachFallbackAtMs = 0;
    gCoachFallbackChip = 0xFF;
    if (chip <= 2 && !gAudio.isRecording() && !gAudio.isSpeaking()) {
      gAudio.speakCoachTopic(chip, gRuns, gRunCount, gRunIdx);
      gDirty = true;
    }
  }

  // Handle 30s auto-stop on active voice memo recording
  if (gAudio.didCaptureAutoStop()) {
    finishVoiceCapture();
  }
  if (gAudio.isRecording()) {
    gVoice.recording = true;
    gVoice.recElapsedMs = gAudio.captureElapsedMs();
    gVoice.micLevel = gAudio.micLevel();
    gVoice.windCutPct = gAudio.windCutPct();
    gLastActivityMs = now;
    gLastKeepaliveMs = now;
  }

  // Handle 5-second post-memo Quick-Tag auto-dismiss
  if (gVoice.showQuickTags) {
    uint32_t elapsed = now - gQuickTagStartMs;
    if (elapsed >= QUICK_TAG_WINDOW_MS) {
      applyQuickTagAndClose(QTAG_NONE);
    } else {
      gVoice.quickTagRemainMs = QUICK_TAG_WINDOW_MS - elapsed;
    }
  }

  // 2. Poll AXP2101 PWR key + periodic battery telemetry (Core 1 I2C)
  if (gHw.usbVbus || gHw.bleConnected || gRec.status != REC_IDLE || gAudio.isSpeaking() ||
      gAudio.isRecording() || gUplinkPhase != UPLINK_IDLE) {
    gLastKeepaliveMs = now;
  }
  bool pwrShort = false, pwrLong = false;
  gPmu.pollPowerKey(pwrShort, pwrLong);
  if (pwrLong) {
    shutdownWithSplash("POWER OFF", "Click PWR to wake", COL_RED);
  } else if (pwrShort) {
    gUi.setScreenOn(!gUi.isScreenOn());
    if (gUi.isScreenOn()) {
      gLastActivityMs = now;
      gLastKeepaliveMs = now;
      gDirty = true;
    }
  }
  if (now - gLastPmuMs >= 5000) {
    gLastPmuMs = now;
    int oldBat = gHw.batteryPct;
    bool oldUsb = gHw.usbVbus;
    bool oldChg = gHw.charging;
    uint8_t oldSt = gHw.chargerStatus;
    uint16_t oldMvBucket = gHw.battMv / 20;
    gPmu.readStatus(gHw);
    if (oldBat != gHw.batteryPct || oldUsb != gHw.usbVbus ||
        oldChg != gHw.charging || oldSt != gHw.chargerStatus ||
        oldMvBucket != gHw.battMv / 20) {
      gDirty = true;
    }
    bool validBattMv = (gHw.battMv >= 2500);
    bool criticallyLow = !gHw.usbVbus && gHw.battConnected && validBattMv &&
                         (gHw.battMv <= LOW_BAT_SHUTDOWN_MV ||
                          (gHw.battMv <= 3550 && gHw.batteryPct <= LOW_BAT_SHUTDOWN_PCT));
    if (criticallyLow) {
      if (++gLowBatStrikes >= LOW_BAT_STRIKES_REQUIRED) {
        shutdownWithSplash("LOW BATTERY", "Charge via USB", COL_RED);
      }
    } else {
      gLowBatStrikes = 0;
    }
  }

  // 3. Poll physical BOOT button (1=click: next screen / stop memo, 2=1s hold: speak run, 3=2x click: voice memo)
  uint8_t bootEv = gInput.pollBootButton();
  if (bootEv == 3) {
    markActive();
    gPage = 4;
    if (gAudio.isRecording()) {
      finishVoiceCapture();
    } else {
      startVoiceCapture();
    }
    gDirty = true;
  } else if (bootEv == 1) {
    bool wasOff = !gUi.isScreenOn();
    markActive();
    if (!wasOff) {
      if (gAudio.isRecording()) {
        finishVoiceCapture();
      } else if (gVoice.showQuickTags) {
        applyQuickTagAndClose(QTAG_NONE);
      } else {
        gPage = (gPage + 1) % CHARM_NUM_PAGES;
        gAudio.playTone(660, 28);
        gDirty = true;
      }
    }
  } else if (bootEv == 2) {
    markActive();
    if (!gAudio.isRecording()) {
      gAudio.speakRunReport(activeRun());
      gDirty = true;
    }
  }

  // 4. Poll capacitive touch (Core 1 I2C, coordinate-mapped for 180-deg zipper flip)
  bool wasAsleep = !gUi.isScreenOn();
  TouchEvent tev = gInput.pollTouch(gFlipped180, gPage == 2);
  if (wasAsleep && gInput.isTouching()) {
    markActive();
    gSwallowWakeTouch = true;
  }

  // Screen 4 instant touch-down capture: swipe cancels silently, < 450 ms tap = Tap-Latch, >= 450 ms = Hold-to-Talk
  if (gPage == 4 && !gVoice.showQuickTags && !gSwallowWakeTouch) {
    if (gInput.isTouching()) {
      if (!gScreen4TouchActive) {
        gScreen4TouchActive = true;
        gPuckHitMic = false;
        gPuckStartedRec = false;
        gPuckStopOnRelease = false;
        gPuckStartX = gInput.touchX();
        gPuckStartY = gInput.touchY();
        const bool hitMicTarget = isShowingCoachReplyCard()
                                      ? gUi.layout().hitCoachAskMic(gPuckStartX, gPuckStartY)
                                      : gUi.layout().hitMemoRing(gPuckStartX, gPuckStartY);
        if (hitMicTarget) {
          gPuckHitMic = true;
          if (gAudio.isRecording()) {
            gPuckStopOnRelease = true;
          } else {
            gPuckDownAtMs = now;
            startVoiceCapture(false);
            gPuckStartedRec = gAudio.isRecording();
          }
        }
      } else if (gPuckStartedRec && gAudio.isRecording() && (now - gPuckDownAtMs) < 450) {
        int16_t dx = gInput.touchX() - gPuckStartX;
        int16_t dy = gInput.touchY() - gPuckStartY;
        bool swipeDrag = (abs(dx) >= 58 && abs(dx) * 10 > abs(dy) * 13);
        if (gInput.hasScrolled() || swipeDrag) {
          gAudio.cancelCapture();
          gVoice.recording = false;
          gVoice.micLevel = 0;
          gPuckStartedRec = false;
          gPuckHitMic = false;
          gDirty = true;
        }
      }
    } else if (gScreen4TouchActive) {
      bool hitMic = gPuckHitMic;
      bool startedThisPress = gPuckStartedRec;
      bool stopOnRelease = gPuckStopOnRelease;
      uint32_t pressMs = now - gPuckDownAtMs;
      gScreen4TouchActive = false;
      gPuckHitMic = false;
      gPuckStartedRec = false;
      gPuckStopOnRelease = false;
      bool isSwipeOrScroll =
          (tev.kind == GESTURE_SWIPE_LEFT || tev.kind == GESTURE_SWIPE_RIGHT ||
           tev.kind == GESTURE_SCROLL_Y);
      if (isSwipeOrScroll && pressMs < 450) {
        if (startedThisPress && gAudio.isRecording()) {
          gAudio.cancelCapture();
          gVoice.recording = false;
          gVoice.micLevel = 0;
          gDirty = true;
        }
      } else if (stopOnRelease) {
        tev.kind = GESTURE_NONE;
        if (gAudio.isRecording()) {
          finishVoiceCapture();
        }
      } else if (startedThisPress) {
        tev.kind = GESTURE_NONE;
        if (pressMs >= 450 && gAudio.isRecording()) {
          finishVoiceCapture();
        }
      } else if (hitMic) {
        tev.kind = GESTURE_NONE;
      }
    }
  } else if (!gInput.isTouching()) {
    gScreen4TouchActive = false;
    gPuckHitMic = false;
    gPuckStartedRec = false;
    gPuckStopOnRelease = false;
  }

  if (!gInput.isTouching()) {
    if (gSwallowWakeTouch) {
      gSwallowWakeTouch = false;
      tev.kind = GESTURE_NONE;
    }
    gHoldBeepStep = 0;
  } else if (gSwallowWakeTouch) {
    tev.kind = GESTURE_NONE;
  }

  if (tev.kind != GESTURE_NONE) {
    markActive();
  }

  if (tev.kind == GESTURE_SWIPE_LEFT && !gAudio.isRecording()) {
    if (gVoice.showQuickTags) applyQuickTagAndClose(QTAG_NONE);
    gPage = (gPage + 1) % CHARM_NUM_PAGES;
    gAudio.playTone(620, 24);
    gDirty = true;
  } else if (tev.kind == GESTURE_SWIPE_RIGHT && !gAudio.isRecording()) {
    if (gVoice.showQuickTags) applyQuickTagAndClose(QTAG_NONE);
    gPage = (gPage + CHARM_NUM_PAGES - 1) % CHARM_NUM_PAGES;
    gAudio.playTone(540, 24);
    gDirty = true;
  } else if (tev.kind == GESTURE_SCROLL_Y && gPage == 2 && gUi.layout().hitCoachCard(tev.x, tev.y)) {
    uint8_t maxOff = currentCoachMaxScroll();
    if (maxOff > 0) {
      int nextOff = (int)gCoachScroll + (tev.deltaY < 0 ? 1 : -1);
      gCoachScroll = (uint8_t)constrain(nextOff, 0, (int)maxOff);
      gDirty = true;
    }
  } else if (tev.kind == GESTURE_TAP) {
    const CharmLayout& ui = gUi.layout();
    if (gPage == 0 && ui.hitTrailCard(tev.x, tev.y)) {
      cycleSavedRun();
    } else if (gPage == 0 && ui.hitSpeakButton(tev.x, tev.y)) {
      if (gAudio.isSpeaking()) gAudio.stopSpeaking();
      else gAudio.speakRunReport(activeRun());
      gDirty = true;
    } else if (gPage == 1 && ui.hitLensToggle(tev.x, tev.y)) {
      gTrackLens = (gTrackLens == LENS_SPEED) ? LENS_POLARITY : LENS_SPEED;
      gAudio.playTone(720, 24);
      gDirty = true;
    } else if (gPage == 2 && ui.hitCoachCard(tev.x, tev.y)) {
      uint8_t maxOff = currentCoachMaxScroll();
      if (maxOff > 0) {
        gCoachScroll = (gCoachScroll >= maxOff) ? 0 : min<uint8_t>(maxOff, gCoachScroll + 2);
        gAudio.playTone(680, 22);
        gDirty = true;
      }
    } else if (gPage == 3 && ui.hitVolUp(tev.x, tev.y)) {
      applyAndSaveVolume(1);
    } else if (gPage == 3 && ui.hitVolDown(tev.x, tev.y)) {
      applyAndSaveVolume(-1);
    } else if (gPage == 3 && ui.hitVolMode(tev.x, tev.y)) {
      cycleAndSaveAudioMode();
    } else if (gPage == 3 && ui.hitLiftWakeToggle(tev.x, tev.y)) {
      gSettings.wakeAndFlip = !gSettings.wakeAndFlip;
      if (!gSettings.wakeAndFlip && gFlipped180) {
        gFlipped180 = false;
        gUi.setFlipped180(false);
      }
      gPrefs.saveSettings(gSettings);
      gAudio.playTone(gSettings.wakeAndFlip ? 840 : 480, 35);
      gDirty = true;
    } else if (gPage == 3 && ui.hitNetToggle(tev.x, tev.y)) {
      gSettings.onlineCoach = !gSettings.onlineCoach;
      gPrefs.saveSettings(gSettings);
      gAudio.playTone(gSettings.onlineCoach ? 932 : 659, 38);
      gLink.sendNetStatus(gSettings.onlineCoach);
      gDirty = true;
    } else if (gPage == 3 && ui.hitBrightToggle(tev.x, tev.y)) {
      gSettings.dimMode = !gSettings.dimMode;
      gUi.setDimMode(gSettings.dimMode);
      gPrefs.saveSettings(gSettings);
      gAudio.playTone(gSettings.dimMode ? 520 : 880, 35);
      gDirty = true;
    } else if (gPage == 4) {
      if (gVoice.showQuickTags) {
        int tagIdx = ui.hitQuickTag(tev.x, tev.y);
        if (tagIdx >= 0) {
          applyQuickTagAndClose((uint8_t)(QTAG_SNOW + tagIdx));
        } else if (ui.hitReplayBtn(tev.x, tev.y)) {
          applyQuickTagAndClose(QTAG_NONE);
        }
      } else if (!gAudio.isRecording() && ui.hitVoiceModeTab(tev.x, tev.y) >= 0) {
        int tab = ui.hitVoiceModeTab(tev.x, tev.y);
        if (tab == 0) {
          gVoice.mode = VOICE_MODE_MEMO;
          gAudio.playTone(660, 35);
        } else {
          bool alreadyCoach = (gVoice.mode == VOICE_MODE_COACH);
          gVoice.mode = VOICE_MODE_COACH;
          if (alreadyCoach && isShowingCoachReplyCard()) {
            gVoice.coachQuestion[0] = '\0';
            gVoice.coachReply[0] = '\0';
            gCoachVoiceTimeoutAtMs = 0;
          }
          gAudio.playTone(820, 35);
        }
        gDirty = true;
      } else if (!gAudio.isRecording() && ui.hitStoragePill(tev.x, tev.y)) {
        gAudio.stopSpeaking();
        gVault.probeSdCard(gHw);
        gVault.refreshLfsStats(gHw);
        refreshVoiceVaultCounts();
        gAudio.playTone(gHw.sdOk ? 920 : 600, 40);
        gLink.sendStorageStatus(gHw, gVoice.totalMemoCount, gVoice.unsyncedCount);
        gDirty = true;
      } else if (isShowingCoachReplyCard() && ui.hitCoachReplyBox(tev.x, tev.y)) {
        gVoice.coachQuestion[0] = '\0';
        gVoice.coachReply[0] = '\0';
        gCoachVoiceTimeoutAtMs = 0;
        gAudio.playTone(540, 24);
        gDirty = true;
      } else if (!gAudio.isRecording() && gVoice.mode == VOICE_MODE_COACH) {
        int chip = ui.hitCoachChip(tev.x, tev.y);
        if (chip >= 0) {
          static const char* kTopics[3] = {"compare", "edges", "day"};
          gCoachVoiceTimeoutAtMs = 0;
          populateLocalCoachCard(chip);
          gAudio.playTone(880, 45);
          if (gHw.bleConnected) {
            gLink.sendCoachTap(kTopics[chip]);
            gCoachFallbackChip = (uint8_t)chip;
            gCoachFallbackAtMs = now + COACH_PHONE_REPLY_TIMEOUT_MS;
          } else {
            gCoachFallbackAtMs = 0;
            gCoachFallbackChip = 0xFF;
            gAudio.speakCoachTopic((uint8_t)chip, gRuns, gRunCount, gRunIdx);
          }
          gDirty = true;
        } else if (ui.hitReplayBtn(tev.x, tev.y)) {
          replaySavedVoiceAudio();
        }
      } else if (!gAudio.isRecording() && ui.hitReplayBtn(tev.x, tev.y)) {
        replaySavedVoiceAudio();
      }
    }
  } else if (tev.kind == GESTURE_HOLD_TICK && gPage == 3 && gUi.layout().hitHoldRing(tev.x, tev.y)) {
    uint8_t step = (uint8_t)min<uint32_t>(tev.holdMs / 500, 3);
    if (step > gHoldBeepStep) {
      gHoldBeepStep = step;
      gAudio.playHoldTick(step - 1);
    }
    gDirty = true;
  } else if (tev.kind == GESTURE_HOLD_COMPLETE && gPage == 3 && gUi.layout().hitHoldRing(tev.x, tev.y)) {
    gAudio.playHoldTick(3);
    gHoldBeepStep = 0;
    if (gRec.status == REC_RECORDING) {
      gLink.sendAction("pause");
      gAudio.speakActionClip(V_PAUSED);
    } else if (gRec.status == REC_PAUSED) {
      gLink.sendAction("resume");
      gAudio.speakActionClip(V_REC_LIVE);
    } else {
      gLink.sendAction("speak");
      gAudio.speakRunReport(activeRun());
    }
    gDirty = true;
  }

  // 5. Deferred SD WAV mirror (runs after Quick-Tag window closes so UI renders instantly & filename carries tag)
  if (gSdMirrorCount > 0 && !gAudio.isRecording() && !gVoice.showQuickTags && !gDirty) {
    uint32_t mirrorId = popSdMirror();
    if (mirrorId > 0) {
      gVault.mirrorMemoByIdToSd(mirrorId);
    }
  }

  // 6. Pump non-blocking BLE voice memo spool uplink
  pumpBleMemoUplink(now);

  // 6. Poll QMI8658 accelerometer only when WAKE+FLIP is enabled (saves idle I2C/CPU draw)
  if (gSettings.wakeAndFlip && !gAudio.isRecording()) {
    bool lift = false, shake = false, inverted = gFlipped180;
    gInput.pollImu(gHw.accelX, gHw.accelY, gHw.accelZ, lift, shake, inverted);
    if (lift && !gUi.isScreenOn()) {
      markActive();
    }
    if (shake) {
      markActive();
      gAudio.speakRunReport(activeRun());
      gDirty = true;
    }
    if (inverted != gFlipped180 && !gInput.isTouching()) {
      gFlipped180 = inverted;
      gUi.setFlipped180(gFlipped180);
      gDirty = true;
    }
  }

  // 7. Unconditional screen auto-sleep (30s battery / 60s USB) + 30m unlinked off-USB auto-off
  uint32_t sleepNow = millis();
  uint32_t sleepTimeoutMs = gHw.usbVbus ? POCKET_SLEEP_USB_MS : POCKET_SLEEP_BAT_MS;
  if (gUi.isScreenOn() && !gAudio.isSpeaking() && !gAudio.isRecording() && !gVoice.showQuickTags &&
      !gInput.isTouching() &&
      ((int32_t)(sleepNow - gLastActivityMs) >= (int32_t)sleepTimeoutMs)) {
    gUi.setScreenOn(false);
  }
  if (!gHw.usbVbus && !gHw.bleConnected && gRec.status == REC_IDLE && !gAudio.isSpeaking() &&
      !gAudio.isRecording() && gUplinkPhase == UPLINK_IDLE &&
      ((int32_t)(sleepNow - gLastKeepaliveMs) >= (int32_t)AUTO_OFF_UNLINKED_MS)) {
    shutdownWithSplash("AUTO OFF", "Idle 30m - Click PWR", COL_AMBER);
  }

  // 8. Refresh AMOLED frame smoothly (~18 FPS when animating, immediately on dirty)
  bool animating = gAudio.isSpeaking() || gAudio.isRecording() || gVoice.showQuickTags ||
                   gPage == 1 || (gPage == 3 && gInput.isTouching());
  uint32_t minInterval = animating ? 55 : 250;
  if (gUi.isScreenOn() && (gDirty || (animating && sleepNow - gLastRenderMs >= minInterval))) {
    gLastRenderMs = sleepNow;
    gDirty = false;
    uint32_t holdMs = (gPage == 3 && gInput.isTouching() && !gSwallowWakeTouch && !gInput.hasScrolled() &&
                       gUi.layout().hitHoldRing(gInput.touchX(), gInput.touchY()))
                          ? gInput.currentHoldMs()
                          : 0;
    gUi.render(gPage, activeRun(), gRunIdx, gRunCount, gRec, gHw, gSettings, gVoice,
               gAudio.isSpeaking(), gAudio.currentLevel(), gTrackLens, gCoachScroll, holdMs);
  }

  delay((gUi.isScreenOn() || gAudio.isSpeaking() || gAudio.isRecording() || gUplinkPhase == UPLINK_STREAMING) ? 8 : 25);
}
