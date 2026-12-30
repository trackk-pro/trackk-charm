#pragma once
#include <Arduino.h>
#include <Wire.h>
#include "charm_config.h"

// Everest ES7210 4-channel ADC driver for dual-mic chairlift capture (2.06" & 1.75C).
// Must ONLY be called from Core 1 (same core as shared 400 kHz I2C0) AFTER I2S MCLK is active.
class CharmEs7210Mic {
 public:
  static constexpr uint8_t REG_RESET = 0x00;
  static constexpr uint8_t REG_CLK_OFF = 0x01;
  static constexpr uint8_t REG_MAINCLK = 0x02;
  static constexpr uint8_t REG_LRCK_H = 0x04;
  static constexpr uint8_t REG_LRCK_L = 0x05;
  static constexpr uint8_t REG_PWR_DOWN = 0x06;
  static constexpr uint8_t REG_OSR = 0x07;
  static constexpr uint8_t REG_MODE = 0x08;
  static constexpr uint8_t REG_TIME0 = 0x09;
  static constexpr uint8_t REG_TIME1 = 0x0A;
  static constexpr uint8_t REG_SDP1 = 0x11;
  static constexpr uint8_t REG_SDP2 = 0x12;
  static constexpr uint8_t REG_ADC34_HPF2 = 0x20;
  static constexpr uint8_t REG_ADC34_HPF1 = 0x21;
  static constexpr uint8_t REG_ADC12_HPF1 = 0x22;
  static constexpr uint8_t REG_ADC12_HPF2 = 0x23;
  static constexpr uint8_t REG_ANALOG = 0x40;
  static constexpr uint8_t REG_MIC12_BIAS = 0x41;
  static constexpr uint8_t REG_MIC34_BIAS = 0x42;
  static constexpr uint8_t REG_MIC1_GAIN = 0x43;
  static constexpr uint8_t REG_MIC2_GAIN = 0x44;
  static constexpr uint8_t REG_MIC1_PWR = 0x47;
  static constexpr uint8_t REG_MIC2_PWR = 0x48;
  static constexpr uint8_t REG_MIC3_PWR = 0x49;
  static constexpr uint8_t REG_MIC4_PWR = 0x4A;
  static constexpr uint8_t REG_MIC12_PWR = 0x4B;
  static constexpr uint8_t REG_MIC34_PWR = 0x4C;

  bool begin(TwoWire& wire, uint8_t addr = 0x40) {
    wire_ = &wire;
    addr_ = addr;

    wire_->beginTransmission(addr_);
    if (wire_->endTransmission() != 0) {
      ok_ = false;
      return false;
    }

    // Software reset and keep clocks gated while programming registers
    if (!writeReg(REG_RESET, 0xFF)) return false;
    delay(5);
    if (!writeReg(REG_RESET, 0x32)) return false;
    if (!writeReg(REG_CLK_OFF, 0x3F)) return false;
    if (!writeReg(REG_TIME0, 0x30)) return false;
    if (!writeReg(REG_TIME1, 0x30)) return false;

    // On-chip ADC DC/sub-sonic HPF enabled on ADC1/2
    if (!writeReg(REG_ADC12_HPF2, 0x2A)) return false;
    if (!writeReg(REG_ADC12_HPF1, 0x0A)) return false;
    if (!writeReg(REG_ADC34_HPF2, 0x0A)) return false;
    if (!writeReg(REG_ADC34_HPF1, 0x2A)) return false;

    // I2S Slave mode (bit 0 = 0)
    if (!writeReg(REG_MODE, 0x00)) return false;

    // Analog system + 2.87V MIC1/MIC2 bias
    if (!writeReg(REG_ANALOG, 0xC3)) return false;
    if (!writeReg(REG_MIC12_BIAS, 0x70)) return false;
    if (!writeReg(REG_MIC34_BIAS, 0x70)) return false;

    // 16-bit Standard Phillips I2S (0x60), stereo MIC1/MIC2 on SDOUT1 (0x00)
    if (!writeReg(REG_SDP1, 0x60)) return false;
    if (!writeReg(REG_SDP2, 0x00)) return false;

    // Sample rate 16 kHz with MCLK = 4.096 MHz (256 * fs): adc_div=1, doubler=1, dll_bypass=1
    if (!writeReg(REG_MAINCLK, 0xC1)) return false;
    if (!writeReg(REG_OSR, 0x20)) return false;
    if (!writeReg(REG_LRCK_H, 0x01)) return false;
    if (!writeReg(REG_LRCK_L, 0x00)) return false;
    if (!writeReg(REG_PWR_DOWN, 0x04)) return false; // DLL powered down since bypassed

    // Configure MIC1 + MIC2 inputs with clean +24 dB speech PGA gain (bit4=enable, 0x08=24dB)
    if (!writeReg(REG_MIC1_GAIN, 0x18)) return false;
    if (!writeReg(REG_MIC2_GAIN, 0x18)) return false;

    // Park in low-power standby until capture begins
    enterStandby();

    ok_ = true;
    active_ = false;
    return true;
  }

  // Strictly Core 1: toggles ES7210 analog/clock power and applies +24 dB speech PGA while clocks live.
  bool setCaptureActive(bool on) {
    if (!ok_ || !wire_) return false;
    if (active_ == on) return true;
    active_ = on;
    if (on) {
      writeReg(REG_PWR_DOWN, 0x04);  // Restore analog power, keep DLL bypassed
      writeReg(REG_ANALOG, 0xC3);    // Restore VMID + analog reference
      writeReg(REG_MIC12_BIAS, 0x70);
      writeReg(REG_CLK_OFF, 0x34);   // Enable MIC1/2 & ADC1/2 clock domains
      writeReg(REG_MIC12_PWR, 0x00); // 0x00 = Power ON MIC1/MIC2 bias, PGA, ADC
      writeReg(REG_MIC34_PWR, 0xFF); // Keep MIC3/4 off
      writeReg(REG_SDP1, 0x60);      // 16-bit Standard Philips I2S
      writeReg(REG_SDP2, 0x00);      // Stereo MIC1/MIC2 on SDOUT1
      writeReg(REG_MAINCLK, 0xC1);   // 16 kHz @ 4.096 MHz MCLK
      writeReg(REG_OSR, 0x20);
      writeReg(REG_LRCK_H, 0x01);
      writeReg(REG_LRCK_L, 0x00);
      writeReg(REG_MIC1_GAIN, 0x18); // +24 dB PGA while clocks & bias active
      writeReg(REG_MIC2_GAIN, 0x18);
      writeReg(REG_MIC1_PWR, 0x08);  // Power up MIC1 PGA
      writeReg(REG_MIC2_PWR, 0x08);  // Power up MIC2 PGA
      writeReg(REG_RESET, 0x71);
      writeReg(REG_RESET, 0x41);
      delay(35);                     // Allow VMID & PGA bias capacitors to settle cleanly
    } else {
      enterStandby();
    }
    return true;
  }

  bool isOk() const { return ok_; }
  bool isActive() const { return active_; }

 private:
  void enterStandby() {
    // Espressif low-power standby (keep REG_CLK_OFF=0x3F, never 0x7F master digital gate)
    writeReg(REG_MIC1_PWR, 0xFF);
    writeReg(REG_MIC2_PWR, 0xFF);
    writeReg(REG_MIC3_PWR, 0xFF);
    writeReg(REG_MIC4_PWR, 0xFF);
    writeReg(REG_MIC12_PWR, 0xFF);
    writeReg(REG_MIC34_PWR, 0xFF);
    writeReg(REG_ANALOG, 0xC0);
    writeReg(REG_CLK_OFF, 0x3F);
    writeReg(REG_PWR_DOWN, 0x07);
  }

  bool writeReg(uint8_t reg, uint8_t val) {
    wire_->beginTransmission(addr_);
    wire_->write(reg);
    wire_->write(val);
    return wire_->endTransmission() == 0;
  }

  TwoWire* wire_ = nullptr;
  uint8_t addr_ = 0x40;
  bool ok_ = false;
  bool active_ = false;
};
