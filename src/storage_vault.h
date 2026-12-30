#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdint.h>
#include <stdlib.h>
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
  static constexpr uint8_t kMaxMemos = (CHARM_FLASH_MB >= 32) ? 192 : 40;
  static constexpr uint32_t kIndexMagic = 0x434D4D32UL; // "CMM2"
  static constexpr size_t kMinFreeLfsBytes = 512 * 1024;

  struct MemoIndexBlob {
    uint32_t magic;
    uint32_t nextId;
    uint8_t count;
    uint8_t pad[3];
    CharmMemoMeta items[kMaxMemos];
  };

  bool begin(CharmHwStatus& hw) {
    if (!sdMutex_) {
      sdMutex_ = xSemaphoreCreateMutex();
    }
    lfsOk_ = LittleFS.begin(true, "/lfs", 8, "spiffs");
    hw.lfsOk = lfsOk_;
    if (lfsOk_) {
      LittleFS.mkdir("/memos");
      LittleFS.mkdir("/coach");
      loadIndexAndRecoverOrphans();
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

  // Safe non-blocking probe: guarded by sdMutex_ so Core 0 audio never races unmount/remount.
  bool probeSdCard(CharmHwStatus& hw) {
    if (!lockSd()) return false;
    sdOk_.store(false, std::memory_order_release);
    sdVoiceMask_.store(0, std::memory_order_release);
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
        sdMountedOnce_ = true;
        hw.sdOk = true;
        hw.sdTotalMb = (uint32_t)(SD.cardSize() / (1024ULL * 1024ULL));
        ensureSdDirs(SD);
        scanSdCustomVoices(SD);
        sdOk_.store(true, std::memory_order_release);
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
        sdMountedOnce_ = true;
        hw.sdOk = true;
        hw.sdTotalMb = (uint32_t)(SD_MMC.cardSize() / (1024ULL * 1024ULL));
        ensureSdDirs(SD_MMC);
        scanSdCustomVoices(SD_MMC);
        sdOk_.store(true, std::memory_order_release);
      } else {
        SD_MMC.end();
      }
    }
#else
    (void)hw;
#endif
    bool ok = sdOk_.load(std::memory_order_acquire);
    unlockSd();
    return ok;
  }

  bool isLfsOk() const { return lfsOk_; }

  bool isSdOk() const { return sdOk_.load(std::memory_order_acquire); }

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

  // Saves memo atomically to LittleFS; never silently evicts unsynced memos.
  // Returns 0 if spool is full of unsynced memos (caller warns user instead of dropping prior memos).
  uint32_t saveMemo(
      const uint8_t* adpcm,
      size_t bytes,
      uint16_t durMs,
      uint16_t runOrd,
      uint8_t mode,
      uint8_t quickTag,
      CharmHwStatus& hw) {
    if (!lfsOk_ || !adpcm || bytes == 0) return 0;
    if (!ensureFreeSpaceForMemo(bytes + 16384)) return 0;
    if (index_.count >= kMaxMemos) {
      if (!evictOldestSyncedSlot()) return 0;
    }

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
    return id;
  }

  // Deferred SD WAV mirror called after Quick-Tag window closes so UI stays instant & filename includes tag.
  void mirrorMemoByIdToSd(uint32_t id) {
    if (!lfsOk_ || id == 0 || !sdOk_.load(std::memory_order_acquire)) return;
    CharmMemoMeta meta{};
    if (!findMemoById(id, meta)) return;
    if (!lockSd()) return;
    if (!sdOk_.load(std::memory_order_relaxed)) {
      unlockSd();
      return;
    }
    FS* fs = activeSdFs();
    if (fs) {
      mirrorMemoFromLfsToSd(*fs, meta);
    }
    unlockSd();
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

  void clearStaleUnsyncedCoachQuestions(uint32_t keepId) {
    bool changed = false;
    for (uint8_t i = 0; i < index_.count; i++) {
      if (!index_.items[i].synced && index_.items[i].mode == VOICE_MODE_COACH &&
          index_.items[i].id != keepId) {
        index_.items[i].synced = 1;
        changed = true;
      }
    }
    if (changed) saveIndex();
  }

  bool nextUnsyncedMemo(CharmMemoMeta& out, uint32_t skipId = 0, uint32_t afterId = 0) const {
    for (int i = (int)index_.count - 1; i >= 0; i--) {
      if (!index_.items[i].synced && index_.items[i].mode == VOICE_MODE_COACH &&
          index_.items[i].id != skipId && index_.items[i].id != afterId) {
        out = index_.items[i];
        return true;
      }
    }
    for (uint8_t i = 0; i < index_.count; i++) {
      if (!index_.items[i].synced && index_.items[i].id != skipId &&
          index_.items[i].id > afterId) {
        out = index_.items[i];
        return true;
      }
    }
    for (uint8_t i = 0; i < index_.count; i++) {
      if (!index_.items[i].synced && index_.items[i].id != skipId) {
        out = index_.items[i];
        return true;
      }
    }
    return false;
  }

  uint16_t otherUnsyncedCount(uint32_t excludeId1, uint32_t excludeId2 = 0) const {
    uint16_t n = 0;
    for (uint8_t i = 0; i < index_.count; i++) {
      uint32_t id = index_.items[i].id;
      if (!index_.items[i].synced && id != excludeId1 && id != excludeId2) n++;
    }
    return n;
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
    if (written == bytes && sdOk_.load(std::memory_order_acquire) && lockSd()) {
      if (sdOk_.load(std::memory_order_relaxed)) mirrorCoachToSd(adpcm, bytes);
      unlockSd();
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
    if (!rawJson || len == 0 || !sdOk_.load(std::memory_order_acquire) || !lockSd()) return;
    if (sdOk_.load(std::memory_order_relaxed)) {
      FS* fs = activeSdFs();
      if (fs) {
        char path[64];
        snprintf(path, sizeof(path), "/trackk/runs/run_%u_%lu.json",
                 (unsigned)runOrd, (unsigned long)(millis() / 1000UL));
        File f = fs->open(path, FILE_WRITE);
        if (f) {
          f.write((const uint8_t*)rawJson, len);
          f.close();
        }
      }
    }
    unlockSd();
  }

  // Called from Core 0 audio task: lock-free fast-path skips sdMutex_ when no SD clip exists.
  size_t loadCustomVoiceClip(uint8_t clipId, uint8_t* dst, size_t dstCap) {
    if (clipId >= 64 || !dst || dstCap == 0) return 0;
    if (!sdOk_.load(std::memory_order_acquire) ||
        ((sdVoiceMask_.load(std::memory_order_acquire) & (1ULL << clipId)) == 0)) {
      return 0;
    }
    if (!lockSd()) return 0;
    size_t got = 0;
    if (sdOk_.load(std::memory_order_relaxed) &&
        ((sdVoiceMask_.load(std::memory_order_relaxed) & (1ULL << clipId)) != 0)) {
      FS* fs = activeSdFs();
      if (fs) {
        char path[48];
        snprintf(path, sizeof(path), "/trackk/voices/%u.adp", (unsigned)clipId);
        File f = fs->open(path, FILE_READ);
        if (f) {
          size_t want = min<size_t>(f.size(), dstCap);
          got = f.read(dst, want);
          f.close();
        }
      }
    }
    unlockSd();
    return got;
  }

 private:
  bool lockSd() {
    if (!sdMutex_) return true;
    return xSemaphoreTake(sdMutex_, pdMS_TO_TICKS(500)) == pdTRUE;
  }

  void unlockSd() {
    if (sdMutex_) xSemaphoreGive(sdMutex_);
  }

  FS* activeSdFs() {
#if CHARM_SD_MODE == CHARM_SD_SPI
    return sdOk_.load(std::memory_order_relaxed) ? &SD : nullptr;
#elif CHARM_SD_MODE == CHARM_SD_SDMMC_1BIT
    return sdOk_.load(std::memory_order_relaxed) ? &SD_MMC : nullptr;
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
    uint64_t mask = 0;
    File dir = fs.open("/trackk/voices");
    if (!dir || !dir.isDirectory()) {
      sdVoiceMask_.store(0, std::memory_order_release);
      return;
    }
    for (File entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      if (!entry.isDirectory()) {
        const char* nm = entry.name();
        const char* base = strrchr(nm, '/');
        base = base ? base + 1 : nm;
        char* endPtr = nullptr;
        long id = strtol(base, &endPtr, 10);
        if (endPtr && strcmp(endPtr, ".adp") == 0 && id >= 0 && id < 64) {
          mask |= (1ULL << (uint8_t)id);
        }
      }
      entry.close();
    }
    dir.close();
    sdVoiceMask_.store(mask, std::memory_order_release);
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

  // Streams ADPCM from LittleFS -> decoded 16 kHz mono RIFF WAV on MicroSD using tiny stack buffers.
  void mirrorMemoFromLfsToSd(FS& sdFs, const CharmMemoMeta& meta) {
    char srcPath[32];
    snprintf(srcPath, sizeof(srcPath), "/memos/m_%lu.adp", (unsigned long)meta.id);
    File src = LittleFS.open(srcPath, FILE_READ);
    if (!src) return;

    char dstPath[72];
    snprintf(dstPath, sizeof(dstPath), "/trackk/memos/memo_%lu_r%u_%s.wav",
             (unsigned long)meta.id, (unsigned)meta.runOrd, quickTagSlug(meta.quickTag));
    File dst = sdFs.open(dstPath, FILE_WRITE);
    if (!dst) {
      src.close();
      return;
    }

    uint32_t sampleCount = meta.bytes * 2UL;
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
        1, 0,
        1, 0,
        (uint8_t)(sampleRate & 0xFF), (uint8_t)((sampleRate >> 8) & 0xFF),
        (uint8_t)((sampleRate >> 16) & 0xFF), (uint8_t)((sampleRate >> 24) & 0xFF),
        (uint8_t)(byteRate & 0xFF), (uint8_t)((byteRate >> 8) & 0xFF),
        (uint8_t)((byteRate >> 16) & 0xFF), (uint8_t)((byteRate >> 24) & 0xFF),
        2, 0,
        16, 0,
        'd', 'a', 't', 'a',
        (uint8_t)(dataBytes & 0xFF), (uint8_t)((dataBytes >> 8) & 0xFF),
        (uint8_t)((dataBytes >> 16) & 0xFF), (uint8_t)((dataBytes >> 24) & 0xFF),
    };
    dst.write(hdr, sizeof(hdr));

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
    uint8_t inBuf[128];
    int16_t pcmBuf[256];
    while (true) {
      size_t got = src.read(inBuf, sizeof(inBuf));
      if (got == 0) break;
      size_t pos = 0;
      for (size_t i = 0; i < got; i++) {
        uint8_t packed = inBuf[i];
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
        }
      }
      dst.write((const uint8_t*)pcmBuf, pos * sizeof(int16_t));
    }
    dst.close();
    src.close();
  }

  bool tryLoadIndexFile(const char* path) {
    File f = LittleFS.open(path, FILE_READ);
    if (!f) return false;
    MemoIndexBlob* tmp = (MemoIndexBlob*)malloc(sizeof(MemoIndexBlob));
    if (!tmp) {
      f.close();
      return false;
    }
    memset(tmp, 0, sizeof(MemoIndexBlob));
    bool ok = (f.read((uint8_t*)tmp, sizeof(MemoIndexBlob)) == sizeof(MemoIndexBlob)) &&
              (tmp->magic == kIndexMagic) && (tmp->count <= kMaxMemos);
    f.close();
    if (ok) {
      index_ = *tmp;
    }
    free(tmp);
    return ok;
  }

  void insertRecoveredMemoSorted(const CharmMemoMeta& meta) {
    if (index_.count >= kMaxMemos) return;
    uint8_t pos = index_.count;
    while (pos > 0 && index_.items[pos - 1].id > meta.id) {
      index_.items[pos] = index_.items[pos - 1];
      pos--;
    }
    index_.items[pos] = meta;
    index_.count++;
  }

  void loadIndexAndRecoverOrphans() {
    memset(&index_, 0, sizeof(index_));
    index_.magic = kIndexMagic;
    bool loadedIndex = tryLoadIndexFile("/memos/index.bin");
    if (!loadedIndex && tryLoadIndexFile("/memos/index.tmp")) {
      LittleFS.rename("/memos/index.tmp", "/memos/index.bin");
      loadedIndex = true;
    }

    // Reconcile /memos/ directory:
    // - If a valid index loaded, unindexed m_<id>.adp files are uncommitted partial writes -> remove.
    // - If both index files failed validation, re-index valid .adp memos instead of deleting rider audio.
    uint32_t maxFileId = index_.nextId;
    File dir = LittleFS.open("/memos");
    if (dir && dir.isDirectory()) {
      for (File entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
        if (!entry.isDirectory()) {
          const char* nm = entry.name();
          const char* base = strrchr(nm, '/');
          base = base ? base + 1 : nm;
          if (strncmp(base, "m_", 2) == 0) {
            char* endPtr = nullptr;
            unsigned long fid = strtoul(base + 2, &endPtr, 10);
            if (endPtr && strcmp(endPtr, ".adp") == 0 && fid > 0) {
              if (fid > maxFileId) maxFileId = (uint32_t)fid;
              if (loadedIndex) {
                CharmMemoMeta dummy{};
                if (!findMemoById((uint32_t)fid, dummy)) {
                  char orphanPath[40];
                  snprintf(orphanPath, sizeof(orphanPath), "/memos/%s", base);
                  entry.close();
                  LittleFS.remove(orphanPath);
                  continue;
                }
              } else {
                size_t sz = entry.size();
                if (sz < 1000 || sz > 245760) {
                  char badPath[40];
                  snprintf(badPath, sizeof(badPath), "/memos/%s", base);
                  entry.close();
                  LittleFS.remove(badPath);
                  continue;
                }
                uint32_t crcState = 0xFFFFFFFFUL;
                uint8_t buf[128];
                size_t totalRead = 0;
                while (true) {
                  size_t got = entry.read(buf, sizeof(buf));
                  if (got == 0) break;
                  crcState = charmCrc32Update(crcState, buf, got);
                  totalRead += got;
                }
                entry.close();
                if (totalRead == sz) {
                  CharmMemoMeta recovered{};
                  recovered.id = (uint32_t)fid;
                  recovered.runOrd = 0;
                  recovered.durMs = (uint16_t)min<uint32_t>(
                      60000UL, (uint32_t)((sz * 2UL * 1000UL) / AUDIO_SAMPLE_RATE));
                  recovered.bytes = (uint32_t)sz;
                  recovered.crc32 = ~crcState;
                  recovered.mode = VOICE_MODE_MEMO;
                  recovered.quickTag = QTAG_NONE;
                  recovered.synced = 0;
                  insertRecoveredMemoSorted(recovered);
                }
                continue;
              }
            }
          }
        }
        entry.close();
      }
      dir.close();
    }
    if (maxFileId > index_.nextId || (!loadedIndex && index_.count > 0)) {
      index_.nextId = maxFileId;
      saveIndex();
    }
  }

  // Atomic LittleFS replace: write index.tmp and rename directly over index.bin (no remove window).
  void saveIndex() {
    if (!lfsOk_) return;
    index_.magic = kIndexMagic;
    File f = LittleFS.open("/memos/index.tmp", FILE_WRITE);
    if (!f) return;
    size_t w = f.write((const uint8_t*)&index_, sizeof(index_));
    f.close();
    if (w == sizeof(index_)) {
      LittleFS.rename("/memos/index.tmp", "/memos/index.bin");
    } else {
      LittleFS.remove("/memos/index.tmp");
    }
  }

  bool ensureFreeSpaceForMemo(size_t needBytes) {
    while (true) {
      size_t total = LittleFS.totalBytes();
      size_t used = LittleFS.usedBytes();
      size_t freeB = (total > used) ? (total - used) : 0;
      if (freeB >= needBytes + kMinFreeLfsBytes) return true;
      if (!evictOldestSyncedSlot()) return false;
    }
  }

  bool evictOldestSyncedSlot() {
    int victim = -1;
    for (uint8_t i = 0; i < index_.count; i++) {
      if (index_.items[i].synced) {
        victim = i;
        break;
      }
    }
    if (victim < 0) return false;
    char path[32];
    snprintf(path, sizeof(path), "/memos/m_%lu.adp", (unsigned long)index_.items[victim].id);
    LittleFS.remove(path);
    for (int i = victim; i + 1 < index_.count; i++) {
      index_.items[i] = index_.items[i + 1];
    }
    index_.count--;
    saveIndex();
    return true;
  }

  bool lfsOk_ = false;
  std::atomic<bool> sdOk_{false};
  bool sdMountedOnce_ = false;
  std::atomic<uint64_t> sdVoiceMask_{0};
  SemaphoreHandle_t sdMutex_ = nullptr;
  MemoIndexBlob index_{};
#if CHARM_SD_MODE == CHARM_SD_SPI
  SPIClass sdSpi_{HSPI};
#endif
};
