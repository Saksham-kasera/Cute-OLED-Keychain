#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/input_events.h"
#include "contracts/motion_events.h"
#include "contracts/renderer.h"
#include "contracts/storage_api.h"

namespace host_stubs {

// ============================================================================
// MockRenderer — In-memory 1-bpp framebuffer + draw call counters
// ============================================================================
class MockRenderer final : public IRenderer {
public:
  explicit MockRenderer(int16_t w = DISPLAY_W, int16_t h = DISPLAY_H)
      : width_(w),
        height_(h),
        brightness_(207),
        displayOn_(true),
        flipped_(false),
        shiftX_(0),
        shiftY_(0),
        presentCount_(0),
        textDrawCount_(0),
        fb_(static_cast<size_t>((w * h + 7) / 8), 0) {}

  bool init() override {
    clear(Color::OFF);
    displayOn_ = true;
    return true;
  }

  int16_t width() const override { return width_; }
  int16_t height() const override { return height_; }

  void clear(Color c = Color::OFF) override {
    const uint8_t fill = (c == Color::ON) ? 0xFFU : 0x00U;
    memset(fb_.data(), fill, fb_.size());
  }

  void drawPixel(int16_t x, int16_t y, Color c = Color::ON) override {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
      return;
    }
    const size_t bitIdx = static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x);
    const size_t byteIdx = bitIdx >> 3;
    const uint8_t mask = static_cast<uint8_t>(1U << (bitIdx & 7U));
    if (c == Color::ON) {
      fb_[byteIdx] |= mask;
    } else if (c == Color::OFF) {
      fb_[byteIdx] &= static_cast<uint8_t>(~mask);
    } else {
      fb_[byteIdx] ^= mask;
    }
  }

  bool getPixel(int16_t x, int16_t y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
      return false;
    }
    const size_t bitIdx = static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x);
    return (fb_[bitIdx >> 3] & static_cast<uint8_t>(1U << (bitIdx & 7U))) != 0U;
  }

  void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color c = Color::ON) override {
    drawPixel(x0, y0, c);
    drawPixel(x1, y1, c);
  }

  void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) override {
    if (w <= 0 || h <= 0) return;
    drawPixel(x, y, c);
    drawPixel(static_cast<int16_t>(x + w - 1), static_cast<int16_t>(y + h - 1), c);
  }

  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) override {
    for (int16_t yy = y; yy < y + h; ++yy) {
      for (int16_t xx = x; xx < x + w; ++xx) {
        drawPixel(xx, yy, c);
      }
    }
  }

  void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) override {
    (void)r;
    drawRect(x, y, w, h, c);
  }

  void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) override {
    (void)r;
    fillRect(x, y, w, h, c);
  }

  void drawCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) override {
    (void)r;
    drawPixel(x, y, c);
  }

  void fillCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) override {
    (void)r;
    drawPixel(x, y, c);
  }

  void drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                    int16_t x2, int16_t y2, Color c = Color::ON) override {
    drawPixel(x0, y0, c);
    drawPixel(x1, y1, c);
    drawPixel(x2, y2, c);
  }

  void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                    int16_t x2, int16_t y2, Color c = Color::ON) override {
    drawTriangle(x0, y0, x1, y1, x2, y2, c);
  }

  void drawBitmap1bpp(int16_t x, int16_t y, const uint8_t* bmp,
                      int16_t w, int16_t h, Color c = Color::ON) override {
    if (!bmp || w <= 0 || h <= 0) return;
    const int16_t rowBytes = static_cast<int16_t>((w + 7) / 8);
    for (int16_t row = 0; row < h; ++row) {
      for (int16_t col = 0; col < w; ++col) {
        const uint8_t b = bmp[row * rowBytes + (col >> 3)];
        if (b & static_cast<uint8_t>(0x80U >> (col & 7))) {
          drawPixel(static_cast<int16_t>(x + col), static_cast<int16_t>(y + row), c);
        }
      }
    }
  }

  void drawText(int16_t x, int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) override {
    (void)x;
    (void)y;
    (void)scale;
    (void)c;
    if (text != nullptr) {
      lastText_ = text;
      ++textDrawCount_;
    }
  }

  void drawTextCentered(int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) override {
    drawText(0, y, text, scale, c);
  }

  void setBrightness(uint8_t level0To255) override { brightness_ = level0To255; }
  uint8_t brightness() const override { return brightness_; }
  void setDisplayPower(bool on) override { displayOn_ = on; }
  void setFlipped(bool upsideDown) override { flipped_ = upsideDown; }
  void applyBurnInShift(int8_t dx, int8_t dy) override {
    shiftX_ = dx;
    shiftY_ = dy;
  }
  void present() override { ++presentCount_; }

  bool isDisplayOn() const { return displayOn_; }
  bool isFlipped() const { return flipped_; }
  int8_t shiftX() const { return shiftX_; }
  int8_t shiftY() const { return shiftY_; }
  uint32_t presentCount() const { return presentCount_; }
  uint32_t textDrawCount() const { return textDrawCount_; }
  const std::string& lastText() const { return lastText_; }

private:
  int16_t width_;
  int16_t height_;
  uint8_t brightness_;
  bool displayOn_;
  bool flipped_;
  int8_t shiftX_;
  int8_t shiftY_;
  uint32_t presentCount_;
  uint32_t textDrawCount_;
  std::string lastText_;
  std::vector<uint8_t> fb_;
};

// ============================================================================
// MockStorage — In-memory NVS + LittleFS custom image store
// ============================================================================
class MockStorage final : public IStorageService {
public:
  bool init() override {
    initialized_ = true;
    return true;
  }

  uint32_t getU32(const char* ns, const char* key, uint32_t defaultVal = 0) override {
    const auto it = u32Map_.find(makeKey(ns, key));
    return (it != u32Map_.end()) ? it->second : defaultVal;
  }

  bool putU32(const char* ns, const char* key, uint32_t val) override {
    u32Map_[makeKey(ns, key)] = val;
    return true;
  }

  int32_t getI32(const char* ns, const char* key, int32_t defaultVal = 0) override {
    const auto it = i32Map_.find(makeKey(ns, key));
    return (it != i32Map_.end()) ? it->second : defaultVal;
  }

  bool putI32(const char* ns, const char* key, int32_t val) override {
    i32Map_[makeKey(ns, key)] = val;
    return true;
  }

  size_t getString(const char* ns, const char* key, char* outBuf, size_t maxLen,
                   const char* defaultVal = "") override {
    if (!outBuf || maxLen == 0) return 0;
    const auto it = strMap_.find(makeKey(ns, key));
    const char* src = (it != strMap_.end()) ? it->second.c_str() : (defaultVal ? defaultVal : "");
    snprintf(outBuf, maxLen, "%s", src);
    return strlen(outBuf);
  }

  bool putString(const char* ns, const char* key, const char* val) override {
    strMap_[makeKey(ns, key)] = (val != nullptr) ? val : "";
    return true;
  }

  size_t getBlob(const char* ns, const char* key, void* outBuf, size_t maxLen) override {
    if (!outBuf || maxLen == 0) return 0;
    const auto it = blobMap_.find(makeKey(ns, key));
    if (it == blobMap_.end()) return 0;
    const size_t copyLen = (it->second.size() < maxLen) ? it->second.size() : maxLen;
    memcpy(outBuf, it->second.data(), copyLen);
    return copyLen;
  }

  bool putBlob(const char* ns, const char* key, const void* data, size_t len) override {
    if (!data && len > 0) return false;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    blobMap_[makeKey(ns, key)] = std::vector<uint8_t>(bytes, bytes + len);
    return true;
  }

  bool factoryReset() override {
    u32Map_.clear();
    i32Map_.clear();
    strMap_.clear();
    blobMap_.clear();
    images_.clear();
    return true;
  }

  uint8_t listCustomImages(CustomImageMeta* outList, uint8_t maxItems) override {
    uint8_t count = 0;
    for (const auto& kv : images_) {
      if (count >= maxItems) break;
      if (outList) {
        snprintf(outList[count].name, sizeof(outList[count].name), "%s", kv.first.c_str());
        outList[count].frames = kv.second.frames;
        outList[count].frameDelayMs = kv.second.frameDelayMs;
      }
      ++count;
    }
    return count;
  }

  bool saveCustomImage(const char* name, uint8_t frames, uint16_t frameDelayMs,
                       const uint8_t* rawFrames, size_t byteLen) override {
    if (!name || name[0] == '\0' || frames == 0 || !rawFrames) return false;
    if (byteLen < static_cast<size_t>(frames) * OLED_FB_BYTES) return false;
    if (images_.find(name) == images_.end() && images_.size() >= MAX_CUSTOM_IMAGES) return false;
    ImageEntry entry;
    entry.frames = frames;
    entry.frameDelayMs = frameDelayMs;
    entry.data.assign(rawFrames, rawFrames + static_cast<size_t>(frames) * OLED_FB_BYTES);
    images_[name] = entry;
    return true;
  }

  bool loadCustomImageFrame(const char* name, uint8_t frameIdx, uint8_t* out1024Bytes,
                            uint8_t* outTotalFrames = nullptr, uint16_t* outDelayMs = nullptr) override {
    if (!name || !out1024Bytes) return false;
    const auto it = images_.find(name);
    if (it == images_.end() || frameIdx >= it->second.frames) return false;
    memcpy(out1024Bytes, it->second.data.data() + static_cast<size_t>(frameIdx) * OLED_FB_BYTES, OLED_FB_BYTES);
    if (outTotalFrames) *outTotalFrames = it->second.frames;
    if (outDelayMs) *outDelayMs = it->second.frameDelayMs;
    return true;
  }

  bool deleteCustomImage(const char* name) override {
    if (!name) return false;
    return images_.erase(name) > 0;
  }

private:
  struct ImageEntry {
    uint8_t frames = 0;
    uint16_t frameDelayMs = 150;
    std::vector<uint8_t> data;
  };

  static std::string makeKey(const char* ns, const char* key) {
    return std::string(ns ? ns : "") + "::" + std::string(key ? key : "");
  }

  bool initialized_ = false;
  std::map<std::string, uint32_t> u32Map_;
  std::map<std::string, int32_t> i32Map_;
  std::map<std::string, std::string> strMap_;
  std::map<std::string, std::vector<uint8_t>> blobMap_;
  std::map<std::string, ImageEntry> images_;
};

// ============================================================================
// MockEventBus — Simple FIFO queue & subscriber dispatch
// ============================================================================
class MockEventBus final : public IEventBus {
public:
  bool publish(const Event& ev) override {
    queue_.push_back(ev);
    publishedHistory_.push_back(ev);
    return true;
  }

  bool subscribe(EventType type, EventHandlerFn fn, void* ctx) override {
    if (!fn) return false;
    subs_.push_back(Sub{type, fn, ctx});
    return true;
  }

  void dispatchPending(uint8_t maxPerTick = 16) override {
    uint8_t count = 0;
    while (!queue_.empty() && count < maxPerTick) {
      const Event ev = queue_.front();
      queue_.erase(queue_.begin());
      for (const auto& s : subs_) {
        if (s.type == EventType::NONE || s.type == ev.type) {
          s.fn(ev, s.ctx);
        }
      }
      ++count;
    }
  }

  const std::vector<Event>& publishedHistory() const { return publishedHistory_; }
  void clearHistory() { publishedHistory_.clear(); }

private:
  struct Sub {
    EventType type;
    EventHandlerFn fn;
    void* ctx;
  };

  std::vector<Event> queue_;
  std::vector<Event> publishedHistory_;
  std::vector<Sub> subs_;
};

// ============================================================================
// MockInputService — Controllable pad states & gesture helper
// ============================================================================
class MockInputService final : public IInputService {
public:
  explicit MockInputService(IEventBus* bus = nullptr) : bus_(bus) {}

  void init() override { initialized_ = true; }
  void update(uint32_t nowMs) override { lastUpdateMs_ = nowMs; }
  bool isLeftHeld() const override { return leftHeld_; }
  bool isRightHeld() const override { return rightHeld_; }
  bool isPocketLocked() const override { return pocketLocked_; }
  void setPocketLocked(bool locked) override { pocketLocked_ = locked; }
  void setSensitivity(uint8_t level1To5) override { sensitivity_ = level1To5; }
  uint8_t sensitivity() const override { return sensitivity_; }

  void setHeld(bool left, bool right) {
    leftHeld_ = left;
    rightHeld_ = right;
  }

  void injectGesture(InputGesture g, uint32_t nowMs) {
    if (!bus_) return;
    Event ev{};
    ev.type = EventType::INPUT_GESTURE;
    ev.timestampMs = nowMs;
    ev.data.input.gesture = g;
    ev.data.input.timestampMs = nowMs;
    ev.data.input.rawLeft = leftHeld_;
    ev.data.input.rawRight = rightHeld_;
    bus_->publish(ev);
  }

private:
  IEventBus* bus_;
  bool initialized_ = false;
  bool leftHeld_ = false;
  bool rightHeld_ = false;
  bool pocketLocked_ = false;
  uint8_t sensitivity_ = 3;
  uint32_t lastUpdateMs_ = 0;
};

// ============================================================================
// MockMotionService — Controllable IMU snapshot & motion gesture injector
// ============================================================================
class MockMotionService final : public IMotionService {
public:
  explicit MockMotionService(IEventBus* bus = nullptr) : bus_(bus) {
    snap_ = ImuSnapshot{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, false, true, true, 0x68};
  }

  bool init() override {
    initialized_ = true;
    poweredOff_ = false;
    return true;
  }

  void update(uint32_t nowMs) override { lastUpdateMs_ = nowMs; }
  ImuSnapshot getSnapshot() const override { return snap_; }
  bool calibrate() override {
    ++calibrateCount_;
    return true;
  }
  void setLowPowerMode(bool lowRate) override { lowPower_ = lowRate; }
  void prepareMotionWakeInterrupt() override { wakeArmed_ = true; }
  void powerOff() override { poweredOff_ = true; }
  void setSensitivity(uint8_t level1To5) override { sensitivity_ = level1To5; }
  uint8_t sensitivity() const override { return sensitivity_; }
  void resetDailySteps() override { snap_.stepCount = 0; }

  void setSnapshot(const ImuSnapshot& snap) { snap_ = snap; }
  bool isLowPower() const { return lowPower_; }
  bool isPoweredOff() const { return poweredOff_; }
  bool isWakeArmed() const { return wakeArmed_; }
  uint32_t calibrateCount() const { return calibrateCount_; }

  void injectGesture(MotionGesture g, float magnitude, uint32_t nowMs) {
    if (!bus_) return;
    Event ev{};
    ev.type = EventType::MOTION_GESTURE;
    ev.timestampMs = nowMs;
    ev.data.motion.gesture = g;
    ev.data.motion.magnitude = magnitude;
    ev.data.motion.timestampMs = nowMs;
    bus_->publish(ev);
  }

private:
  IEventBus* bus_;
  ImuSnapshot snap_{};
  bool initialized_ = false;
  bool lowPower_ = false;
  bool poweredOff_ = false;
  bool wakeArmed_ = false;
  uint8_t sensitivity_ = 3;
  uint32_t lastUpdateMs_ = 0;
  uint32_t calibrateCount_ = 0;
};

} // namespace host_stubs
