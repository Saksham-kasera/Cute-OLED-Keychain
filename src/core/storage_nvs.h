#pragma once

#include <stddef.h>
#include <stdint.h>
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include "contracts/storage_api.h"

class StorageNvs final : public IStorageService {
public:
  static constexpr uint8_t MAX_CUSTOM_FRAMES = 32;
  static constexpr size_t CUSTOM_HEADER_BYTES = 4;

  StorageNvs();

  bool init() override;

  uint32_t getU32(const char* ns, const char* key, uint32_t defaultVal = 0) override;
  bool putU32(const char* ns, const char* key, uint32_t val) override;
  int32_t getI32(const char* ns, const char* key, int32_t defaultVal = 0) override;
  bool putI32(const char* ns, const char* key, int32_t val) override;
  size_t getString(const char* ns, const char* key, char* outBuf, size_t maxLen, const char* defaultVal = "") override;
  bool putString(const char* ns, const char* key, const char* val) override;
  size_t getBlob(const char* ns, const char* key, void* outBuf, size_t maxLen) override;
  bool putBlob(const char* ns, const char* key, const void* data, size_t len) override;
  bool factoryReset() override;

  uint8_t listCustomImages(CustomImageMeta* outList, uint8_t maxItems) override;
  bool saveCustomImage(const char* name, uint8_t frames, uint16_t frameDelayMs,
                       const uint8_t* rawFrames, size_t byteLen) override;
  bool loadCustomImageFrame(const char* name, uint8_t frameIdx, uint8_t* out1024Bytes,
                            uint8_t* outTotalFrames = nullptr, uint16_t* outDelayMs = nullptr) override;
  bool deleteCustomImage(const char* name) override;

  bool isFsReady() const { return fsReady_; }
  static bool sanitizeName(const char* rawName, char* outName, size_t outSize);

private:
  static bool buildCustomPath(const char* rawName, char* outPath, size_t outSize);
  static bool isValidNsAndKey(const char* ns, const char* key);
  uint8_t countCustomImageFiles();

  bool initialized_;
  bool fsReady_;
};
