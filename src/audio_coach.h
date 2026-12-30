#pragma once
#include <Arduino.h>
#include <ESP_I2S.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <functional>
#include <math.h>
#include "charm_config.h"
#include "charm_state.h"
#include "voice_bank.h"

extern "C" {
#include "audio/es8311.h"
}

#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
#include "audio/es7210_mic.h"
#endif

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

struct BiquadHpf120 {
  // 2nd-order Butterworth 120 Hz HPF at fs = 16000 Hz
  static constexpr float b0 = 0.967227f;
  static constexpr float b1 = -1.934454f;
  static constexpr float b2 = 0.967227f;
  static constexpr float a1 = -1.933380f;
  static constexpr float a2 = 0.935529f;
  float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;

  void reset() { x1 = x2 = y1 = y2 = 0.0f; }

  float process(float x) {
    float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }
};

class CharmAudioCoach {
 public:
  static constexpr size_t kStreamCap = 192 * 1024;  // 192 KB PSRAM = 24 sec streamed ADPCM
  static constexpr size_t kMaxMemoBytes = 240 * 1024; // 240 KB PSRAM = 30 sec recorded ADPCM
  using CustomClipLoader = std::function<size_t(uint8_t clipId, uint8_t* dst, size_t cap)>;

  // Must be called on Core 1 AFTER Wire.begin() and AXP2101 rails are enabled.
  bool begin(TwoWire& wire,
             uint8_t initialVolumePct = AUDIO_VOLUME_DEFAULT,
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

#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
    // I2S MCLK is now active on AUDIO_MCLK_PIN, so ES7210 I2C init succeeds cleanly on Core 1.
    micOk_ = es7210_.begin(wire, ES7210_I2C_ADDR);
#else
    (void)wire;
    micOk_ = true; // ES8311 onboard mono mic ADC
#endif

    volumePct_ = constrain((int)initialVolumePct, 0, 100);
    mode_ = initialMode;
    uint8_t hwVol = (mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) ? 0 : volumePct_;
    es8311_voice_volume_set(es_, hwVol, nullptr);

    streamBuf_ = (uint8_t*)ps_malloc(kStreamCap);
    captureBuf_ = (uint8_t*)ps_malloc(kMaxMemoBytes);
    customClipBuf_ = (uint8_t*)ps_malloc(48 * 1024);
    queue_ = xQueueCreate(96, sizeof(AudioJob));
    if (!queue_) {
      ok_ = false;
      return false;
    }

    xTaskCreatePinnedToCore(audioTaskTrampoline, "charm_audio", 8192, this, 2, &task_, 0);
    ok_ = true;
    return true;
  }

  void setCustomClipLoader(CustomClipLoader loader) {
    customClipLoader_ = loader;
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

  // Must be called strictly on Core 1.
  bool startCapture() {
    if (!ok_ || !micOk_ || !captureBuf_ || recording_) return false;
    stopSpeaking();
    uint32_t waitStart = millis();
    while (speaking_ && (millis() - waitStart < 150)) {
      delay(5);
    }
    setMicHardwareActive(true);
    hpfL_.reset();
    hpfR_.reset();
    lpL_ = 0.0f;
    lpR_ = 0.0f;
    preAdpcmLp_ = 0.0f;
    windGateSmooth_ = 1.0f;
    agcGain_ = 1.0f;
    encPred_ = 0;
    encStepIdx_ = 0;
    encPendingHi_ = false;
    encLoNibble_ = 0;
    captureDiscardChunks_ = 6; // Discard first 48 ms of DMA backlog & analog bias settling
    captureLen_ = 0;
    captureSamples_ = 0;
    captureAutoStopped_ = false;
    micLevel_ = 0;
    windCutPct_ = 0;
    captureStartMs_ = millis();
    recording_ = true;
    return true;
  }

  // Must be called strictly on Core 1.
  void cancelCapture() {
    if (!recording_ && !captureAutoStopped_) return;
    recording_ = false;
    uint32_t waitStart = millis();
    while (capturingBusy_ && (millis() - waitStart < 80)) {
      delay(2);
    }
    setMicHardwareActive(false);
    captureAutoStopped_ = false;
    captureLen_ = 0;
    captureSamples_ = 0;
    micLevel_ = 0;
  }

  // Must be called strictly on Core 1.
  bool stopCapture(const uint8_t*& outBuf, size_t& outBytes, uint16_t& outDurMs) {
    outBuf = captureBuf_;
    outBytes = 0;
    outDurMs = 0;
    if (!recording_ && !captureAutoStopped_) return false;
    recording_ = false;
    uint32_t waitStart = millis();
    while (capturingBusy_ && (millis() - waitStart < 80)) {
      delay(2);
    }
    setMicHardwareActive(false);
    captureAutoStopped_ = false;
    micLevel_ = 0;
    outBytes = captureLen_;
    outDurMs = (uint16_t)min<uint32_t>(30000UL, (captureSamples_ * 1000UL) / AUDIO_SAMPLE_RATE);
    return outBytes > 0;
  }

  bool isOk() const { return ok_; }
  bool isMicOk() const { return micOk_; }
  bool isSpeaking() const { return speaking_; }
  bool isRecording() const { return recording_; }
  bool didCaptureAutoStop() const { return captureAutoStopped_; }
  uint32_t captureElapsedMs() const {
    return recording_ ? (millis() - captureStartMs_) : (uint32_t)((captureSamples_ * 1000UL) / AUDIO_SAMPLE_RATE);
  }
  uint8_t currentLevel() const { return level_; }
  uint8_t micLevel() const { return micLevel_; }
  uint8_t windCutPct() const { return windCutPct_; }
  uint8_t volumePct() const { return volumePct_; }
  CharmAudioMode audioMode() const { return mode_; }

  bool consumeCompletedStream(const uint8_t*& outBuf, size_t& outLen) {
    if (!streamArchiveReady_ || !streamBuf_ || streamArchiveLen_ == 0) return false;
    streamArchiveReady_ = false;
    outBuf = streamBuf_;
    outLen = streamArchiveLen_;
    return true;
  }

  void stopSpeaking() {
    if (!ok_) return;
    cancelToken_++;
    if (queue_) xQueueReset(queue_);
  }

  void playTone(uint16_t freqHz, uint16_t durationMs) {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    AudioJob j{AUDIO_TONE, freqHz, durationMs};
    xQueueSend(queue_, &j, 0);
  }

  void playStartupChimeAndGreeting() {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    playTone(587, 70);  // D5
    playTone(880, 95);  // A5
    if (mode_ == AUDIO_MODE_VOICE) {
      enqueueSilence(50);
      enqueueClip(V_READY);
    }
  }

  void playHoldTick(uint8_t step) {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    static const uint16_t freqs[4] = {523, 659, 784, 1046};
    playTone(freqs[min<uint8_t>(step, 3)], step == 3 ? 130 : 45);
  }

  void speakActionClip(VoiceClipId id) {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    playTone(784, 65);
    if (mode_ == AUDIO_MODE_VOICE) {
      enqueueSilence(30);
      enqueueClip(id);
    }
  }

  bool playAdpcmBuffer(const uint8_t* data, size_t len) {
    if (!ok_ || !streamBuf_ || !data || len == 0 || recording_) return false;
    if (mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return false;
    stopSpeaking();
    uint32_t waitStart = millis();
    while (speaking_ && (millis() - waitStart < 120)) {
      delay(4);
    }
    size_t copyLen = min<size_t>(len, kStreamCap);
    memcpy(streamBuf_, data, copyLen);
    streamWriteLen_ = copyLen;
    AudioJob j{AUDIO_STREAM_PLAY, (uint16_t)min<size_t>(copyLen / 4, 65535), 0};
    xQueueSend(queue_, &j, 0);
    return true;
  }

  void speakRunReport(const CharmRunData& r) {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0) return;
    stopSpeaking();
    playTone(659, 60);
    playTone(988, 85);
    if (mode_ == AUDIO_MODE_CHIME) {
      return;
    }
    enqueueSilence(55);

    enqueueClip(V_RUN);
    enqueueInteger(r.ordinal);
    enqueueSilence(110);

    enqueueClip(V_TOP_SPEED);
    float spd = r.imperial ? (r.topSpeedKmh * 0.621371f) : r.topSpeedKmh;
    enqueueDecimal1(spd);
    enqueueClip(r.imperial ? V_MPH : V_KMH);
    enqueueSilence(110);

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

    if (r.peakG >= 0.5f) {
      enqueueClip(V_PEAK_LOAD);
      enqueueDecimal1(r.peakG);
      enqueueClip(V_G);
      enqueueSilence(95);
    }

    if (r.dropM > 0) {
      enqueueClip(V_VERTICAL);
      uint32_t drop = r.imperial ? (uint32_t)lroundf(r.dropM * 3.28084f) : r.dropM;
      enqueueInteger(drop);
      enqueueClip(r.imperial ? V_FEET : V_METERS);
      enqueueSilence(110);
    }

    RunCoachInsight insight = analyzeRunCoaching(
        r, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
    enqueueClip((VoiceClipId)insight.voiceStingerId);
  }

  void speakCoachTopic(uint8_t chipIdx, const CharmRunData* runs, uint8_t runCount, uint8_t activeIdx) {
    if (!ok_ || recording_ || mode_ == AUDIO_MODE_MUTE || volumePct_ == 0 || !runs || runCount == 0) return;
    const CharmRunData& cur = runs[activeIdx < runCount ? activeIdx : 0];
    stopSpeaking();
    playTone(740, 50);
    playTone(988, 70);
    if (mode_ == AUDIO_MODE_CHIME) return;
    enqueueSilence(50);

    if (chipIdx == 1) {
      // EDGES: toe/heel counts + edge coaching stinger
      enqueueClip(V_RUN);
      enqueueInteger(cur.ordinal);
      enqueueSilence(90);
      if (cur.toeCount > 0 || cur.heelCount > 0) {
        enqueueInteger(cur.toeCount);
        enqueueClip(V_TOE);
        enqueueSilence(45);
        enqueueInteger(cur.heelCount);
        enqueueClip(V_HEEL);
        enqueueSilence(85);
      }
      if (cur.peakG >= 0.5f) {
        enqueueClip(V_PEAK_LOAD);
        enqueueDecimal1(cur.peakG);
        enqueueClip(V_G);
        enqueueSilence(85);
      }
      RunCoachInsight insight = analyzeRunCoaching(
          cur, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
      enqueueClip((VoiceClipId)insight.voiceStingerId);
      return;
    }

    if (chipIdx == 2) {
      // DAY BEST: fastest saved run on Charm
      uint8_t bestIdx = 0;
      for (uint8_t i = 1; i < runCount; i++) {
        if (runs[i].topSpeedKmh > runs[bestIdx].topSpeedKmh) bestIdx = i;
      }
      const CharmRunData& best = runs[bestIdx];
      enqueueClip(V_RUN);
      enqueueInteger(best.ordinal);
      enqueueSilence(80);
      enqueueClip(V_TOP_SPEED);
      float spd = best.imperial ? (best.topSpeedKmh * 0.621371f) : best.topSpeedKmh;
      enqueueDecimal1(spd);
      enqueueClip(best.imperial ? V_MPH : V_KMH);
      enqueueSilence(95);
      if (best.turnCount > 0) {
        enqueueInteger(best.turnCount);
        enqueueClip(V_TURNS);
        enqueueSilence(75);
      }
      RunCoachInsight insight = analyzeRunCoaching(
          best, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
      enqueueClip((VoiceClipId)insight.voiceStingerId);
      return;
    }

    // VS PREV: active run speed vs previous saved run speed
    enqueueClip(V_RUN);
    enqueueInteger(cur.ordinal);
    enqueueSilence(70);
    enqueueClip(V_TOP_SPEED);
    float curSpd = cur.imperial ? (cur.topSpeedKmh * 0.621371f) : cur.topSpeedKmh;
    enqueueDecimal1(curSpd);
    enqueueClip(cur.imperial ? V_MPH : V_KMH);
    if (runCount >= 2) {
      uint8_t prevIdx = (activeIdx + 1) % runCount;
      const CharmRunData& prev = runs[prevIdx];
      enqueueSilence(110);
      enqueueClip(V_RUN);
      enqueueInteger(prev.ordinal);
      enqueueSilence(65);
      float prevSpd = prev.imperial ? (prev.topSpeedKmh * 0.621371f) : prev.topSpeedKmh;
      enqueueDecimal1(prevSpd);
      enqueueClip(prev.imperial ? V_MPH : V_KMH);
    }
    enqueueSilence(90);
    RunCoachInsight insight = analyzeRunCoaching(
        cur, V_MACH, V_LOCKED_IN, V_DRIVE_HEEL, V_PRESS_TOE, V_SMOOTH);
    enqueueClip((VoiceClipId)insight.voiceStingerId);
  }

  // Live BLE ADPCM audio stream receiver: [0xAD, flags, ...adpcm]
  // flags bit 0 = start new clip, bit 1 = end & play immediately
  void receiveStreamPacket(const uint8_t* data, size_t len) {
    if (!ok_ || !streamBuf_ || len < 2 || data[0] != 0xAD) return;
    if (recording_) return;
    uint8_t flags = data[1];
    if (flags & 0x01) {
      stopSpeaking();
      streamWriteLen_ = 0;
    }
    size_t payloadLen = len - 2;
    if (payloadLen > 0 && streamWriteLen_ + payloadLen <= kStreamCap) {
      memcpy(streamBuf_ + streamWriteLen_, data + 2, payloadLen);
      streamWriteLen_ += payloadLen;
    }
    if ((flags & 0x02) && streamWriteLen_ > 0) {
      streamArchiveLen_ = streamWriteLen_;
      streamArchiveReady_ = true;
      if (mode_ != AUDIO_MODE_MUTE && volumePct_ > 0) {
        AudioJob j{AUDIO_STREAM_PLAY, (uint16_t)min<size_t>(streamWriteLen_ / 4, 65535), 0};
        xQueueSend(queue_, &j, 0);
      }
    }
  }

 private:
  // Strictly Core 1 I2C0 control
  void setMicHardwareActive(bool on) {
#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
    es7210_.setCaptureActive(on);
#else
    if (es_) {
      es8311_microphone_config(es_, false);
      es8311_microphone_gain_set(es_, on ? ES8311_MIC_GAIN_30DB : ES8311_MIC_GAIN_0DB);
    }
#endif
  }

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
    while (done < totalFrames && cancelToken_ == token && !recording_) {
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

  static const int8_t* adpcmIndexTable() {
    static const int8_t kIndexTable[16] = {
        -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
    return kIndexTable;
  }

  static const int16_t* adpcmStepTable() {
    static const int16_t kStepTable[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37,
        41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173,
        190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
        2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
        7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
        20350, 22385, 24623, 27086, 29794, 32767};
    return kStepTable;
  }

  void encodeAdpcmSample(int16_t sample) {
    const int8_t* idxTbl = adpcmIndexTable();
    const int16_t* stepTbl = adpcmStepTable();
    int32_t step = stepTbl[encStepIdx_];
    int32_t diff = (int32_t)sample - encPred_;
    uint8_t code = 0;
    if (diff < 0) {
      code = 8;
      diff = -diff;
    }
    int32_t delta = step >> 3;
    if (diff >= step) {
      code |= 4;
      diff -= step;
      delta += step;
    }
    if (diff >= (step >> 1)) {
      code |= 2;
      diff -= (step >> 1);
      delta += (step >> 1);
    }
    if (diff >= (step >> 2)) {
      code |= 1;
      delta += (step >> 2);
    }
    encPred_ += (code & 8) ? -delta : delta;
    if (encPred_ > 32767) encPred_ = 32767;
    else if (encPred_ < -32768) encPred_ = -32768;

    encStepIdx_ += idxTbl[code];
    if (encStepIdx_ < 0) encStepIdx_ = 0;
    else if (encStepIdx_ > 88) encStepIdx_ = 88;

    if (!encPendingHi_) {
      encLoNibble_ = code & 0x0F;
      encPendingHi_ = true;
    } else {
      if (captureLen_ < kMaxMemoBytes) {
        captureBuf_[captureLen_++] = (uint8_t)(encLoNibble_ | ((code & 0x0F) << 4));
      }
      encPendingHi_ = false;
    }
    captureSamples_++;
  }

  // Core 0: reads 8 ms stereo block from I2S RX, runs 120 Hz HPF + dual-mic coherence wind gate + ADPCM.
  void captureStep() {
    capturingBusy_ = true;
    setAmp(false);
    int16_t rxStereo[256]; // 128 stereo frames (512 bytes = 8 ms at 16 kHz)
    size_t got = i2s_.readBytes((char*)rxStereo, sizeof(rxStereo));
    size_t frames = got / 4;
    if (frames == 0) {
      capturingBusy_ = false;
      vTaskDelay(pdMS_TO_TICKS(2));
      return;
    }
    if (captureDiscardChunks_ > 0) {
      captureDiscardChunks_--;
      capturingBusy_ = false;
      return;
    }

    float filtL[128];
    float filtR[128];
    float sumE = 0.0f;
    float diffE = 0.0f;
    float lowSumE = 0.0f;
    float lowDiffE = 0.0f;
    float leftE = 0.0f;
    float rightE = 0.0f;

    for (size_t i = 0; i < frames; i++) {
      float l = hpfL_.process((float)rxStereo[i * 2]);
      float r = hpfR_.process((float)rxStereo[i * 2 + 1]);
      filtL[i] = l;
      filtR[i] = r;
      leftE += l * l;
      rightE += r * r;
      float s = 0.5f * (l + r);
      float d = 0.5f * (l - r);
      sumE += s * s;
      diffE += d * d;

      // Sub-325 Hz low-pass trackers: speech (<325 Hz, lambda > 1 m) is in-phase across 3.5 cm mics,
      // while turbulent chairlift wind buffeting is uncorrelated (lowDiffE > lowSumE).
      lpL_ += 0.12f * (l - lpL_);
      lpR_ += 0.12f * (r - lpR_);
      float ls = 0.5f * (lpL_ + lpR_);
      float ld = 0.5f * (lpL_ - lpR_);
      lowSumE += ls * ls;
      lowDiffE += ld * ld;
    }

#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
    bool dualValid = (leftE > 250.0f && rightE > 250.0f);
    float rawGate = 1.0f;
    if (dualValid) {
      float lowFrac = (lowSumE + lowDiffE) / (sumE + diffE + 1.0f);
      float lowWindRatio = lowDiffE / (lowSumE + 1.0f);
      if (lowFrac > 0.35f && lowWindRatio > 0.65f) {
        rawGate = constrain(1.0f - 0.35f * (lowWindRatio - 0.50f), 0.55f, 1.0f);
      }
    }
    windGateSmooth_ = windGateSmooth_ * 0.94f + rawGate * 0.06f;
    windCutPct_ = (uint8_t)constrain((int)lroundf((1.0f - windGateSmooth_) * 100.0f), 0, 50);
#else
    bool dualValid = false;
    windGateSmooth_ = 1.0f;
    windCutPct_ = 0;
#endif

    // Gentle slow AGC targeting clean speech RMS (~3200) for wrist-distance clarity with headroom
    float blockRms = sqrtf((dualValid ? sumE : max(leftE, rightE)) / (float)frames);
    if (blockRms > 190.0f) {
      float desired = constrain(3200.0f / blockRms, 0.60f, 2.60f);
      agcGain_ = agcGain_ * 0.96f + desired * 0.04f;
    }

    float peak = 0.0f;
    for (size_t i = 0; i < frames && captureLen_ < kMaxMemoBytes; i++) {
      float mono;
#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
      if (dualValid) {
        mono = 0.5f * (filtL[i] + filtR[i]) * windGateSmooth_;
      } else {
        mono = (leftE >= rightE) ? filtL[i] : filtR[i];
      }
#else
      mono = (leftE >= rightE) ? filtL[i] : filtR[i];
#endif
      // One-pole ~3.8 kHz anti-slew pre-filter + smooth soft-knee limiter for crisp 4-bit IMA-ADPCM
      preAdpcmLp_ += 0.72f * (mono - preAdpcmLp_);
      float x = preAdpcmLp_ * agcGain_;
      float soft = (x * 24000.0f) / (24000.0f + fabsf(x) * 0.45f);
      float scaled = constrain(soft, -26000.0f, 26000.0f);
      float a = fabsf(scaled);
      if (a > peak) peak = a;
      encodeAdpcmSample((int16_t)lroundf(scaled));
    }

    micLevel_ = (uint8_t)constrain((int)lroundf(peak / 220.0f), 0, 100);
    if (captureLen_ >= kMaxMemoBytes) {
      captureAutoStopped_ = true;
      recording_ = false;
    }
    capturingBusy_ = false;
  }

  void decodeAndPlayAdpcm(const uint8_t* data, uint32_t byteLen, uint32_t sampleCount, uint32_t token) {
    const int8_t* kIndexTable = adpcmIndexTable();
    const int16_t* kStepTable = adpcmStepTable();

    int32_t predictor = 0;
    int8_t stepIdx = 0;
    int16_t stereo[256]; // 128 stereo frames
    size_t outPos = 0;
    uint32_t decoded = 0;
    int32_t peak = 0;

    for (uint32_t b = 0; b < byteLen && decoded < sampleCount && cancelToken_ == token && !recording_; b++) {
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
    if (outPos > 0 && cancelToken_ == token && !recording_) {
      i2s_.write((uint8_t*)stereo, outPos * 4);
    }
  }

  void workerLoop() {
    AudioJob job;
    for (;;) {
      if (recording_) {
        if (speaking_) {
          speaking_ = false;
          level_ = 0;
        }
        captureStep();
        continue;
      }
      if (xQueueReceive(queue_, &job, pdMS_TO_TICKS(40)) == pdTRUE) {
        if (recording_) continue;
        uint32_t token = cancelToken_;
        speaking_ = true;
        setAmp(true);
        if (job.kind == AUDIO_CLIP && job.arg1 < V_COUNT) {
          size_t customLen = 0;
          if (customClipLoader_ && customClipBuf_) {
            customLen = customClipLoader_((uint8_t)job.arg1, customClipBuf_, 48 * 1024);
          }
          if (customLen > 0) {
            decodeAndPlayAdpcm(customClipBuf_, (uint32_t)customLen, (uint32_t)(customLen * 2), token);
          } else {
            const VoiceClipDef& c = kVoiceBank[job.arg1];
            decodeAndPlayAdpcm(c.data, c.byteLen, c.sampleCount, token);
          }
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
#if CHARM_MIC_DRIVER == CHARM_MIC_ES7210
  CharmEs7210Mic es7210_;
#endif
  QueueHandle_t queue_ = nullptr;
  TaskHandle_t task_ = nullptr;
  uint8_t* streamBuf_ = nullptr;
  uint8_t* captureBuf_ = nullptr;
  uint8_t* customClipBuf_ = nullptr;
  CustomClipLoader customClipLoader_;

  volatile size_t streamWriteLen_ = 0;
  volatile size_t streamArchiveLen_ = 0;
  volatile bool streamArchiveReady_ = false;
  volatile uint32_t cancelToken_ = 0;
  volatile bool speaking_ = false;
  volatile bool recording_ = false;
  volatile bool capturingBusy_ = false;
  volatile bool captureAutoStopped_ = false;
  volatile uint8_t level_ = 0;
  volatile uint8_t micLevel_ = 0;
  volatile uint8_t windCutPct_ = 0;

  BiquadHpf120 hpfL_;
  BiquadHpf120 hpfR_;
  float lpL_ = 0.0f;
  float lpR_ = 0.0f;
  float preAdpcmLp_ = 0.0f;
  float windGateSmooth_ = 1.0f;
  float agcGain_ = 1.0f;
  int32_t encPred_ = 0;
  int8_t encStepIdx_ = 0;
  bool encPendingHi_ = false;
  uint8_t encLoNibble_ = 0;
  uint8_t captureDiscardChunks_ = 0;
  volatile size_t captureLen_ = 0;
  volatile uint32_t captureSamples_ = 0;
  uint32_t captureStartMs_ = 0;

  uint8_t volumePct_ = AUDIO_VOLUME_DEFAULT;
  CharmAudioMode mode_ = AUDIO_MODE_VOICE;
  bool ampOn_ = false;
  bool ok_ = false;
  bool micOk_ = false;
};
