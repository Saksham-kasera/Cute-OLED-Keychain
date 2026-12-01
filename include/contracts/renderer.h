#pragma once
#include <stdint.h>
#include "config.h"
#include "types.h"

enum class Color : uint8_t {
  OFF = 0,
  ON  = 1,
  XOR = 2
};

class IRenderer {
public:
  virtual ~IRenderer() = default;
  virtual bool init() = 0;
  virtual int16_t width() const = 0;   // Returns DISPLAY_W (never hardcode in scenes)
  virtual int16_t height() const = 0;  // Returns DISPLAY_H
  virtual void clear(Color c = Color::OFF) = 0;
  virtual void drawPixel(int16_t x, int16_t y, Color c = Color::ON) = 0;
  virtual void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color c = Color::ON) = 0;
  virtual void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) = 0;
  virtual void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c = Color::ON) = 0;
  virtual void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) = 0;
  virtual void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c = Color::ON) = 0;
  virtual void drawCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) = 0;
  virtual void fillCircle(int16_t x, int16_t y, int16_t r, Color c = Color::ON) = 0;
  virtual void drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c = Color::ON) = 0;
  virtual void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c = Color::ON) = 0;
  virtual void drawBitmap1bpp(int16_t x, int16_t y, const uint8_t* bmp, int16_t w, int16_t h, Color c = Color::ON) = 0;
  virtual void drawText(int16_t x, int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) = 0;
  virtual void drawTextCentered(int16_t y, const char* text, uint8_t scale = 1, Color c = Color::ON) = 0;
  virtual void setBrightness(uint8_t level0To255) = 0;
  virtual uint8_t brightness() const = 0;
  virtual void setDisplayPower(bool on) = 0;
  virtual void setFlipped(bool upsideDown) = 0;
  virtual void applyBurnInShift(int8_t dx, int8_t dy) = 0;
  virtual void present() = 0;          // Dirty-page I2C flush
};
