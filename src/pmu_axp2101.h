#pragma once
#define XPOWERS_CHIP_AXP2101
#include <Arduino.h>
#include <Wire.h>
#include <XPowersLib.h>
#include "charm_config.h"

class CharmPmu {
 public:
  bool begin(TwoWire& wire) {
    if (!pmu_.begin(wire, AXP2101_SLAVE_ADDRESS, I2C_SDA_PIN, I2C_SCL_PIN)) {
      ok_ = false;
      return false;
    }
    // Enable all Waveshare 2.06 schematic rails before display/touch/audio init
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

    // Enable PWR key short press IRQ for screen sleep/wake toggle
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
