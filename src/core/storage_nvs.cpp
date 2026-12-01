#include "storage_nvs.h"

#include <stdio.h>
#include <string.h>

#ifdef ARDUINO
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#endif

namespace {

constexpr const char* kCustomDir = "/custom";
constexpr size_t kMaxPathLen = 64;
constexpr size_t kStrCmpBufLen = 256;
constexpr size_t kBlobCmpStackLen = 512;

bool isAllowedNameChar(char c) {
  return (c >= 'a' && c <= 'z') ||
         (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') ||
         (c == '-') ||
         (c == '_');
}

size_t copyDefaultString(char* outBuf, size_t maxLen, const char* defaultVal) {
  if (outBuf == nullptr || maxLen == 0) {
    return 0;
  }
  const char* src = (defaultVal != nullptr) ? defaultVal : "";
  const size_t srcLen = strlen(src);
  const size_t copyLen = (srcLen < (maxLen - 1U)) ? srcLen : (maxLen - 1U);
  if (copyLen > 0) {
    memcpy(outBuf, src, copyLen);
  }
  outBuf[copyLen] = '\0';
  return copyLen;
}

} // namespace

StorageNvs::StorageNvs()
    : initialized_(false), fsReady_(false) {}

bool StorageNvs::isValidNsAndKey(const char* ns, const char* key) {
  return ns != nullptr && ns[0] != '\0' && key != nullptr && key[0] != '\0';
}

bool StorageNvs::sanitizeName(const char* rawName, char* outName, size_t outSize) {
  if (rawName == nullptr || outName == nullptr || outSize < 2) {
    return false;
  }
  const size_t maxChars = ((outSize - 1U) < (MAX_CUSTOM_NAME_LEN - 1U))
      ? (outSize - 1U)
      : (MAX_CUSTOM_NAME_LEN - 1U);
  size_t outIdx = 0;
  for (size_t i = 0; rawName[i] != '\0' && outIdx < maxChars; ++i) {
    const char c = rawName[i];
    if (isAllowedNameChar(c)) {
      outName[outIdx++] = c;
    }
  }
  outName[outIdx] = '\0';
  return outIdx > 0;
}

bool StorageNvs::buildCustomPath(const char* rawName, char* outPath, size_t outSize) {
  char clean[MAX_CUSTOM_NAME_LEN];
  if (!sanitizeName(rawName, clean, sizeof(clean))) {
    return false;
  }
  const int n = snprintf(outPath, outSize, "%s/%s.bin", kCustomDir, clean);
  return (n > 0 && static_cast<size_t>(n) < outSize);
}

bool StorageNvs::init() {
  initialized_ = true;
#ifdef ARDUINO
  fsReady_ = LittleFS.begin(true);
  if (fsReady_) {
    if (!LittleFS.exists(kCustomDir)) {
      LittleFS.mkdir(kCustomDir);
    }
  }
  return fsReady_;
#else
  fsReady_ = false;
  return true;
#endif
}

uint32_t StorageNvs::getU32(const char* ns, const char* key, uint32_t defaultVal) {
  if (!isValidNsAndKey(ns, key)) {
    return defaultVal;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, true)) {
    return defaultVal;
  }
  const uint32_t val = prefs.isKey(key) ? prefs.getUInt(key, defaultVal) : defaultVal;
  prefs.end();
  return val;
#else
  return defaultVal;
#endif
}

bool StorageNvs::putU32(const char* ns, const char* key, uint32_t val) {
  if (!isValidNsAndKey(ns, key)) {
    return false;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, false)) {
    return false;
  }
  if (prefs.isKey(key) && prefs.getUInt(key, val ^ 1U) == val) {
    prefs.end();
    return true; // Unchanged: skip flash write for NVS wear-leveling
  }
  const size_t written = prefs.putUInt(key, val);
  prefs.end();
  return written == sizeof(uint32_t);
#else
  (void)val;
  return true;
#endif
}

int32_t StorageNvs::getI32(const char* ns, const char* key, int32_t defaultVal) {
  if (!isValidNsAndKey(ns, key)) {
    return defaultVal;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, true)) {
    return defaultVal;
  }
  const int32_t val = prefs.isKey(key) ? prefs.getInt(key, defaultVal) : defaultVal;
  prefs.end();
  return val;
#else
  return defaultVal;
#endif
}

bool StorageNvs::putI32(const char* ns, const char* key, int32_t val) {
  if (!isValidNsAndKey(ns, key)) {
    return false;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, false)) {
    return false;
  }
  if (prefs.isKey(key) && prefs.getInt(key, val ^ 1) == val) {
    prefs.end();
    return true; // Unchanged: skip flash write
  }
  const size_t written = prefs.putInt(key, val);
  prefs.end();
  return written == sizeof(int32_t);
#else
  (void)val;
  return true;
#endif
}

size_t StorageNvs::getString(const char* ns, const char* key, char* outBuf, size_t maxLen, const char* defaultVal) {
  if (outBuf == nullptr || maxLen == 0) {
    return 0;
  }
  if (!isValidNsAndKey(ns, key)) {
    return copyDefaultString(outBuf, maxLen, defaultVal);
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, true)) {
    return copyDefaultString(outBuf, maxLen, defaultVal);
  }
  if (!prefs.isKey(key)) {
    prefs.end();
    return copyDefaultString(outBuf, maxLen, defaultVal);
  }
  outBuf[0] = '\0';
  const size_t len = prefs.getString(key, outBuf, maxLen);
  outBuf[maxLen - 1U] = '\0';
  prefs.end();
  return len;
#else
  return copyDefaultString(outBuf, maxLen, defaultVal);
#endif
}

bool StorageNvs::putString(const char* ns, const char* key, const char* val) {
  if (!isValidNsAndKey(ns, key)) {
    return false;
  }
  const char* safeVal = (val != nullptr) ? val : "";
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, false)) {
    return false;
  }
  const size_t newLen = strlen(safeVal);
  if (prefs.isKey(key) && newLen < kStrCmpBufLen) {
    char existing[kStrCmpBufLen];
    existing[0] = '\0';
    prefs.getString(key, existing, sizeof(existing));
    if (strcmp(existing, safeVal) == 0) {
      prefs.end();
      return true; // Unchanged: skip flash write
    }
  }
  const size_t written = prefs.putString(key, safeVal);
  const bool ok = (newLen == 0) ? prefs.isKey(key) : (written == newLen);
  prefs.end();
  return ok;
#else
  (void)safeVal;
  return true;
#endif
}

size_t StorageNvs::getBlob(const char* ns, const char* key, void* outBuf, size_t maxLen) {
  if (!isValidNsAndKey(ns, key) || outBuf == nullptr || maxLen == 0) {
    return 0;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, true)) {
    return 0;
  }
  if (!prefs.isKey(key)) {
    prefs.end();
    return 0;
  }
  const size_t got = prefs.getBytes(key, outBuf, maxLen);
  prefs.end();
  return got;
#else
  return 0;
#endif
}

bool StorageNvs::putBlob(const char* ns, const char* key, const void* data, size_t len) {
  if (!isValidNsAndKey(ns, key) || data == nullptr || len == 0) {
    return false;
  }
#ifdef ARDUINO
  Preferences prefs;
  if (!prefs.begin(ns, false)) {
    return false;
  }
  if (prefs.isKey(key) && len <= kBlobCmpStackLen && prefs.getBytesLength(key) == len) {
    uint8_t existing[kBlobCmpStackLen];
    if (prefs.getBytes(key, existing, len) == len && memcmp(existing, data, len) == 0) {
      prefs.end();
      return true; // Unchanged: skip flash write
    }
  }
  const size_t written = prefs.putBytes(key, data, len);
  prefs.end();
  return written == len;
#else
  return true;
#endif
}

bool StorageNvs::factoryReset() {
#ifdef ARDUINO
  static const char* const kAllNamespaces[] = {
    NvsNs::SYS,
    NvsNs::PET,
    NvsNs::SCORES,
    NvsNs::WIFI,
    NvsNs::NOTIFY,
    NvsNs::IMU,
    NvsNs::WIDGETS
  };

  bool ok = true;
  for (size_t i = 0; i < (sizeof(kAllNamespaces) / sizeof(kAllNamespaces[0])); ++i) {
    Preferences prefs;
    if (prefs.begin(kAllNamespaces[i], false)) {
      if (!prefs.clear()) {
        ok = false;
      }
      prefs.end();
    } else {
      ok = false;
    }
  }

  if (fsReady_) {
    // Collect file paths first, close directory handle, then remove to avoid iterator invalidation.
    char pathsToRemove[MAX_CUSTOM_IMAGES * 2][kMaxPathLen];
    uint8_t removeCount = 0;
    File dir = LittleFS.open(kCustomDir);
    if (dir && dir.isDirectory()) {
      File entry = dir.openNextFile();
      while (entry && removeCount < (MAX_CUSTOM_IMAGES * 2)) {
        if (!entry.isDirectory()) {
          const char* rawName = entry.name();
          if (rawName != nullptr && rawName[0] != '\0') {
            if (rawName[0] == '/') {
              snprintf(pathsToRemove[removeCount], kMaxPathLen, "%s", rawName);
            } else {
              snprintf(pathsToRemove[removeCount], kMaxPathLen, "%s/%s", kCustomDir, rawName);
            }
            ++removeCount;
          }
        }
        entry.close();
        entry = dir.openNextFile();
      }
      if (entry) {
        entry.close();
      }
      dir.close();
    }
    for (uint8_t i = 0; i < removeCount; ++i) {
      LittleFS.remove(pathsToRemove[i]);
    }
  }
  return ok;
#else
  return true;
#endif
}

uint8_t StorageNvs::countCustomImageFiles() {
#ifdef ARDUINO
  if (!fsReady_) {
    return 0;
  }
  File dir = LittleFS.open(kCustomDir);
  if (!dir || !dir.isDirectory()) {
    return 0;
  }
  uint8_t count = 0;
  File entry = dir.openNextFile();
  while (entry) {
    if (!entry.isDirectory()) {
      const char* rawName = entry.name();
      if (rawName != nullptr) {
        const size_t nlen = strlen(rawName);
        if (nlen > 4 && strcmp(rawName + nlen - 4, ".bin") == 0) {
          ++count;
        }
      }
    }
    entry.close();
    entry = dir.openNextFile();
  }
  dir.close();
  return count;
#else
  return 0;
#endif
}

uint8_t StorageNvs::listCustomImages(CustomImageMeta* outList, uint8_t maxItems) {
  if (outList == nullptr || maxItems == 0) {
    return 0;
  }
#ifdef ARDUINO
  if (!fsReady_) {
    return 0;
  }
  File dir = LittleFS.open(kCustomDir);
  if (!dir || !dir.isDirectory()) {
    return 0;
  }

  const uint8_t cap = (maxItems < MAX_CUSTOM_IMAGES) ? maxItems : MAX_CUSTOM_IMAGES;
  uint8_t found = 0;
  File entry = dir.openNextFile();

  while (entry && found < cap) {
    if (!entry.isDirectory()) {
      const char* rawName = entry.name();
      if (rawName != nullptr) {
        const char* base = strrchr(rawName, '/');
        base = (base != nullptr) ? (base + 1) : rawName;
        const size_t blen = strlen(base);
        if (blen > 4 && strcmp(base + blen - 4, ".bin") == 0) {
          uint8_t hdr[CUSTOM_HEADER_BYTES];
          if (entry.size() >= (CUSTOM_HEADER_BYTES + OLED_FB_BYTES) &&
              entry.read(hdr, CUSTOM_HEADER_BYTES) == CUSTOM_HEADER_BYTES) {
            const uint8_t frames = hdr[0];
            const uint16_t delayMs = static_cast<uint16_t>(hdr[1] | (static_cast<uint16_t>(hdr[2]) << 8));
            const size_t expectedMinSize = CUSTOM_HEADER_BYTES + static_cast<size_t>(frames) * OLED_FB_BYTES;
            if (frames >= 1 && frames <= MAX_CUSTOM_FRAMES && entry.size() >= expectedMinSize) {
              char stem[MAX_CUSTOM_NAME_LEN];
              const size_t stemLen = ((blen - 4U) < (MAX_CUSTOM_NAME_LEN - 1U))
                  ? (blen - 4U)
                  : (MAX_CUSTOM_NAME_LEN - 1U);
              memcpy(stem, base, stemLen);
              stem[stemLen] = '\0';

              if (sanitizeName(stem, outList[found].name, sizeof(outList[found].name))) {
                outList[found].frames = frames;
                outList[found].frameDelayMs = (delayMs > 0) ? delayMs : 150;
                ++found;
              }
            }
          }
        }
      }
    }
    entry.close();
    entry = dir.openNextFile();
  }
  if (entry) {
    entry.close();
  }
  dir.close();
  return found;
#else
  return 0;
#endif
}

bool StorageNvs::saveCustomImage(const char* name, uint8_t frames, uint16_t frameDelayMs,
                                 const uint8_t* rawFrames, size_t byteLen) {
  if (rawFrames == nullptr || frames == 0 || frames > MAX_CUSTOM_FRAMES) {
    return false;
  }
  if (byteLen != static_cast<size_t>(frames) * OLED_FB_BYTES) {
    return false;
  }

  char path[kMaxPathLen];
  if (!buildCustomPath(name, path, sizeof(path))) {
    return false;
  }

#ifdef ARDUINO
  if (!fsReady_) {
    return false;
  }
  if (!LittleFS.exists(kCustomDir)) {
    LittleFS.mkdir(kCustomDir);
  }
  const bool overwriting = LittleFS.exists(path);
  if (!overwriting && countCustomImageFiles() >= MAX_CUSTOM_IMAGES) {
    return false;
  }

  File f = LittleFS.open(path, FILE_WRITE);
  if (!f) {
    return false;
  }

  const uint8_t hdr[CUSTOM_HEADER_BYTES] = {
    frames,
    static_cast<uint8_t>(frameDelayMs & 0xFFU),
    static_cast<uint8_t>((frameDelayMs >> 8) & 0xFFU),
    0x00
  };
  const size_t wHdr = f.write(hdr, CUSTOM_HEADER_BYTES);
  const size_t wData = f.write(rawFrames, byteLen);
  f.close();

  if (wHdr != CUSTOM_HEADER_BYTES || wData != byteLen) {
    LittleFS.remove(path);
    return false;
  }
  return true;
#else
  return false;
#endif
}

bool StorageNvs::loadCustomImageFrame(const char* name, uint8_t frameIdx, uint8_t* out1024Bytes,
                                      uint8_t* outTotalFrames, uint16_t* outDelayMs) {
  if (out1024Bytes == nullptr) {
    return false;
  }
  char path[kMaxPathLen];
  if (!buildCustomPath(name, path, sizeof(path))) {
    return false;
  }

#ifdef ARDUINO
  if (!fsReady_) {
    return false;
  }
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    return false;
  }

  uint8_t hdr[CUSTOM_HEADER_BYTES];
  if (f.read(hdr, CUSTOM_HEADER_BYTES) != CUSTOM_HEADER_BYTES) {
    f.close();
    return false;
  }

  const uint8_t totalFrames = hdr[0];
  const uint16_t delayMs = static_cast<uint16_t>(hdr[1] | (static_cast<uint16_t>(hdr[2]) << 8));
  if (totalFrames == 0 || totalFrames > MAX_CUSTOM_FRAMES || frameIdx >= totalFrames) {
    f.close();
    return false;
  }

  if (outTotalFrames != nullptr) {
    *outTotalFrames = totalFrames;
  }
  if (outDelayMs != nullptr) {
    *outDelayMs = (delayMs > 0) ? delayMs : 150;
  }

  const size_t frameOffset = CUSTOM_HEADER_BYTES + static_cast<size_t>(frameIdx) * OLED_FB_BYTES;
  if (!f.seek(frameOffset)) {
    f.close();
    return false;
  }
  const size_t got = f.read(out1024Bytes, OLED_FB_BYTES);
  f.close();
  return got == OLED_FB_BYTES;
#else
  (void)frameIdx;
  (void)outTotalFrames;
  (void)outDelayMs;
  return false;
#endif
}

bool StorageNvs::deleteCustomImage(const char* name) {
  char path[kMaxPathLen];
  if (!buildCustomPath(name, path, sizeof(path))) {
    return false;
  }
#ifdef ARDUINO
  if (!fsReady_) {
    return false;
  }
  if (!LittleFS.exists(path)) {
    return false;
  }
  return LittleFS.remove(path);
#else
  return false;
#endif
}
