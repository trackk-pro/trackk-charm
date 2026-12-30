#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <stdint.h>
#include <string.h>
#include "charm_config.h"
#include "charm_state.h"

// ESP32 NVS persistence for audio settings, wake/dim preferences, and an offline 5-run ring buffer.
class CharmPrefs {
 public:
  static constexpr uint8_t kMaxSavedRuns = 5;
  static constexpr uint32_t kRunMagic = 0x43485233; // "CHR3"

  struct PersistedRunBlob {
    uint32_t magic;
    CharmRunData run;
  };

  void loadAll(
      CharmSettings& settings,
      CharmRunData runs[kMaxSavedRuns],
      uint8_t& count,
      uint8_t& activeIdx,
      bool& hasRealRuns) {
    count = 0;
    activeIdx = 0;
    hasRealRuns = false;

    if (prefs_.begin("charm03", true)) {
      settings.volumePct = constrain((int)prefs_.getUChar("vol", AUDIO_VOLUME_DEFAULT), 0, 100);
      uint8_t mode = prefs_.getUChar("amode", AUDIO_MODE_VOICE);
      settings.audioMode = (mode <= AUDIO_MODE_MUTE) ? mode : AUDIO_MODE_VOICE;
      settings.wakeAndFlip = prefs_.getBool("wake", true);
      settings.dimMode = prefs_.getBool("dim", false);
      settings.onlineCoach = prefs_.getBool("net", false);

      uint8_t storedCount = min<uint8_t>(prefs_.getUChar("rcnt", 0), kMaxSavedRuns);
      for (uint8_t i = 0; i < storedCount; i++) {
        char key[8];
        snprintf(key, sizeof(key), "r%u", i);
        PersistedRunBlob blob{};
        size_t got = prefs_.getBytes(key, &blob, sizeof(blob));
        if (got == sizeof(blob) && blob.magic == kRunMagic) {
          runs[count++] = blob.run;
        }
      }
      if (count > 0) {
        hasRealRuns = true;
        uint8_t savedIdx = prefs_.getUChar("ridx", 0);
        activeIdx = (savedIdx < count) ? savedIdx : 0;
      }
      prefs_.end();
    }

    if (count == 0) {
      seedCatedralDemoRun(runs[0]);
      seedTremblantDemoRun(runs[1]);
      count = 2;
      activeIdx = 0;
      hasRealRuns = false;
    }
  }

  void saveSettings(const CharmSettings& settings) {
    if (!prefs_.begin("charm03", false)) return;
    prefs_.putUChar("vol", constrain((int)settings.volumePct, 0, 100));
    prefs_.putUChar("amode", settings.audioMode <= AUDIO_MODE_MUTE ? settings.audioMode : AUDIO_MODE_VOICE);
    prefs_.putBool("wake", settings.wakeAndFlip);
    prefs_.putBool("dim", settings.dimMode);
    prefs_.putBool("net", settings.onlineCoach);
    prefs_.end();
  }

  void saveActiveIndex(uint8_t activeIdx, bool hasRealRuns) {
    if (!hasRealRuns) return;
    if (!prefs_.begin("charm03", false)) return;
    prefs_.putUChar("ridx", activeIdx);
    prefs_.end();
  }

  void upsertRun(
      const CharmRunData& incoming,
      CharmRunData runs[kMaxSavedRuns],
      uint8_t& count,
      uint8_t& activeIdx,
      bool& hasRealRuns) {
    if (!hasRealRuns) {
      runs[0] = incoming;
      count = 1;
      activeIdx = 0;
      hasRealRuns = true;
    } else {
      int existing = -1;
      for (uint8_t i = 0; i < count; i++) {
        if (runs[i].ordinal == incoming.ordinal && strcmp(runs[i].trail, incoming.trail) == 0) {
          existing = i;
          break;
        }
      }
      if (existing >= 0) {
        // Move updated run to index 0 (newest first)
        for (int i = existing; i > 0; i--) {
          runs[i] = runs[i - 1];
        }
        runs[0] = incoming;
        activeIdx = 0;
      } else {
        uint8_t nextCount = min<uint8_t>(count + 1, kMaxSavedRuns);
        for (int i = (int)nextCount - 1; i > 0; i--) {
          runs[i] = runs[i - 1];
        }
        runs[0] = incoming;
        count = nextCount;
        activeIdx = 0;
      }
    }

    if (!prefs_.begin("charm03", false)) return;
    bool allOk = true;
    for (uint8_t i = 0; i < count; i++) {
      char key[8];
      snprintf(key, sizeof(key), "r%u", i);
      PersistedRunBlob blob{kRunMagic, runs[i]};
      if (prefs_.putBytes(key, &blob, sizeof(blob)) != sizeof(blob)) {
        allOk = false;
      }
    }
    if (allOk) {
      prefs_.putUChar("rcnt", count);
      prefs_.putUChar("ridx", activeIdx);
    }
    prefs_.end();
  }

 private:
  Preferences prefs_;
};
