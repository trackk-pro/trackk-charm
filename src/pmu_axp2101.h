#pragma once
#define XPOWERS_CHIP_AXP2101
#include <Arduino.h>
#include <Wire.h>
#include <XPowersLib.h>
#include "charm_config.h"

class CharmPmu {
 public:
#if CHARM_HAS_TCA9554
  // Pulse panel and touch resets on boards that route them through TCA9554 (e.g. Waveshare 1.8").
  static bool resetTca9554(TwoWire& wire) {
    wire.beginTransmission(TCA9554_I2C_ADDR);
    wire.write(0x03); // Configuration register: 0 = output, 1 = input
    wire.write((uint8_t)~TCA9554_RESET_MASK);
    if (wire.endTransmission() != 0) return false;

    wire.beginTransmission(TCA9554_I2C_ADDR);
    wire.write(0x01); // Output port register
    wire.write(0x00);
    if (wire.endTransmission() != 0) return false;
    delay(20);

    wire.beginTransmission(TCA9554_I2C_ADDR);
    wire.write(0x01);
    wire.write((uint8_t)TCA9554_RESET_MASK);
    if (wire.endTransmission() != 0) return false;
    delay(300);
    return true;
  }
#endif

  bool begin(TwoWire& wire) {
#if CHARM_PWR_GPIO >= 0
    pinMode(CHARM_PWR_GPIO, INPUT);
#endif
    if (!pmu_.begin(wire, AXP2101_SLAVE_ADDRESS, I2C_SDA_PIN, I2C_SCL_PIN)) {
      ok_ = false;
      return false;
    }
    // Enable Waveshare schematic power rails before display/touch/audio init
    pmu_.setALDO1Voltage(3300);
    pmu_.enableALDO1();
    pmu_.setALDO2Voltage(3300);
    pmu_.enableALDO2();
    pmu_.setALDO3Voltage(3300);
    pmu_.enableALDO3();
    pmu_.setALDO4Voltage(1800);
    pmu_.enableALDO4();
    pmu_.setBLDO1Voltage(1200);
    pmu_.enableBLDO1();
    pmu_.setBLDO2Voltage(2800);
    pmu_.enableBLDO2();

    pmu_.enableBattDetection();
    pmu_.enableVbusVoltageMeasure();
    pmu_.enableBattVoltageMeasure();
    pmu_.enableSystemVoltageMeasure();

    pmu_.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu_.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    pmu_.clearIrqStatus();

    delay(30);
    ok_ = true;
    return true;
  }

  bool isOk() const { return ok_; }

  bool pollPowerKeyShortPress() {
    if (!ok_) return false;
    pmu_.getIrqStatus();
    if (pmu_.isPekeyShortPressIrq()) {
      pmu_.clearIrqStatus();
      return true;
    }
    return false;
  }

  void readStatus(int& batteryPct, bool& usbVbus) {
    if (!ok_) {
      batteryPct = 100;
      usbVbus = true;
      return;
    }
    usbVbus = pmu_.isVbusIn();
    if (pmu_.isBatteryConnect()) {
      int pct = pmu_.getBatteryPercent();
      batteryPct = constrain(pct, 0, 100);
    } else {
      batteryPct = 100;
    }
  }

 private:
  XPowersPMU pmu_;
  bool ok_ = false;
};
