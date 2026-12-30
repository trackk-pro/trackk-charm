#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <SensorQMI8658.hpp>
#include "charm_config.h"

#if CHARM_TOUCH_DRIVER == CHARM_TOUCH_CST9217
#include <touch/TouchDrvCST92xx.h>
#elif TOUCH_INT_PIN >= 0
static volatile bool sFtTouchIrq = false;
static void IRAM_ATTR onFtTouchIrq() { sFtTouchIrq = true; }
#endif

enum TouchGestureKind : uint8_t {
  GESTURE_NONE = 0,
  GESTURE_TAP = 1,
  GESTURE_SWIPE_LEFT = 2,
  GESTURE_SWIPE_RIGHT = 3,
  GESTURE_HOLD_TICK = 4,
  GESTURE_HOLD_COMPLETE = 5,
  GESTURE_SCROLL_Y = 6,
};

struct TouchEvent {
  TouchGestureKind kind = GESTURE_NONE;
  int16_t x = 0;
  int16_t y = 0;
  int16_t deltaY = 0;
  uint32_t holdMs = 0;
};

class CharmTouchImu {
 public:
  bool beginTouch(TwoWire& wire) {
    wire_ = &wire;
#if CHARM_TOUCH_DRIVER == CHARM_TOUCH_CST9217
    cst92_.setPins(TOUCH_RST_PIN, TOUCH_INT_PIN);
    touchOk_ = cst92_.begin(wire, TOUCH_I2C_ADDR, I2C_SDA_PIN, I2C_SCL_PIN);
    if (touchOk_) {
      cst92_.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
    }
    return touchOk_;
#else
#if TOUCH_RST_PIN >= 0
    pinMode(TOUCH_RST_PIN, OUTPUT);
    digitalWrite(TOUCH_RST_PIN, HIGH);
    delay(1);
    digitalWrite(TOUCH_RST_PIN, LOW);
    delay(20);
    digitalWrite(TOUCH_RST_PIN, HIGH);
    delay(50);
#endif
#if TOUCH_INT_PIN >= 0
    pinMode(TOUCH_INT_PIN, INPUT_PULLUP);
    sFtTouchIrq = false;
    attachInterrupt(digitalPinToInterrupt(TOUCH_INT_PIN), onFtTouchIrq, FALLING);
#endif
    // Put FT3168 into active mode (reg 0xA5 = 0x00)
    wire_->beginTransmission(TOUCH_I2C_ADDR);
    wire_->write(0xA5);
    wire_->write(0x00);
    uint8_t err = wire_->endTransmission();
    touchOk_ = (err == 0);
    return touchOk_;
#endif
  }

  bool beginImu(TwoWire& wire) {
    if (!qmi_.begin(wire, QMI8658_L_SLAVE_ADDRESS, I2C_SDA_PIN, I2C_SCL_PIN)) {
      imuOk_ = false;
      return false;
    }
    qmi_.configAccelerometer(
        SensorQMI8658::ACC_RANGE_4G,
        SensorQMI8658::ACC_ODR_125Hz,
        SensorQMI8658::LPF_MODE_0);
    qmi_.enableAccelerometer();
    qmi_.disableGyroscope();
    imuOk_ = true;
    return true;
  }

  void beginBootButton() {
    pinMode(BTN_BOOT_PIN, INPUT_PULLUP);
  }

  bool isTouchOk() const { return touchOk_; }
  bool isImuOk() const { return imuOk_; }
  bool isTouching() const { return down_; }
  int16_t touchX() const { return curX_; }
  int16_t touchY() const { return curY_; }
  uint32_t currentHoldMs() const { return down_ ? (millis() - downAtMs_) : 0; }

  // Poll capacitive touch on Core 1 (~25 ms interval).
  // Maps coordinates 180 deg when flipped180 is active.
  bool hasScrolled() const { return scrolled_; }

  TouchEvent pollTouch(bool flipped180 = false, bool allowScrollY = false) {
    TouchEvent ev;
    if (!touchOk_ || !wire_) return ev;
    uint32_t now = millis();
    if (now - lastTouchPollMs_ < 25) return ev;
    lastTouchPollMs_ = now;

    bool pressed = false;
    int16_t x = curX_;
    int16_t y = curY_;

#if CHARM_TOUCH_DRIVER == CHARM_TOUCH_CST9217
    int16_t tx[2] = {0, 0};
    int16_t ty[2] = {0, 0};
    uint8_t fingers = cst92_.getPoint(tx, ty, 2);
    if (fingers > 0) {
      pressed = true;
      x = constrain(tx[0], 0, LCD_WIDTH - 1);
      y = constrain(ty[0], 0, LCD_HEIGHT - 1);
    }
#else
#if TOUCH_INT_PIN >= 0
    bool irqActive = sFtTouchIrq || (digitalRead(TOUCH_INT_PIN) == LOW);
    if (!down_ && !irqActive) {
      return ev;
    }
    sFtTouchIrq = false;
#endif
    uint8_t buf[5] = {0};
    bool readOk = readFt3168(0x02, buf, 5);
    if (!readOk) {
      delay(2);
      readOk = readFt3168(0x02, buf, 5);
    }
    if (!readOk) {
      if (down_ && ++touchMissCount_ >= 3) {
        touchMissCount_ = 0;
        pressed = false;
      } else {
        return ev;
      }
    } else {
      touchMissCount_ = 0;
      uint8_t fingers = buf[0] & 0x0F;
      if (fingers > 0 && fingers <= 2) {
        pressed = true;
        x = ((int16_t)(buf[1] & 0x0F) << 8) | buf[2];
        y = ((int16_t)(buf[3] & 0x0F) << 8) | buf[4];
        x = constrain(x, 0, LCD_WIDTH - 1);
        y = constrain(y, 0, LCD_HEIGHT - 1);
      }
    }
#endif

    if (pressed && flipped180) {
      x = (LCD_WIDTH - 1) - x;
      y = (LCD_HEIGHT - 1) - y;
    }

    if (pressed) {
      if (!down_) {
        down_ = true;
        holdCompleted_ = false;
        scrolled_ = false;
        startX_ = curX_ = x;
        startY_ = curY_ = y;
        scrollAnchorY_ = y;
        downAtMs_ = now;
      } else {
        curX_ = x;
        curY_ = y;
        int16_t dx = curX_ - startX_;
        int16_t dy = curY_ - startY_;
        int16_t stepY = curY_ - scrollAnchorY_;
        uint32_t held = now - downAtMs_;

        if (allowScrollY && !holdCompleted_ && abs(stepY) >= 32 && abs(dy) > abs(dx) * 1.2f) {
          scrolled_ = true;
          ev.kind = GESTURE_SCROLL_Y;
          ev.x = startX_;
          ev.y = startY_;
          ev.deltaY = stepY;
          ev.holdMs = held;
          scrollAnchorY_ = curY_;
        } else if (!holdCompleted_ && !scrolled_ && abs(dx) < 36 && abs(dy) < 36) {
          if (held >= 2000) {
            holdCompleted_ = true;
            ev.kind = GESTURE_HOLD_COMPLETE;
            ev.x = curX_;
            ev.y = curY_;
            ev.holdMs = held;
          } else if (held >= 300) {
            ev.kind = GESTURE_HOLD_TICK;
            ev.x = curX_;
            ev.y = curY_;
            ev.holdMs = held;
          }
        }
      }
    } else if (down_) {
      down_ = false;
      if (!holdCompleted_ && !scrolled_) {
        int16_t dx = curX_ - startX_;
        int16_t dy = curY_ - startY_;
        uint32_t held = now - downAtMs_;
        if (abs(dx) >= 58 && abs(dx) > abs(dy) * 1.3f && held < 900) {
          ev.kind = (dx < 0) ? GESTURE_SWIPE_LEFT : GESTURE_SWIPE_RIGHT;
          ev.x = curX_;
          ev.y = curY_;
          ev.holdMs = held;
        } else if (abs(dx) < 32 && abs(dy) < 32 && held < 650) {
          ev.kind = GESTURE_TAP;
          ev.x = curX_;
          ev.y = curY_;
          ev.holdMs = held;
        }
      }
    }
    return ev;
  }

  // Returns: 0=none, 1=short click (next screen / stop memo), 2=1s hold (speak run), 3=double-click (voice memo)
  uint8_t pollBootButton() {
    bool pressed = (digitalRead(BTN_BOOT_PIN) == LOW);
    uint32_t now = millis();
    if (pressed && !bootDown_) {
      bootDown_ = true;
      bootLongFired_ = false;
      bootDownAtMs_ = now;
      if (bootSinglePending_ && (now - bootLastReleaseMs_ <= 280)) {
        bootSinglePending_ = false;
        bootDoubleConsumed_ = true;
        return 3;
      }
      bootDoubleConsumed_ = false;
    } else if (pressed && bootDown_ && !bootLongFired_ && !bootDoubleConsumed_) {
      if (now - bootDownAtMs_ >= 1000) {
        bootLongFired_ = true;
        bootSinglePending_ = false;
        return 2;
      }
    } else if (!pressed && bootDown_) {
      bootDown_ = false;
      if (!bootLongFired_ && !bootDoubleConsumed_ && (now - bootDownAtMs_ >= 35)) {
        bootSinglePending_ = true;
        bootLastReleaseMs_ = now;
      }
      bootDoubleConsumed_ = false;
    } else if (!pressed && bootSinglePending_ && (now - bootLastReleaseMs_ > 280)) {
      bootSinglePending_ = false;
      return 1;
    }
    return 0;
  }

  // Polls QMI8658 accel; outputs smoothed ax/ay/az, lift-to-wake, shake-to-speak,
  // and Paul O'Brien-inspired 180-deg zipper-charm inversion (locked while touching).
  void pollImu(float& axOut, float& ayOut, float& azOut,
               bool& liftTriggered, bool& shakeTriggered, bool& invertedOut) {
    liftTriggered = false;
    shakeTriggered = false;
    invertedOut = inverted_;
    if (!imuOk_) return;
    uint32_t now = millis();
    if (now - lastImuPollMs_ < 40) return;
    lastImuPollMs_ = now;

    if (!qmi_.getDataReady()) return;
    IMUdata acc;
    if (!qmi_.getAccelerometer(acc.x, acc.y, acc.z)) return;

    ax_ = ax_ * 0.65f + acc.x * 0.35f;
    ay_ = ay_ * 0.65f + acc.y * 0.35f;
    az_ = az_ * 0.65f + acc.z * 0.35f;
    axOut = ax_;
    ayOut = ay_;
    azOut = az_;

    // Lift-to-wake: flat/down -> upright facing rider
    float mag = sqrtf(acc.x * acc.x + acc.y * acc.y + acc.z * acc.z);
    bool upright = (acc.z > 0.55f && fabsf(acc.x) < 0.65f);
    if (upright && !wasUpright_ && (now - lastLiftMs_ > 2500)) {
      liftTriggered = true;
      lastLiftMs_ = now;
    }
    wasUpright_ = upright;

    // Auto-180 orientation flip with hysteresis and touch-hold lock
    if (!down_) {
      bool wantFlip = inverted_;
      if (!inverted_ && ay_ < -0.58f && fabsf(ax_) < 0.70f) {
        wantFlip = true;
      } else if (inverted_ && ay_ > 0.42f && fabsf(ax_) < 0.70f) {
        wantFlip = false;
      }
      if (wantFlip != inverted_) {
        if (flipPendingSinceMs_ == 0) {
          flipPendingSinceMs_ = now;
        } else if (now - flipPendingSinceMs_ >= 400) {
          inverted_ = wantFlip;
          flipPendingSinceMs_ = 0;
        }
      } else {
        flipPendingSinceMs_ = 0;
      }
    } else {
      flipPendingSinceMs_ = 0;
    }
    invertedOut = inverted_;

    // Double-shake / sharp wrist flick (> 2.35 G spike twice within 750 ms) -> speak last run
    if (mag > 2.35f && (now - lastSpikeMs_ > 180)) {
      if (now - lastSpikeMs_ < 750 && (now - lastShakeMs_ > 3500)) {
        shakeTriggered = true;
        lastShakeMs_ = now;
      }
      lastSpikeMs_ = now;
    }
  }

 private:
#if CHARM_TOUCH_DRIVER == CHARM_TOUCH_FT3168
  bool readFt3168(uint8_t reg, uint8_t* dst, size_t len) {
    wire_->beginTransmission(TOUCH_I2C_ADDR);
    wire_->write(reg);
    if (wire_->endTransmission(false) != 0) return false;
    if (wire_->requestFrom((uint8_t)TOUCH_I2C_ADDR, (uint8_t)len) != len) return false;
    for (size_t i = 0; i < len; i++) dst[i] = wire_->read();
    return true;
  }
#else
  TouchDrvCST92xx cst92_;
#endif

  TwoWire* wire_ = nullptr;
  SensorQMI8658 qmi_;
  bool touchOk_ = false;
  bool imuOk_ = false;
  uint8_t touchMissCount_ = 0;
  uint32_t lastTouchPollMs_ = 0;
  uint32_t lastImuPollMs_ = 0;

  bool down_ = false;
  bool holdCompleted_ = false;
  bool scrolled_ = false;
  int16_t startX_ = 0, startY_ = 0;
  int16_t curX_ = 0, curY_ = 0;
  int16_t scrollAnchorY_ = 0;
  uint32_t downAtMs_ = 0;

  bool bootDown_ = false;
  bool bootLongFired_ = false;
  bool bootSinglePending_ = false;
  bool bootDoubleConsumed_ = false;
  uint32_t bootDownAtMs_ = 0;
  uint32_t bootLastReleaseMs_ = 0;

  float ax_ = 0.0f, ay_ = 0.0f, az_ = 1.0f;
  bool wasUpright_ = true;
  bool inverted_ = false;
  uint32_t flipPendingSinceMs_ = 0;
  uint32_t lastLiftMs_ = 0;
  uint32_t lastSpikeMs_ = 0;
  uint32_t lastShakeMs_ = 0;
};
