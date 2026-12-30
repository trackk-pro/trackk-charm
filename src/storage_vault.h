#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <stdint.h>
#include <string.h>
#include "charm_config.h"
#include "charm_state.h"

#if CHARM_SD_MODE == CHARM_SD_SPI
#include <SD.h>
#include <SPI.h>
#elif CHARM_SD_MODE == CHARM_SD_SDMMC_1BIT
#include <SD_MMC.h>
#endif

struct CharmMemoMeta {
  uint32_t id;
  uint16_t runOrd;
  uint16_t durMs;
  uint32_t bytes;
  uint32_t crc32;
  uint8_t mode;      // CharmVoiceMode: 0=memo, 1=coach
  uint8_t quickTag;  // CharmQuickTag: 0..4
  uint8_t synced;    // 0=pending BLE upload, 1=synced
  uint8_t reserved;
};

// Two-layer offline storage:
// 1) Internal LittleFS spool (19.875 MB on 32MB boards / 3.875 MB on 16MB boards)
// 2) Zero-penalty auto-detected MicroSD "Pro Vault" (HSPI/SPI3_HOST on 2.06", SDMMC 1-bit on 1.8")
class CharmStorageVault {
 public:
  static constexpr uint8_t kMaxMemos = (CHARM_FLASH_MB >= 32) ? 64 : 14;
  static constexpr uint32_t kIndexMagic = 0x434D4D31UL; // "CMM1"
  static constexpr size_t kMinFreeLfsBytes = 512 * 1024;

  struct MemoIndexBlob {
    uint32_t magic;
    uint32_t nextId;
    uint8_t count;
    uint8_t pad[3];
    CharmMemoMeta items[kMaxMemos];
  };

  bool begin(CharmHwStatus& hw) {
    lfsOk_ = LittleFS.begin(true, "/lfs", 8, "spiffs");
    hw.lfsOk = lfsOk_;
    if (lfsOk_) {
      LittleFS.mkdir("/memos");
      LittleFS.mkdir("/coach");
      loadIndex();
      refreshLfsStats(hw);
    }
    probeSdCard(hw);
    return lfsOk_;
  }

  void refreshLfsStats(CharmHwStatus& hw) {
    if (!lfsOk_) {
      hw.lfsFreeKb = 0;
      return;
    }
    size_t total = LittleFS.totalBytes();
    size_t used = LittleFS.usedBytes();
    hw.lfsFreeKb = (total > used) ? (uint32_t)((total - used) / 1024U) : 0U;
  }

  // Safe non-blocking probe: 0 overhead and 0 background polling when no MicroSD card is inserted.
  bool probeSdCard(CharmHwStatus& hw) {
    sdOk_ = false;
    sdVoiceMask_ = 0;
    hw.sdOk = false;
    hw.sdTotalMb = 0;

#if CHARM_SD_MODE == CHARM_SD_SPI
    if (sdMountedOnce_) {
      SD.end();
      sdMountedOnce_ = false;
    }
    // Critical: HSPI = SPI3_HOST on ESP32-S3; SPI2_HOST (FSPI) is owned by QSPI AMOLED.
    sdSpi_.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
    if (SD.begin(SD_CS_PIN, sdSpi_, 16000000)) {
      if (SD.cardType() != CARD_NONE) {
        sdOk_ = true;
        sdMountedOnce_ = true;
        hw.sdOk = true;
        hw.sdTotalMb = (uint32_t)(SD.cardSize() / (1024ULL * 1024ULL));
        ensureSdDirs(SD);
        scanSdCustomVoices(SD);
      } else {
        SD.end();
      }
    }
#elif CHARM_SD_MODE == CHARM_SD_SDMMC_1BIT
    if (sdMountedOnce_) {
      SD_MMC.end();
      sdMountedOnce_ = false;
    }
    SD_MMC.setPins(SD_MMC_CLK_PIN, SD_MMC_CMD_PIN, SD_MMC_D0_PIN);
    if (SD_MMC.begin("/sdcard", true, false, 20000, 5)) {
      if (SD_MMC.cardType() != CARD_NONE) {
        sdOk_ = true;
        sdMountedOnce_ = true;
        hw.sdOk = true;
        hw.sdTotalMb = (uint32_t)(SD_MMC.cardSize() / (1024ULL * 1024ULL));
        ensureSdDirs(SD_MMC);
        scanSdCustomVoices(SD_MMC);
      } else {
        SD_MMC.end();
      }
    }
#else
    (void)hw;
#endif
    return sdOk_;
  }

  bool isLfsOk() const { return lfsOk_; }
  bool isSdOk() const { return sdOk_; }

  uint16_t totalMemoCount() const { return index_.count; }

  uint16_t unsyncedMemoCount() const {
    uint16_t n = 0;
    for (uint8_t i = 0; i < index_.count; i++) {
      if (!index_.items[i].synced) n++;
    }
    return n;
  }

  uint16_t latestMemoDurSec() const {
    if (index_.count == 0) return 0;
    return (uint16_t)((index_.items[index_.count - 1].durMs + 500) / 1000);
  }

  uint32_t saveMemo(
      const uint8_t* adpcm,
      size_t bytes,
      uint16_t durMs,
      uint16_t runOrd,
      uint8_t mode,
      uint8_t quickTag,
      CharmHwStatus& hw) {
    if (!lfsOk_ || !adpcm || bytes == 0) return 0;
    evictIfNeeded(bytes + 16384);

    uint32_t id = ++index_.nextId;
    char path[32];
    snprintf(path, sizeof(path), "/memos/m_%lu.adp", (unsigned long)id);
    File f = LittleFS.open(path, FILE_WRITE);
    if (!f) return 0;
    size_t written = f.write(adpcm, bytes);
    f.close();
    if (written != bytes) {
      LittleFS.remove(path);
      return 0;
    }

    if (index_.count >= kMaxMemos) {
      evictOneSlot();
    }
    CharmMemoMeta meta{};
    meta.id = id;
    meta.runOrd = runOrd;
    meta.durMs = durMs;
    meta.bytes = (uint32_t)bytes;
    meta.crc32 = charmCrc32(adpcm, bytes);
    meta.mode = mode;
    meta.quickTag = quickTag;
    meta.synced = 0;
    index_.items[index_.count++] = meta;
    saveIndex();
    refreshLfsStats(hw);

    if (sdOk_) {
      mirrorMemoWavToSd(meta, adpcm, bytes);
    }
    return id;
  }

  bool setMemoTag(uint32_t id, uint8_t quickTag) {
    for (uint8_t i = 0; i < index_.count; i++) {
      if (index_.items[i].id == id) {
        index_.items[i].quickTag = quickTag;
        saveIndex();
        return true;
      }
    }
    return false;
  }

  bool markMemoSynced(uint32_t id) {
    for (uint8_t i = 0; i < index_.count; i++) {
      if (index_.items[i].id == id) {
        index_.items[i].synced = 1;
        saveIndex();
        return true;
      }
    }
    return false;
  }

  bool findMemoById(uint32_t id, CharmMemoMeta& out) const {
    for (uint8_t i = 0; i < index_.count; i++) {
      if (index_.items[i].id == id) {
        out = index_.items[i];
        return true;
      }
    }
    return false;
  }

  bool nextUnsyncedMemo(CharmMemoMeta& out, uint32_t skipId = 0) const {
    for (uint8_t i = 0; i < index_.count; i++) {
      if (!index_.items[i].synced && index_.items[i].id != skipId) {
        out = index_.items[i];
        return true;
      }
    }
    return false;
  }

  size_t readMemoChunk(uint32_t id, size_t offset, uint8_t* dst, size_t maxLen) {
    if (!lfsOk_ || !dst || maxLen == 0) return 0;
    char path[32];
    snprintf(path, sizeof(path), "/memos/m_%lu.adp", (unsigned long)id);
    File f = LittleFS.open(path, FILE_READ);
    if (!f) return 0;
    if (!f.seek(offset)) {
      f.close();
      return 0;
    }
    size_t got = f.read(dst, maxLen);
    f.close();
    return got;
  }

  size_t loadLatestMemo(uint8_t* dst, size_t dstCap) {
    if (!lfsOk_ || index_.count == 0 || !dst || dstCap == 0) return 0;
    const CharmMemoMeta& last = index_.items[index_.count - 1];
    size_t want = min<size_t>(last.bytes, dstCap);
    return readMemoChunk(last.id, 0, dst, want);
  }

  bool saveCoachReply(const uint8_t* adpcm, size_t bytes, CharmHwStatus& hw) {
    if (!lfsOk_ || !adpcm || bytes == 0) return false;
    File f = LittleFS.open("/coach/latest.adp", FILE_WRITE);
    if (!f) return false;
    size_t written = f.write(adpcm, bytes);
    f.close();
    refreshLfsStats(hw);
    if (sdOk_ && written == bytes) {
      mirrorCoachToSd(adpcm, bytes);
    }
    return written == bytes;
  }

  bool hasSavedCoachReply() const {
    if (!lfsOk_) return false;
    return LittleFS.exists("/coach/latest.adp");
  }

  size_t loadLatestCoachReply(uint8_t* dst, size_t dstCap) {
    if (!lfsOk_ || !dst || dstCap == 0) return 0;
    File f = LittleFS.open("/coach/latest.adp", FILE_READ);
    if (!f) return 0;
    size_t want = min<size_t>(f.size(), dstCap);
    size_t got = f.read(dst, want);
    f.close();
    return got;
  }

  void archiveRunJsonToSd(uint16_t runOrd, const char* rawJson, size_t len) {
    if (!sdOk_ || !rawJson || len == 0) return;
    FS* fs = activeSdFs();
    if (!fs) return;
    char path[64];
    snprintf(path, sizeof(path), "/trackk/runs/run_%u_%lu.json",
             (unsigned)runOrd, (unsigned long)(millis() / 1000UL));
    File f = fs->open(path, FILE_WRITE);
    if (!f) return;
    f.write((const uint8_t*)rawJson, len);
    f.close();
  }

  // Optional custom SD voice pack override: /trackk/voices/<clipId>.adp (e.g., 30.adp = V_READY)
  bool hasCustomVoiceClip(uint8_t clipId) const {
    if (!sdOk_ || clipId >= 64) return false;
    return (sdVoiceMask_ & (1ULL << clipId)) != 0;
  }

  size_t loadCustomVoiceClip(uint8_t clipId, uint8_t* dst, size_t dstCap) {
    if (!hasCustomVoiceClip(clipId) || !dst || dstCap == 0) return 0;
    FS* fs = activeSdFs();
    if (!fs) return 0;
    char path[48];
    snprintf(path, sizeof(path), "/trackk/voices/%u.adp", (unsigned)clipId);
    File f = fs->open(path, FILE_READ);
    if (!f) return 0;
    size_t want = min<size_t>(f.size(), dstCap);
    size_t got = f.read(dst, want);
    f.close();
    return got;
  }

 private:
  FS* activeSdFs() {
#if CHARM_SD_MODE == CHARM_SD_SPI
    return sdOk_ ? &SD : nullptr;
#elif CHARM_SD_MODE == CHARM_SD_SDMMC_1BIT
    return sdOk_ ? &SD_MMC : nullptr;
#else
    return nullptr;
#endif
  }

  void ensureSdDirs(FS& fs) {
    fs.mkdir("/trackk");
    fs.mkdir("/trackk/memos");
    fs.mkdir("/trackk/runs");
    fs.mkdir("/trackk/coach");
    fs.mkdir("/trackk/voices");
  }

  void scanSdCustomVoices(FS& fs) {
    sdVoiceMask_ = 0;
    File dir = fs.open("/trackk/voices");
    if (!dir || !dir.isDirectory()) return;
    for (File entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      if (!entry.isDirectory()) {
        const char* nm = entry.name();
        const char* base = strrchr(nm, '/');
        base = base ? base + 1 : nm;
        char* endPtr = nullptr;
        long id = strtol(base, &endPtr, 10);
        if (endPtr && strcmp(endPtr, ".adp") == 0 && id >= 0 && id < 64) {
          sdVoiceMask_ |= (1ULL << (uint8_t)id);
        }
      }
      entry.close();
    }
    dir.close();
  }

  void mirrorCoachToSd(const uint8_t* adpcm, size_t bytes) {
    FS* fs = activeSdFs();
    if (!fs) return;
    char path[64];
    snprintf(path, sizeof(path), "/trackk/coach/coach_%lu.adp", (unsigned long)(millis() / 1000UL));
    File f = fs->open(path, FILE_WRITE);
    if (!f) return;
    f.write(adpcm, bytes);
    f.close();
  }

  // Writes a standard playable 16 kHz 16-bit mono RIFF WAV to MicroSD from ADPCM bytes.
  void mirrorMemoWavToSd(const CharmMemoMeta& meta, const uint8_t* adpcm, size_t bytes) {
    FS* fs = activeSdFs();
    if (!fs) return;
    char path[72];
    snprintf(path, sizeof(path), "/trackk/memos/memo_%lu_r%u_%s.wav",
             (unsigned long)meta.id, (unsigned)meta.runOrd, quickTagSlug(meta.quickTag));
    File f = fs->open(path, FILE_WRITE);
    if (!f) return;

    uint32_t sampleCount = (uint32_t)bytes * 2UL;
    uint32_t dataBytes = sampleCount * 2UL;
    uint32_t riffSize = 36UL + dataBytes;
    uint32_t sampleRate = AUDIO_SAMPLE_RATE;
    uint32_t byteRate = sampleRate * 2UL;
    uint8_t hdr[44] = {
        'R', 'I', 'F', 'F',
        (uint8_t)(riffSize & 0xFF), (uint8_t)((riffSize >> 8) & 0xFF),
        (uint8_t)((riffSize >> 16) & 0xFF), (uint8_t)((riffSize >> 24) & 0xFF),
        'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ',
        16, 0, 0, 0,
        1, 0, // PCM
        1, 0, // Mono
        (uint8_t)(sampleRate & 0xFF), (uint8_t)((sampleRate >> 8) & 0xFF),
        (uint8_t)((sampleRate >> 16) & 0xFF), (uint8_t)((sampleRate >> 24) & 0xFF),
        (uint8_t)(byteRate & 0xFF), (uint8_t)((byteRate >> 8) & 0xFF),
        (uint8_t)((byteRate >> 16) & 0xFF), (uint8_t)((byteRate >> 24) & 0xFF),
        2, 0, // block align
        16, 0, // bits per sample
        'd', 'a', 't', 'a',
        (uint8_t)(dataBytes & 0xFF), (uint8_t)((dataBytes >> 8) & 0xFF),
        (uint8_t)((dataBytes >> 16) & 0xFF), (uint8_t)((dataBytes >> 24) & 0xFF),
    };
    f.write(hdr, sizeof(hdr));

    static const int8_t kIdx[16] = {
        -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
    static const int16_t kStep[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37,
        41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173,
        190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
        2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
        7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
        20350, 22385, 24623, 27086, 29794, 32767};

    int32_t pred = 0;
    int8_t stepIdx = 0;
    int16_t pcmBuf[256];
    size_t pos = 0;
    for (size_t i = 0; i < bytes; i++) {
      uint8_t packed = adpcm[i];
      for (int h = 0; h < 2; h++) {
        uint8_t code = (h == 0) ? (packed & 0x0F) : (packed >> 4);
        int32_t step = kStep[stepIdx];
        int32_t diff = step >> 3;
        if (code & 4) diff += step;
        if (code & 2) diff += step >> 1;
        if (code & 1) diff += step >> 2;
        pred += (code & 8) ? -diff : diff;
        if (pred > 32767) pred = 32767;
        else if (pred < -32768) pred = -32768;
        stepIdx += kIdx[code];
        if (stepIdx < 0) stepIdx = 0;
        else if (stepIdx > 88) stepIdx = 88;
        pcmBuf[pos++] = (int16_t)pred;
        if (pos == 256) {
          f.write((const uint8_t*)pcmBuf, pos * sizeof(int16_t));
          pos = 0;
        }
      }
    }
    if (pos > 0) {
      f.write((const uint8_t*)pcmBuf, pos * sizeof(int16_t));
    }
    f.close();
  }

  void loadIndex() {
    memset(&index_, 0, sizeof(index_));
    index_.magic = kIndexMagic;
    File f = LittleFS.open("/memos/index.bin", FILE_READ);
    if (!f) return;
    MemoIndexBlob tmp{};
    if (f.read((uint8_t*)&tmp, sizeof(tmp)) == sizeof(tmp) && tmp.magic == kIndexMagic && tmp.count <= kMaxMemos) {
      index_ = tmp;
    }
    f.close();
  }

  void saveIndex() {
    if (!lfsOk_) return;
    index_.magic = kIndexMagic;
    File f = LittleFS.open("/memos/index.tmp", FILE_WRITE);
    if (!f) return;
    size_t w = f.write((const uint8_t*)&index_, sizeof(index_));
    f.close();
    if (w == sizeof(index_)) {
      LittleFS.remove("/memos/index.bin");
      LittleFS.rename("/memos/index.tmp", "/memos/index.bin");
    } else {
      LittleFS.remove("/memos/index.tmp");
    }
  }

  void evictIfNeeded(size_t needBytes) {
    while (index_.count > 0) {
      size_t total = LittleFS.totalBytes();
      size_t used = LittleFS.usedBytes();
      size_t freeB = (total > used) ? (total - used) : 0;
      if (freeB >= needBytes + kMinFreeLfsBytes) break;
      evictOneSlot();
    }
  }

  void evictOneSlot() {
    if (index_.count == 0) return;
    int victim = -1;
    for (uint8_t i = 0; i < index_.count; i++) {
      if (index_.items[i].synced) {
        victim = i;
        break;
      }
    }
    if (victim < 0) victim = 0;
    char path[32];
    snprintf(path, sizeof(path), "/memos/m_%lu.adp", (unsigned long)index_.items[victim].id);
    LittleFS.remove(path);
    for (int i = victim; i + 1 < index_.count; i++) {
      index_.items[i] = index_.items[i + 1];
    }
    index_.count--;
    saveIndex();
  }

  bool lfsOk_ = false;
  bool sdOk_ = false;
  bool sdMountedOnce_ = false;
  uint64_t sdVoiceMask_ = 0;
  MemoIndexBlob index_{};
#if CHARM_SD_MODE == CHARM_SD_SPI
  SPIClass sdSpi_{HSPI};
#endif
};
