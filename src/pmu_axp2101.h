#pragma once
#define XPOWERS_CHIP_AXP2101
#include <Arduino.h>
#include <Wire.h>
#include <XPowersLib.h>
#include "charm_config.h"
#include "charm_state.h"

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

    // Explicitly configure AXP2101 LiPo charger (safe 300 mA CC for ~450 mAh watch cell, 4.2 V CV).
    pmu_.disableTSPinMeasure();
    pmu_.setVbusVoltageLimit(XPOWERS_AXP2101_VBUS_VOL_LIM_4V36);
    pmu_.setVbusCurrentLimit(XPOWERS_AXP2101_VBUS_CUR_LIM_900MA);
    pmu_.setSysPowerDownVoltage(2800);
    pmu_.setPrechargeCurr(XPOWERS_AXP2101_PRECHARGE_50MA);
    pmu_.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_300MA);
    pmu_.setChargerTerminationCurr(XPOWERS_AXP2101_CHG_ITERM_25MA);
    pmu_.enableChargerTerminationLimit();
    pmu_.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
    pmu_.enableCellbatteryCharge();
    pmu_.setChargingLedMode(XPOWERS_CHG_LED_CTRL_CHG);
    pmu_.fuelGaugeControl(true, true);
    pmu_.setLowBatWarnThreshold(10);
    pmu_.setLowBatShutdownThreshold(5);

    // Single click wakes from cold off (128ms), 2.5s hold triggers soft power-off,
    // 6s hold stays as hardware emergency cutoff.
    pmu_.setPowerKeyPressOnTime(XPOWERS_POWERON_128MS);
    pmu_.setPowerKeyPressOffTime(XPOWERS_POWEROFF_6S);
    pmu_.setIrqLevelTime(XPOWERS_AXP2101_PRESSOFF_2S5);
    pmu_.setLongPressPowerOFF();
    pmu_.enableLongPressShutdown();

    pmu_.enableBattDetection();
    pmu_.enableVbusVoltageMeasure();
    pmu_.enableBattVoltageMeasure();
    pmu_.enableSystemVoltageMeasure();

    pmu_.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu_.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ | XPOWERS_AXP2101_PKEY_LONG_IRQ);
    pmu_.clearIrqStatus();

    delay(30);
    ok_ = true;
    return true;
  }

  bool isOk() const { return ok_; }

  void pollPowerKey(bool& shortPress, bool& longPress) {
    shortPress = false;
    longPress = false;
    if (!ok_) return;
    uint32_t st = pmu_.getIrqStatus();
    if (st == 0) return;
    shortPress = pmu_.isPekeyShortPressIrq();
    longPress = pmu_.isPekeyLongPressIrq();
    pmu_.clearIrqStatus();
  }

  void powerOff() {
    if (ok_) pmu_.shutdown();
  }

  void resetFuelGauge() {
    if (ok_) pmu_.resetGauge();
  }

  void readStatus(CharmHwStatus& hw) {
    if (!ok_) {
      hw.batteryPct = 100;
      hw.usbVbus = true;
      hw.battConnected = false;
      hw.charging = false;
      hw.chargerStatus = XPOWERS_AXP2101_CHG_STOP_STATE;
      hw.battMv = 0;
      hw.vbusMv = 0;
      hw.sysMv = 0;
      hw.ichgMa = 0;
      return;
    }
    hw.usbVbus = pmu_.isVbusIn();
    hw.battConnected = pmu_.isBatteryConnect();
    hw.charging = pmu_.isCharging();
    hw.chargerStatus = (uint8_t)pmu_.getChargerStatus();
    hw.battMv = hw.battConnected ? pmu_.getBattVoltage() : 0;
    hw.vbusMv = hw.usbVbus ? pmu_.getVbusVoltage() : 0;
    hw.sysMv = pmu_.getSystemVoltage();
    static const uint16_t kIchgTable[17] = {
        0, 0, 0, 0, 100, 125, 150, 175, 200, 300, 400, 500, 600, 700, 800, 900, 1000};
    uint8_t idx = pmu_.getChargerConstantCurr();
    hw.ichgMa = (idx < 17) ? kIchgTable[idx] : 0;
    if (hw.battConnected) {
      int pct = pmu_.getBatteryPercent();
      if (pct >= 0) {
        hw.batteryPct = constrain(pct, 0, 100);
      }
    } else {
      hw.batteryPct = 100;
    }
  }

 private:
  XPowersPMU pmu_;
  bool ok_ = false;
};
