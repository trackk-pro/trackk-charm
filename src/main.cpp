#include <Arduino.h>
#include <ArduinoJson.h>
#include <Wire.h>

#include "audio_coach.h"
#include "ble_usb_link.h"
#include "charm_config.h"
#include "charm_state.h"
#include "display_ui.h"
#include "pmu_axp2101.h"
#include "touch_imu.h"

// Trackk "The Charm" hardware-agnostic ESP32-S3 AMOLED firmware.
// Inspired by Paul O'Brien (@paulobrien / MoDaCo) and his Waveshare Muse Gadget work.

static CharmPmu gPmu;
static CharmDisplayUi gUi;
static CharmTouchImu gInput;
static CharmAudioCoach gAudio;
static CharmBleUsbLink gLink;

static CharmRunData gRun;
static CharmRecState gRec;
static CharmHwStatus gHw;

static uint8_t gPage = 0;
static TrackLensMode gTrackLens = LENS_SPEED;
static bool gLiftWakeOn = true;
static uint32_t gLastActivityMs = 0;
static uint32_t gLastRenderMs = 0;
static uint32_t gLastPmuMs = 0;
static uint8_t gHoldBeepStep = 0;
static bool gDirty = true;

static void markActive() {
  gLastActivityMs = millis();
  if (!gUi.isScreenOn()) {
    gUi.setScreenOn(true);
    gDirty = true;
  }
}

static void applyIncomingJson(const char* raw, size_t len) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, raw, len);
  if (err) return;

  const char* t = doc["t"] | "";
  if (strcmp(t, "ping") == 0) {
    gPmu.readStatus(gHw.batteryPct, gHw.usbVbus);
    gHw.bleConnected = gLink.isConnected();
    gLink.sendHello(gHw);
    return;
  }
  if (strcmp(t, "say") == 0) {
    markActive();
    gAudio.speakRunReport(gRun);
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
    gPage = (uint8_t)((doc["p"] | 0) % 4);
    gDirty = true;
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
    gRun.ordinal = doc["ord"] | gRun.ordinal;
    strlcpy(gRun.sport, doc["sport"] | "snowboard", sizeof(gRun.sport));
    const char* u = doc["units"] | "metric";
    gRun.imperial = (strcmp(u, "imperial") == 0);
    strlcpy(gRun.trail, doc["trail"] | "Last Run", sizeof(gRun.trail));
    strlcpy(gRun.diff, doc["diff"] | "blue", sizeof(gRun.diff));
    gRun.topSpeedKmh = doc["spd"] | gRun.topSpeedKmh;
    gRun.turnCount = doc["turns"] | 0;
    gRun.toeCount = doc["toe"] | 0;
    gRun.heelCount = doc["heel"] | 0;
    gRun.switchCount = doc["sw"] | 0;
    gRun.dropM = doc["drop"] | 0;
    gRun.distM = doc["dist"] | 0;
    gRun.durSec = doc["dur"] | 0;
    gRun.peakG = doc["g"] | 0.0f;
    gRun.chatterG = doc["chat"] | 0.0f;

    JsonArray trk = doc["trk"].as<JsonArray>();
    if (!trk.isNull() && trk.size() >= 6) {
      uint8_t pts = (uint8_t)min<size_t>(trk.size() / 3, MAX_TRACK_POINTS);
      gRun.trackLen = pts;
      for (uint8_t i = 0; i < pts; i++) {
        gRun.track[i].x = constrain((int)(trk[i * 3] | 500), 0, 1000);
        gRun.track[i].y = constrain((int)(trk[i * 3 + 1] | 500), 0, 1000);
        gRun.track[i].speedKmh = constrain((int)(trk[i * 3 + 2] | 0), 0, 200);
      }
    }

    const char* kinds = doc["kinds"] | "";
    JsonArray loads = doc["loads"].as<JsonArray>();
    if (strlen(kinds) > 0 && !loads.isNull()) {
      size_t n = min<size_t>(min<size_t>(strlen(kinds), loads.size()), MAX_TURN_SAMPLES);
      gRun.turnLen = (uint8_t)n;
      memcpy(gRun.turnKinds, kinds, n);
      gRun.turnKinds[n] = '\0';
      for (size_t i = 0; i < n; i++) {
        gRun.turnLoads10[i] = (uint8_t)constrain((int)(loads[i] | 10), 1, 45);
      }
    }

    gRun.updatedAtMs = millis();
    gPage = 0;
    gDirty = true;

    if ((doc["speak"] | 1) != 0) {
      gAudio.speakRunReport(gRun);
    } else {
      gAudio.playTone(880, 75);
    }
    gLink.sendHello(gHw);
  }
}

void setup() {
  // Never block on while (!Serial) so the Charm boots standalone on LiPo battery.
  Serial.begin(115200);
  delay(250);

  seedTremblantDemoRun(gRun);

  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, 400000);

  // 1. Pulse TCA9554 panel/touch reset on boards using an I2C expander, then enable AXP2101 rails.
#if CHARM_HAS_TCA9554
  CharmPmu::resetTca9554(Wire);
#endif
  gHw.pmuOk = gPmu.begin(Wire);
  gPmu.readStatus(gHw.batteryPct, gHw.usbVbus);

  // 2. Display (board-profile QSPI AMOLED with PSRAM Arduino_Canvas)
  gHw.displayOk = gUi.begin();

  // 3. Touch, 6-axis IMU, and physical BOOT button
  gHw.touchOk = gInput.beginTouch(Wire);
  gHw.imuOk = gInput.beginImu(Wire);
  gInput.beginBootButton();

  // 4. Audio Codec (ES8311 on Core 1 I2C, playback task on Core 0 I2S)
  gHw.audioOk = gAudio.begin();

  // 5. BLE 5.0 GATT Peripheral + USB Serial link
  gHw.bleOk = gLink.begin(
      applyIncomingJson,
      [](const uint8_t* data, size_t len) { gAudio.receiveStreamPacket(data, len); });

  gLastActivityMs = millis();
  gUi.render(gPage, gRun, gRec, gHw, false, 0, gTrackLens, gLiftWakeOn, 0);

  if (gHw.audioOk) {
    gAudio.playStartupChimeAndGreeting();
  }
  gLink.sendHello(gHw);
}

void loop() {
  uint32_t now = millis();

  // 1. Drain USB Serial & BLE JSON messages
  gLink.poll();
  bool conn = gLink.isConnected();
  if (conn != gHw.bleConnected) {
    gHw.bleConnected = conn;
    gDirty = true;
  }

  // 2. Poll AXP2101 PWR key + periodic battery telemetry (Core 1 I2C)
  if (gPmu.pollPowerKeyShortPress()) {
    gUi.setScreenOn(!gUi.isScreenOn());
    if (gUi.isScreenOn()) {
      gLastActivityMs = now;
      gDirty = true;
    }
  }
  if (now - gLastPmuMs >= 5000) {
    gLastPmuMs = now;
    int oldBat = gHw.batteryPct;
    bool oldUsb = gHw.usbVbus;
    gPmu.readStatus(gHw.batteryPct, gHw.usbVbus);
    if (oldBat != gHw.batteryPct || oldUsb != gHw.usbVbus) gDirty = true;
  }

  // 3. Poll physical BOOT button (glove-friendly: click = next page, 1s hold = speak run)
  uint8_t bootEv = gInput.pollBootButton();
  if (bootEv == 1) {
    markActive();
    gPage = (gPage + 1) % 4;
    gAudio.playTone(660, 28);
    gDirty = true;
  } else if (bootEv == 2) {
    markActive();
    gAudio.speakRunReport(gRun);
    gDirty = true;
  }

  // 4. Poll FT3168 capacitive touch (Core 1 I2C)
  TouchEvent tev = gInput.pollTouch();
  if (tev.kind != GESTURE_NONE) {
    markActive();
  }
  if (tev.kind == GESTURE_SWIPE_LEFT) {
    gPage = (gPage + 1) % 4;
    gAudio.playTone(620, 24);
    gDirty = true;
  } else if (tev.kind == GESTURE_SWIPE_RIGHT) {
    gPage = (gPage + 3) % 4;
    gAudio.playTone(540, 24);
    gDirty = true;
  } else if (tev.kind == GESTURE_TAP) {
    const CharmLayout& ui = gUi.layout();
    if (gPage == 0 && ui.hitSpeakButton(tev.x, tev.y)) {
      if (gAudio.isSpeaking()) gAudio.stopSpeaking();
      else gAudio.speakRunReport(gRun);
      gDirty = true;
    } else if (gPage == 1 && ui.hitLensToggle(tev.x, tev.y)) {
      gTrackLens = (gTrackLens == LENS_SPEED) ? LENS_POLARITY : LENS_SPEED;
      gAudio.playTone(720, 24);
      gDirty = true;
    } else if (gPage == 3 && ui.hitLiftWakeToggle(tev.x, tev.y)) {
      gLiftWakeOn = !gLiftWakeOn;
      gAudio.playTone(gLiftWakeOn ? 840 : 480, 35);
      gDirty = true;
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
      gAudio.speakRunReport(gRun);
    }
    gDirty = true;
  }
  if (!gInput.isTouching()) {
    gHoldBeepStep = 0;
  }

  // 5. Poll QMI8658 6-axis IMU (lift-to-wake, double-flick to speak, live G-bubble)
  bool lift = false, shake = false;
  gInput.pollImu(gHw.accelX, gHw.accelY, gHw.accelZ, lift, shake);
  if (gLiftWakeOn && lift && !gUi.isScreenOn()) {
    markActive();
  }
  if (gLiftWakeOn && shake) {
    markActive();
    gAudio.speakRunReport(gRun);
    gDirty = true;
  }

  // 6. Refresh AMOLED frame smoothly (~20 FPS when animating, immediately on dirty)
  bool animating = gAudio.isSpeaking() || gPage == 1 || gPage == 3 || gInput.isTouching();
  uint32_t minInterval = animating ? 55 : 250;
  if (gUi.isScreenOn() && (gDirty || (animating && now - gLastRenderMs >= minInterval))) {
    gLastRenderMs = now;
    gDirty = false;
    uint32_t holdMs = (gPage == 3 && gInput.isTouching() &&
                       gUi.layout().hitHoldRing(gInput.touchX(), gInput.touchY()))
                          ? gInput.currentHoldMs()
                          : 0;
    gUi.render(gPage, gRun, gRec, gHw, gAudio.isSpeaking(), gAudio.currentLevel(),
               gTrackLens, gLiftWakeOn, holdMs);
  }

  delay(8);
}
