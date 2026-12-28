#pragma once
#include <Arduino.h>
#include <ESP_I2S.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <math.h>
#include "charm_config.h"
#include "charm_state.h"
#include "voice_bank.h"

extern "C" {
#include "audio/es8311.h"
}

enum AudioJobKind : uint8_t {
  AUDIO_CLIP = 0,
  AUDIO_SILENCE_MS = 1,
  AUDIO_TONE = 2,
  AUDIO_STREAM_PLAY = 3,
};

struct AudioJob {
  AudioJobKind kind;
  uint16_t arg1; // clipId, ms, freqHz, or streamLen/4
  uint16_t arg2; // durationMs or unused
};

class CharmAudioCoach {
 public:
  static constexpr size_t kStreamCap = 192 * 1024; // 192 KB PSRAM = 24 sec streamed ADPCM

  // Must be called on Core 1 AFTER Wire.begin() and AXP2101 rails are enabled.
  bool begin(uint8_t initialVolumePct = AUDIO_VOLUME_DEFAULT,
             CharmAudioMode initialMode = AUDIO_MODE_VOICE) {
    pinMode(AUDIO_PA_PIN, OUTPUT);
    digitalWrite(AUDIO_PA_PIN, LOW);

    i2s_.setPins(AUDIO_BCLK_PIN, AUDIO_WS_PIN, AUDIO_DOUT_PIN, AUDIO_DIN_PIN, AUDIO_MCLK_PIN);
    if (!i2s_.begin(I2S_MODE_STD, AUDIO_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT,
                    I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
      ok_ = false;
      return false;
    }

    es_ = es8311_create(0, ES8311_ADDRRES_0);
    if (!es_) {
      ok_ = false;
      return false;
    }
    const es8311_clock_config_t clk = {
        .mclk_inverted = false,
        .sclk_inverted = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency = AUDIO_SAMPLE_RATE * 256,
        .sample_frequency = AUDIO_SAMPLE_RATE,
    };
    if (es8311_init(es_, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
      ok_ = false;
      return false;
    }
    es8311_sample_frequency_config(es_, clk.mclk_frequency, clk.sample_frequency);
    es8311_microphone_config(es_, false);

    volumePct_ = constrain((int)initialVolumePct, 0, 100);
    mode_ = initialMode;
    uint8_t hwVol = (mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) ? 0 : volumePct_;
    es8311_voice_volume_set(es_, hwVol, nullptr);

    streamBuf_ = (uint8_t*)ps_malloc(kStreamCap);
    queue_ = xQueueCreate(96, sizeof(AudioJob));
    if (!queue_) {
      ok_ = false;
      return false;
    }

    xTaskCreatePinnedToCore(audioTaskTrampoline, "charm_audio", 6144, this, 2, &task_, 0);
    ok_ = true;
    return true;
  }

  // Must be called strictly from Core 1 (same core as Wire/Touch/IMU/PMU) for I2C0 safety.
  void applyAudioSettings(uint8_t volumePct, CharmAudioMode mode) {
    volumePct_ = constrain((int)volumePct, 0, 100);
    mode_ = mode;
    if (!ok_) return;
    uint8_t hwVol = (mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) ? 0 : volumePct_;
    if (es_) {
      es8311_voice_volume_set(es_, hwVol, nullptr);
    }
    if (hwVol == 0) {
      stopSpeaking();
    }
  }

  bool isOk() const { return ok_; }
  bool isSpeaking() const { return speaking_; }
  uint8_t currentLevel() const { return level_; }
  uint8_t volumePct() const { return volumePct_; }
  CharmAudioMode audioMode() const { return mode_; }

  void stopSpeaking() {
    if (!ok_) return;
    cancelToken_++;
    if (queue_) xQueueReset(queue_);
  }

  void playTone(uint16_t freqHz, uint16_t durationMs) {
    if (!ok_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    AudioJob j{AUDIO_TONE, freqHz, durationMs};
    xQueueSend(queue_, &j, 0);
  }

  void playStartupChimeAndGreeting() {
    if (!ok_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    playTone(587, 70);  // D5
    playTone(880, 95);  // A5
    if (mode_ == AUDIO_MODE_VOICE) {
      enqueueSilence(50);
      enqueueClip(V_READY);
    }
  }

  void playHoldTick(uint8_t step) {
    if (!ok_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    static const uint16_t freqs[4] = {523, 659, 784, 1046};
    playTone(freqs[min<uint8_t>(step, 3)], step == 3 ? 130 : 45);
  }

  void speakActionClip(VoiceClipId id) {
    if (!ok_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    playTone(784, 65);
    if (mode_ == AUDIO_MODE_VOICE) {
      enqueueSilence(30);
      enqueueClip(id);
    }
  }

  void speakRunReport(const CharmRunData& r) {
    if (!ok_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    // Crisp ski-lift ready double-chime
    playTone(659, 60);
    playTone(988, 85);
    if (mode_ == AUDIO_MODE_CHIME) {
      return;
    }
    enqueueSilence(55);

    // "Run 4."
    enqueueClip(V_RUN);
    enqueueInteger(r.ordinal);
    enqueueSilence(110);

    // "Top speed 68 point 4 kilometers an hour." (or mph)
    enqueueClip(V_TOP_SPEED);
    float spd = r.imperial ? (r.topSpeedKmh * 0.621371f) : r.topSpeedKmh;
    enqueueDecimal1(spd);
    enqueueClip(r.imperial ? V_MPH : V_KMH);
    enqueueSilence(110);

    // "32 turns, 16 toe side, 16 heel side."
    if (r.turnCount > 0) {
      enqueueInteger(r.turnCount);
      enqueueClip(V_TURNS);
      enqueueSilence(65);
      if (r.toeCount > 0 || r.heelCount > 0) {
        enqueueInteger(r.toeCount);
        enqueueClip(V_TOE);
        enqueueSilence(45);
        enqueueInteger(r.heelCount);
        enqueueClip(V_HEEL);
        enqueueSilence(90);
      }
    }

    // "Peak load 2 point 1 G."
    if (r.peakG >= 0.5f) {
      enqueueClip(V_PEAK_LOAD);
      enqueueDecimal1(r.peakG);
      enqueueClip(V_G);
      enqueueSilence(95);
    }

    // "Vertical 312 meters." (or feet)
    if (r.dropM > 0) {
      enqueueClip(V_VERTICAL);
      uint32_t drop = r.imperial ? (uint32_t)lroundf(r.dropM * 3.28084f) : r.dropM;
      enqueueInteger(drop);
      enqueueClip(r.imperial ? V_FEET : V_METERS);
      enqueueSilence(110);
    }

    // Coaching stinger
    RunCoachInsight insight = analyzeRunCoaching(
        r, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
    enqueueClip((VoiceClipId)insight.voiceStingerId);
  }

  // Live BLE ADPCM audio stream receiver: [0xAD, flags, len_lo, len_hi, ...adpcm]
  // flags bit 0 = start new clip, bit 1 = end & play immediately
  void receiveStreamPacket(const uint8_t* data, size_t len) {
    if (!ok_ || !streamBuf_ || len < 2 || data[0] != 0xAD) return;
    if (mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    uint8_t flags = data[1];
    if (flags & 0x01) {
      streamWriteLen_ = 0;
    }
    size_t payloadLen = len - 2;
    if (payloadLen > 0 && streamWriteLen_ + payloadLen <= kStreamCap) {
      memcpy(streamBuf_ + streamWriteLen_, data + 2, payloadLen);
      streamWriteLen_ += payloadLen;
    }
    if (flags & 0x02) {
      stopSpeaking();
      AudioJob j{AUDIO_STREAM_PLAY, (uint16_t)min<size_t>(streamWriteLen_ / 4, 65535), 0};
      xQueueSend(queue_, &j, 0);
    }
  }

 private:
  void enqueueClip(VoiceClipId id) {
    if (id >= V_COUNT) return;
    AudioJob j{AUDIO_CLIP, (uint16_t)id, 0};
    xQueueSend(queue_, &j, 0);
    enqueueSilence(32);
  }

  void enqueueSilence(uint16_t ms) {
    AudioJob j{AUDIO_SILENCE_MS, ms, 0};
    xQueueSend(queue_, &j, 0);
  }

  void enqueueInteger(uint32_t n) {
    if (n > 999) n = 999;
    if (n >= 100) {
      enqueueClip((VoiceClipId)(V_0 + (n / 100)));
      enqueueClip(V_HUNDRED);
      n %= 100;
      if (n == 0) return;
    }
    if (n <= 20) {
      enqueueClip((VoiceClipId)(V_0 + n));
      return;
    }
    uint32_t tens = n / 10;
    uint32_t ones = n % 10;
    enqueueClip((VoiceClipId)(V_20 + (tens - 2)));
    if (ones > 0) {
      enqueueClip((VoiceClipId)(V_0 + ones));
    }
  }

  void enqueueDecimal1(float val) {
    if (val < 0.0f) val = 0.0f;
    int scaled = (int)lroundf(val * 10.0f);
    int whole = scaled / 10;
    int frac = scaled % 10;
    enqueueInteger((uint32_t)whole);
    if (frac > 0) {
      enqueueClip(V_POINT);
      enqueueClip((VoiceClipId)(V_0 + frac));
    }
  }

  static void audioTaskTrampoline(void* arg) {
    static_cast<CharmAudioCoach*>(arg)->workerLoop();
  }

  void setAmp(bool on) {
    if (ampOn_ == on) return;
    ampOn_ = on;
    if (on) {
      digitalWrite(AUDIO_PA_PIN, HIGH);
      vTaskDelay(pdMS_TO_TICKS(18));
    } else {
      writeSilenceFrames(256);
      digitalWrite(AUDIO_PA_PIN, LOW);
    }
  }

  void writeSilenceFrames(size_t frames) {
    int16_t zeros[128] = {0};
    while (frames > 0) {
      size_t n = min<size_t>(frames, 64);
      i2s_.write((uint8_t*)zeros, n * 4);
      frames -= n;
    }
  }

  void renderTone(uint16_t freqHz, uint16_t durationMs, uint32_t token) {
    const uint32_t totalFrames = ((uint32_t)AUDIO_SAMPLE_RATE * durationMs) / 1000;
    const float phaseInc = (2.0f * (float)M_PI * freqHz) / (float)AUDIO_SAMPLE_RATE;
    int16_t buf[128]; // 64 stereo frames
    float phase = 0.0f;
    uint32_t done = 0;
    while (done < totalFrames && cancelToken_ == token) {
      size_t n = min<uint32_t>(64, totalFrames - done);
      for (size_t i = 0; i < n; i++) {
        uint32_t idx = done + i;
        float env = 1.0f;
        if (idx < 120) env = idx / 120.0f;
        else if (totalFrames - idx < 180) env = (totalFrames - idx) / 180.0f;
        int16_t s = (int16_t)(sinf(phase) * 9500.0f * env);
        phase += phaseInc;
        buf[i * 2] = s;
        buf[i * 2 + 1] = s;
      }
      i2s_.write((uint8_t*)buf, n * 4);
      level_ = 45;
      done += n;
    }
  }

  void decodeAndPlayAdpcm(const uint8_t* data, uint32_t byteLen, uint32_t sampleCount, uint32_t token) {
    static const int8_t kIndexTable[16] = {
        -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
    static const int16_t kStepTable[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37,
        41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173,
        190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
        2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
        7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
        20350, 22385, 24623, 27086, 29794, 32767};

    int32_t predictor = 0;
    int8_t stepIdx = 0;
    int16_t stereo[256]; // 128 stereo frames
    size_t outPos = 0;
    uint32_t decoded = 0;
    int32_t peak = 0;

    for (uint32_t b = 0; b < byteLen && decoded < sampleCount && cancelToken_ == token; b++) {
      uint8_t packed = data[b];
      for (int half = 0; half < 2 && decoded < sampleCount; half++) {
        uint8_t code = half == 0 ? (packed & 0x0F) : (packed >> 4);
        int32_t step = kStepTable[stepIdx];
        int32_t delta = step >> 3;
        if (code & 4) delta += step;
        if (code & 2) delta += step >> 1;
        if (code & 1) delta += step >> 2;
        predictor += (code & 8) ? -delta : delta;
        if (predictor > 32767) predictor = 32767;
        else if (predictor < -32768) predictor = -32768;

        stepIdx += kIndexTable[code];
        if (stepIdx < 0) stepIdx = 0;
        else if (stepIdx > 88) stepIdx = 88;

        int16_t s = (int16_t)predictor;
        int32_t a = s < 0 ? -s : s;
        if (a > peak) peak = a;
        stereo[outPos * 2] = s;
        stereo[outPos * 2 + 1] = s;
        outPos++;
        decoded++;

        if (outPos == 128) {
          i2s_.write((uint8_t*)stereo, outPos * 4);
          level_ = (uint8_t)min<int32_t>(100, peak / 240);
          peak = 0;
          outPos = 0;
        }
      }
    }
    if (outPos > 0 && cancelToken_ == token) {
      i2s_.write((uint8_t*)stereo, outPos * 4);
    }
  }

  void workerLoop() {
    AudioJob job;
    for (;;) {
      if (xQueueReceive(queue_, &job, pdMS_TO_TICKS(180)) == pdTRUE) {
        uint32_t token = cancelToken_;
        speaking_ = true;
        setAmp(true);
        if (job.kind == AUDIO_CLIP && job.arg1 < V_COUNT) {
          const VoiceClipDef& c = kVoiceBank[job.arg1];
          decodeAndPlayAdpcm(c.data, c.byteLen, c.sampleCount, token);
        } else if (job.kind == AUDIO_SILENCE_MS) {
          writeSilenceFrames(((uint32_t)AUDIO_SAMPLE_RATE * job.arg1) / 1000);
          level_ = 4;
        } else if (job.kind == AUDIO_TONE) {
          renderTone(job.arg1, job.arg2, token);
        } else if (job.kind == AUDIO_STREAM_PLAY && streamBuf_ && streamWriteLen_ > 0) {
          decodeAndPlayAdpcm(streamBuf_, streamWriteLen_, streamWriteLen_ * 2, token);
        }
      } else {
        if (speaking_) {
          speaking_ = false;
          level_ = 0;
          setAmp(false);
        }
      }
    }
  }

  I2SClass i2s_;
  es8311_handle_t es_ = nullptr;
  QueueHandle_t queue_ = nullptr;
  TaskHandle_t task_ = nullptr;
  uint8_t* streamBuf_ = nullptr;
  volatile size_t streamWriteLen_ = 0;
  volatile uint32_t cancelToken_ = 0;
  volatile bool speaking_ = false;
  volatile uint8_t level_ = 0;
  uint8_t volumePct_ = AUDIO_VOLUME_DEFAULT;
  CharmAudioMode mode_ = AUDIO_MODE_VOICE;
  bool ampOn_ = false;
  bool ok_ = false;
};
