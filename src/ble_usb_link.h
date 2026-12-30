#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <functional>
#include <string>
#include "charm_config.h"
#include "charm_state.h"

class CharmBleUsbLink {
 public:
  using JsonCallback = std::function<void(const char* json, size_t len)>;
  using AudioStreamCallback = std::function<void(const uint8_t* data, size_t len)>;

  bool begin(JsonCallback onJson, AudioStreamCallback onAudio) {
    onJson_ = onJson;
    onAudio_ = onAudio;
    if (!rxMutex_) {
      rxMutex_ = xSemaphoreCreateMutex();
    }

    NimBLEDevice::init(CHARM_DEVICE_NAME);
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setPower(ESP_PWR_LVL_P3);

    server_ = NimBLEDevice::createServer();
    server_->setCallbacks(new ServerCallbacks(*this));

    NimBLEService* svc = server_->createService(CHARM_SERVICE_UUID);

    rxChar_ = svc->createCharacteristic(
        CHARM_RX_CHAR_UUID,
        NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    rxChar_->setCallbacks(new RxCallbacks(*this));

    audioChar_ = svc->createCharacteristic(
        CHARM_AUDIO_CHAR_UUID,
        NIMBLE_PROPERTY::WRITE_NR);
    audioChar_->setCallbacks(new AudioCallbacks(*this));

    txChar_ = svc->createCharacteristic(
        CHARM_TX_CHAR_UUID,
        NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    txChar_->setValue("{\"t\":\"hello\",\"fw\":\"" CHARM_FW_VERSION "\"}");

    svc->start();

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    NimBLEAdvertisementData advData;
    advData.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
    advData.addServiceUUID(CHARM_SERVICE_UUID);
    adv->setAdvertisementData(advData);

    NimBLEAdvertisementData scanResp;
    scanResp.setName(CHARM_DEVICE_NAME);
    adv->setScanResponseData(scanResp);
    adv->setMinInterval(160); // 100 ms
    adv->setMaxInterval(320); // 200 ms
    adv->start();

    bleOk_ = true;
    return true;
  }

  bool isBleOk() const { return bleOk_; }
  bool isConnected() const { return connected_; }
  size_t maxBinaryPayloadBytes() const {
    uint16_t mtu = peerMtu_;
    if (mtu < 23) mtu = 23;
    int attCap = (int)mtu - 3;
    int payload = attCap - 3; // 3-byte [0xAE, seq_lo, seq_hi] header
    return (size_t)constrain(payload, 17, 176);
  }

  void sendJson(const String& json) {
    Serial.println(json);
    if (txChar_ && connected_) {
      txChar_->setValue((const uint8_t*)json.c_str(), json.length());
      txChar_->notify();
    }
  }

  bool sendBinaryNotify(const uint8_t* data, size_t len) {
    if (!txChar_ || !connected_ || !data || len == 0) return false;
    txChar_->setValue(data, len);
    return txChar_->notify();
  }

  void sendHello(const CharmHwStatus& hw, const CharmSettings& settings, uint8_t savedRuns) {
    JsonDocument doc;
    doc["t"] = "hello";
    doc["fw"] = CHARM_FW_VERSION;
    doc["name"] = CHARM_DEVICE_NAME;
    doc["board"] = CHARM_BOARD_ID;
    doc["shape"] = CHARM_SHAPE_STR;
    doc["w"] = LCD_WIDTH;
    doc["h"] = LCD_HEIGHT;
    doc["bat"] = hw.batteryPct;
    doc["usb"] = hw.usbVbus ? 1 : 0;
    doc["pmu"] = hw.pmuOk ? 1 : 0;
    doc["disp"] = hw.displayOk ? 1 : 0;
    doc["touch"] = hw.touchOk ? 1 : 0;
    doc["imu"] = hw.imuOk ? 1 : 0;
    doc["audio"] = hw.audioOk ? 1 : 0;
    doc["ble"] = hw.bleOk ? 1 : 0;
    doc["link"] = hw.bleConnected ? 1 : 0;
    doc["vol"] = settings.volumePct;
    doc["amode"] = settings.audioMode;
    doc["dim"] = settings.dimMode ? 1 : 0;
    doc["wake"] = settings.wakeAndFlip ? 1 : 0;
    doc["runs"] = savedRuns;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  void sendPmuStatus(const CharmHwStatus& hw) {
    JsonDocument doc;
    doc["t"] = "pmu";
    doc["bat"] = hw.batteryPct;
    doc["conn"] = hw.battConnected ? 1 : 0;
    doc["usb"] = hw.usbVbus ? 1 : 0;
    doc["chg"] = hw.charging ? 1 : 0;
    doc["st"] = chargerStatusLabel(hw.chargerStatus);
    doc["vbat"] = hw.battMv;
    doc["vbus"] = hw.vbusMv;
    doc["vsys"] = hw.sysMv;
    doc["ichg"] = hw.ichgMa;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  void sendAction(const char* cmd) {
    JsonDocument doc;
    doc["t"] = "act";
    doc["cmd"] = cmd;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  void sendStorageStatus(const CharmHwStatus& hw, uint16_t memos, uint16_t unsynced) {
    JsonDocument doc;
    doc["t"] = "storage";
    doc["mic"] = hw.micOk ? 1 : 0;
    doc["lfs"] = hw.lfsOk ? 1 : 0;
    doc["freeKb"] = hw.lfsFreeKb;
    doc["sd"] = hw.sdOk ? 1 : 0;
    doc["sdMb"] = hw.sdTotalMb;
    doc["memos"] = memos;
    doc["q"] = unsynced;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  void sendCoachTap(const char* topic) {
    JsonDocument doc;
    doc["t"] = "coach_tap";
    doc["topic"] = topic;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  void sendNetStatus(bool online) {
    JsonDocument doc;
    doc["t"] = "net";
    doc["on"] = online ? 1 : 0;
    String out;
    serializeJson(doc, out);
    sendJson(out);
  }

  // Must be called on Core 1 in loop() — drains USB Serial AND BLE completed JSON messages safely
  void poll() {
    while (Serial.available() > 0) {
      char c = (char)Serial.read();
      if (c == '\r') continue;
      if (c == '\n') {
        if (serialBuf_.length() > 0) {
          if (onJson_) onJson_(serialBuf_.c_str(), serialBuf_.length());
          serialBuf_.clear();
        }
      } else if (serialBuf_.length() < 6144) {
        serialBuf_ += c;
      }
    }

    for (uint8_t drained = 0; drained < kBleQueueCap; drained++) {
      String pending;
      if (rxMutex_ && xSemaphoreTake(rxMutex_, pdMS_TO_TICKS(5)) == pdTRUE) {
        if (bleCount_ > 0) {
          pending = std::move(bleQueue_[bleHead_]);
          bleQueue_[bleHead_].clear();
          bleHead_ = (uint8_t)((bleHead_ + 1) % kBleQueueCap);
          bleCount_--;
        }
        xSemaphoreGive(rxMutex_);
      }
      if (pending.length() == 0) break;
      if (onJson_) {
        onJson_(pending.c_str(), pending.length());
      }
    }

    uint32_t now = millis();
    if (bleOk_ && !connected_ && (uint32_t)(now - lastAdvCheckMs_) >= 5000U) {
      lastAdvCheckMs_ = now;
      NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
      if (adv && !adv->isAdvertising()) {
        adv->start();
      }
    }
  }

 private:
  void enqueueBleJson(const char* ptr, size_t len) {
    if (!ptr || len == 0 || !rxMutex_) return;
    String msg(ptr, len);
    if (xSemaphoreTake(rxMutex_, pdMS_TO_TICKS(20)) == pdTRUE) {
      if (bleCount_ >= kBleQueueCap) {
        bleQueue_[bleHead_].clear();
        bleHead_ = (uint8_t)((bleHead_ + 1) % kBleQueueCap);
        bleCount_--;
      }
      bleQueue_[bleTail_] = std::move(msg);
      bleTail_ = (uint8_t)((bleTail_ + 1) % kBleQueueCap);
      bleCount_++;
      xSemaphoreGive(rxMutex_);
    }
  }

  void handleBleChunk(const uint8_t* data, size_t len) {
    if (len < 2) return;
    uint8_t header = data[0];
    if (header == 0x00) {
      enqueueBleJson((const char*)(data + 1), len - 1);
      return;
    }
    uint8_t seq = header & 0x3F;
    if (header & 0x40) {
      if (len < 3) return;
      chunkTotal_ = data[1];
      chunkExpectedSeq_ = 1;
      chunkAccum_.clear();
      chunkAccum_.concat((const char*)(data + 2), len - 2);
      if (chunkTotal_ <= 1) {
        enqueueBleJson(chunkAccum_.c_str(), chunkAccum_.length());
        chunkAccum_.clear();
      }
    } else if (header & 0x80) {
      if (seq != chunkExpectedSeq_) {
        chunkAccum_.clear();
        chunkTotal_ = 0;
        return;
      }
      if (chunkAccum_.length() + (len - 1) <= 6144) {
        chunkAccum_.concat((const char*)(data + 1), len - 1);
      }
      chunkExpectedSeq_++;
      if (chunkExpectedSeq_ >= chunkTotal_ && chunkTotal_ > 0) {
        enqueueBleJson(chunkAccum_.c_str(), chunkAccum_.length());
        chunkAccum_.clear();
        chunkTotal_ = 0;
      }
    }
  }

  class ServerCallbacks : public NimBLEServerCallbacks {
   public:
    explicit ServerCallbacks(CharmBleUsbLink& owner) : owner_(owner) {}
    void onConnect(NimBLEServer* /*server*/, NimBLEConnInfo& connInfo) override {
      owner_.connected_ = true;
      owner_.peerMtu_ = max<uint16_t>(23, connInfo.getMTU());
    }
    void onMTUChange(uint16_t MTU, NimBLEConnInfo& /*connInfo*/) override {
      owner_.peerMtu_ = max<uint16_t>(23, MTU);
    }
    void onDisconnect(NimBLEServer* /*server*/, NimBLEConnInfo& /*connInfo*/, int /*reason*/) override {
      owner_.connected_ = false;
      owner_.peerMtu_ = 23;
      NimBLEDevice::startAdvertising();
    }
   private:
    CharmBleUsbLink& owner_;
  };

  class RxCallbacks : public NimBLECharacteristicCallbacks {
   public:
    explicit RxCallbacks(CharmBleUsbLink& owner) : owner_(owner) {}
    void onWrite(NimBLECharacteristic* chr, NimBLEConnInfo& /*connInfo*/) override {
      std::string val = chr->getValue();
      if (!val.empty()) {
        owner_.handleBleChunk((const uint8_t*)val.data(), val.size());
      }
    }
   private:
    CharmBleUsbLink& owner_;
  };

  class AudioCallbacks : public NimBLECharacteristicCallbacks {
   public:
    explicit AudioCallbacks(CharmBleUsbLink& owner) : owner_(owner) {}
    void onWrite(NimBLECharacteristic* chr, NimBLEConnInfo& /*connInfo*/) override {
      std::string val = chr->getValue();
      if (!val.empty() && owner_.onAudio_) {
        owner_.onAudio_((const uint8_t*)val.data(), val.size());
      }
    }
   private:
    CharmBleUsbLink& owner_;
  };

  NimBLEServer* server_ = nullptr;
  NimBLECharacteristic* rxChar_ = nullptr;
  NimBLECharacteristic* audioChar_ = nullptr;
  NimBLECharacteristic* txChar_ = nullptr;

  JsonCallback onJson_;
  AudioStreamCallback onAudio_;

  String serialBuf_;
  String chunkAccum_;
  uint8_t chunkTotal_ = 0;
  uint8_t chunkExpectedSeq_ = 0;

  static constexpr uint8_t kBleQueueCap = 8;
  SemaphoreHandle_t rxMutex_ = nullptr;
  String bleQueue_[kBleQueueCap];
  uint8_t bleHead_ = 0;
  uint8_t bleTail_ = 0;
  uint8_t bleCount_ = 0;
  volatile bool connected_ = false;
  volatile uint16_t peerMtu_ = 23;
  bool bleOk_ = false;
  uint32_t lastAdvCheckMs_ = 0;
};
