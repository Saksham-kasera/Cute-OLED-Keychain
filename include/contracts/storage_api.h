#pragma once
#include <stdint.h>
#include <stddef.h>
#include "types.h"
#include "config.h"

struct CustomImageMeta {
  char name[MAX_CUSTOM_NAME_LEN];
  uint8_t frames;      // 1 = static 128x64 image, >1 = animation frames
  uint16_t frameDelayMs;
};

class IStorageService {
public:
  virtual ~IStorageService() = default;
  virtual bool init() = 0;

  // Wear-leveled NVS primitives (only writes when value changed)
  virtual uint32_t getU32(const char* ns, const char* key, uint32_t defaultVal = 0) = 0;
  virtual bool putU32(const char* ns, const char* key, uint32_t val) = 0;
  virtual int32_t getI32(const char* ns, const char* key, int32_t defaultVal = 0) = 0;
  virtual bool putI32(const char* ns, const char* key, int32_t val) = 0;
  virtual size_t getString(const char* ns, const char* key, char* outBuf, size_t maxLen, const char* defaultVal = "") = 0;
  virtual bool putString(const char* ns, const char* key, const char* val) = 0;
  virtual size_t getBlob(const char* ns, const char* key, void* outBuf, size_t maxLen) = 0;
  virtual bool putBlob(const char* ns, const char* key, const void* data, size_t len) = 0;
  virtual bool factoryReset() = 0;

  // LittleFS Custom 1-bpp Display Images & Animations (/custom/<name>.bin)
  // Binary format: [frames:u8][delayLo:u8][delayHi:u8][reserved:u8][frame0:1024B]...[frameN:1024B]
  virtual uint8_t listCustomImages(CustomImageMeta* outList, uint8_t maxItems) = 0;
  virtual bool saveCustomImage(const char* name, uint8_t frames, uint16_t frameDelayMs,
                               const uint8_t* rawFrames, size_t byteLen) = 0;
  virtual bool loadCustomImageFrame(const char* name, uint8_t frameIdx, uint8_t* out1024Bytes,
                                    uint8_t* outTotalFrames = nullptr, uint16_t* outDelayMs = nullptr) = 0;
  virtual bool deleteCustomImage(const char* name) = 0;
};
