#pragma once

#include <stdint.h>
#include "contracts/config.h"
#include "contracts/renderer.h"

class RendererSH1106 final : public IRenderer {
public:
  explicit RendererSH1106(uint8_t i2cAddr = OLED_I2C_ADDR);

  bool init() override;
  int16_t width() const override { return DISPLAY_W; }
  int16_t height() const override { return DISPLAY_H; }

  void clear(Color c = Color::OFF) override;
  void drawPixel(int16_t x, int16_t y, Color c = Color::ON) override;
  void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color c = Color::ON) override;
  void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) override;
  void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) override;
  void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) override;
  void drawCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) override;
  void fillCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) override;
  void drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c = Color::ON) override;
  void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c = Color::ON) override;
  // Row-major MSB-first 1-bpp bitmap ((w + 7) / 8 bytes per row, matching Adafruit GFX & Web Dashboard)
  void drawBitmap1bpp(int16_t x, int16_t y, const uint8_t* bmp, int16_t w, int16_t h, Color c = Color::ON) override;
  void drawText(int16_t x, int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) override;
  void drawTextCentered(int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) override;

  void setBrightness(uint8_t level0To255) override;
  uint8_t brightness() const override { return brightness_; }
  void setDisplayPower(bool on) override;
  void setFlipped(bool upsideDown) override;
  void applyBurnInShift(int8_t dx, int8_t dy) override;
  void present() override;

  // Diagnostics / host-test inspection helpers
  bool isInitialized() const { return initialized_; }
  bool isI2cFallbackActive() const { return i2cFallbackActive_; }
  uint8_t detectedAddress() const { return i2cAddr_; }
  const uint8_t* framebuffer() const { return fb_; }

private:
  static constexpr uint8_t NUM_PAGES = DISPLAY_H / 8;
  static constexpr uint8_t WIRE_ERR_FALLBACK_THRESHOLD = 5;
  static constexpr uint8_t I2C_DATA_CHUNK_BYTES = 32;

  bool probeAddress(uint8_t addr);
  bool sendCommand(uint8_t cmd);
  bool sendCommands(const uint8_t* cmds, size_t len);
  bool sendPageSpan(uint8_t page, uint8_t startCol, uint8_t endCol);
  void handleWireResult(uint8_t err);

  void drawFastHLine(int16_t x, int16_t y, int16_t w, Color c);
  void drawFastVLine(int16_t x, int16_t y, int16_t h, Color c);
  void drawCircleHelper(int16_t x0, int16_t y0, int16_t r, uint8_t cornerMask, Color c);
  void fillCircleHelper(int16_t x0, int16_t y0, int16_t r, uint8_t cornerMask, int16_t delta, Color c);
  void drawChar5x7(int16_t x, int16_t y, uint8_t ch, uint8_t scale, Color c);

  uint8_t fb_[OLED_FB_BYTES];
  uint8_t shadow_[OLED_FB_BYTES];
  uint8_t i2cAddr_;
  uint8_t brightness_;
  bool initialized_;
  bool displayOn_;
  bool flipped_;
  bool forceFullRefresh_;
  int8_t shiftX_;
  int8_t shiftY_;
  uint8_t consecutiveWireErrors_;
  bool i2cFallbackActive_;
};
