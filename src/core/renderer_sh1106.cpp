#include "renderer_sh1106.h"
#include <string.h>

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#endif

namespace {

// Built-in crisp 5x7 ASCII bitmap font (0x20 ' ' .. 0x7E '~'), 5 columns x 7 rows (LSB = top)
static const uint8_t kFont5x7[95][5] = {
  {0x00, 0x00, 0x00, 0x00, 0x00}, // ' ' 0x20
  {0x00, 0x00, 0x5F, 0x00, 0x00}, // '!'
  {0x00, 0x07, 0x00, 0x07, 0x00}, // '"'
  {0x14, 0x7F, 0x14, 0x7F, 0x14}, // '#'
  {0x24, 0x2A, 0x7F, 0x2A, 0x12}, // '$'
  {0x23, 0x13, 0x08, 0x64, 0x62}, // '%'
  {0x36, 0x49, 0x55, 0x22, 0x50}, // '&'
  {0x00, 0x05, 0x03, 0x00, 0x00}, // '''
  {0x00, 0x1C, 0x22, 0x41, 0x00}, // '('
  {0x00, 0x41, 0x22, 0x1C, 0x00}, // ')'
  {0x14, 0x08, 0x3E, 0x08, 0x14}, // '*'
  {0x08, 0x08, 0x3E, 0x08, 0x08}, // '+'
  {0x00, 0x50, 0x30, 0x00, 0x00}, // ','
  {0x08, 0x08, 0x08, 0x08, 0x08}, // '-'
  {0x00, 0x60, 0x60, 0x00, 0x00}, // '.'
  {0x20, 0x10, 0x08, 0x04, 0x02}, // '/'
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, // '0' 0x30
  {0x00, 0x42, 0x7F, 0x40, 0x00}, // '1'
  {0x42, 0x61, 0x51, 0x49, 0x46}, // '2'
  {0x21, 0x41, 0x45, 0x4B, 0x31}, // '3'
  {0x18, 0x14, 0x12, 0x7F, 0x10}, // '4'
  {0x27, 0x45, 0x45, 0x45, 0x39}, // '5'
  {0x3C, 0x4A, 0x49, 0x49, 0x30}, // '6'
  {0x01, 0x71, 0x09, 0x05, 0x03}, // '7'
  {0x36, 0x49, 0x49, 0x49, 0x36}, // '8'
  {0x06, 0x49, 0x49, 0x29, 0x1E}, // '9'
  {0x00, 0x36, 0x36, 0x00, 0x00}, // ':'
  {0x00, 0x56, 0x36, 0x00, 0x00}, // ';'
  {0x08, 0x14, 0x22, 0x41, 0x00}, // '<'
  {0x14, 0x14, 0x14, 0x14, 0x14}, // '='
  {0x00, 0x41, 0x22, 0x14, 0x08}, // '>'
  {0x02, 0x01, 0x51, 0x09, 0x06}, // '?'
  {0x32, 0x49, 0x79, 0x41, 0x3E}, // '@' 0x40
  {0x7E, 0x11, 0x11, 0x11, 0x7E}, // 'A'
  {0x7F, 0x49, 0x49, 0x49, 0x36}, // 'B'
  {0x3E, 0x41, 0x41, 0x41, 0x22}, // 'C'
  {0x7F, 0x41, 0x41, 0x22, 0x1C}, // 'D'
  {0x7F, 0x49, 0x49, 0x49, 0x41}, // 'E'
  {0x7F, 0x09, 0x09, 0x09, 0x01}, // 'F'
  {0x3E, 0x41, 0x49, 0x49, 0x7A}, // 'G'
  {0x7F, 0x08, 0x08, 0x08, 0x7F}, // 'H'
  {0x00, 0x41, 0x7F, 0x41, 0x00}, // 'I'
  {0x20, 0x40, 0x41, 0x3F, 0x01}, // 'J'
  {0x7F, 0x08, 0x14, 0x22, 0x41}, // 'K'
  {0x7F, 0x40, 0x40, 0x40, 0x40}, // 'L'
  {0x7F, 0x02, 0x0C, 0x02, 0x7F}, // 'M'
  {0x7F, 0x04, 0x08, 0x10, 0x7F}, // 'N'
  {0x3E, 0x41, 0x41, 0x41, 0x3E}, // 'O'
  {0x7F, 0x09, 0x09, 0x09, 0x06}, // 'P' 0x50
  {0x3E, 0x41, 0x51, 0x21, 0x5E}, // 'Q'
  {0x7F, 0x09, 0x19, 0x29, 0x46}, // 'R'
  {0x46, 0x49, 0x49, 0x49, 0x31}, // 'S'
  {0x01, 0x01, 0x7F, 0x01, 0x01}, // 'T'
  {0x3F, 0x40, 0x40, 0x40, 0x3F}, // 'U'
  {0x1F, 0x20, 0x40, 0x20, 0x1F}, // 'V'
  {0x3F, 0x40, 0x38, 0x40, 0x3F}, // 'W'
  {0x63, 0x14, 0x08, 0x14, 0x63}, // 'X'
  {0x07, 0x08, 0x70, 0x08, 0x07}, // 'Y'
  {0x61, 0x51, 0x49, 0x45, 0x43}, // 'Z'
  {0x00, 0x7F, 0x41, 0x41, 0x00}, // '['
  {0x02, 0x04, 0x08, 0x10, 0x20}, // '\'
  {0x00, 0x41, 0x41, 0x7F, 0x00}, // ']'
  {0x04, 0x02, 0x01, 0x02, 0x04}, // '^'
  {0x40, 0x40, 0x40, 0x40, 0x40}, // '_'
  {0x00, 0x01, 0x02, 0x04, 0x00}, // '`' 0x60
  {0x20, 0x54, 0x54, 0x54, 0x78}, // 'a'
  {0x7F, 0x48, 0x44, 0x44, 0x38}, // 'b'
  {0x38, 0x44, 0x44, 0x44, 0x20}, // 'c'
  {0x38, 0x44, 0x44, 0x48, 0x7F}, // 'd'
  {0x38, 0x54, 0x54, 0x54, 0x18}, // 'e'
  {0x08, 0x7E, 0x09, 0x01, 0x02}, // 'f'
  {0x0C, 0x52, 0x52, 0x52, 0x3E}, // 'g'
  {0x7F, 0x08, 0x04, 0x04, 0x78}, // 'h'
  {0x00, 0x44, 0x7D, 0x40, 0x00}, // 'i'
  {0x20, 0x40, 0x44, 0x3D, 0x00}, // 'j'
  {0x7F, 0x10, 0x28, 0x44, 0x00}, // 'k'
  {0x00, 0x41, 0x7F, 0x40, 0x00}, // 'l'
  {0x7C, 0x04, 0x18, 0x04, 0x78}, // 'm'
  {0x7C, 0x08, 0x04, 0x04, 0x78}, // 'n'
  {0x38, 0x44, 0x44, 0x44, 0x38}, // 'o'
  {0x7C, 0x14, 0x14, 0x14, 0x08}, // 'p' 0x70
  {0x08, 0x14, 0x14, 0x18, 0x7C}, // 'q'
  {0x7C, 0x08, 0x04, 0x04, 0x08}, // 'r'
  {0x48, 0x54, 0x54, 0x54, 0x20}, // 's'
  {0x04, 0x3F, 0x44, 0x40, 0x20}, // 't'
  {0x3C, 0x40, 0x40, 0x20, 0x7C}, // 'u'
  {0x1C, 0x20, 0x40, 0x20, 0x1C}, // 'v'
  {0x3C, 0x40, 0x30, 0x40, 0x3C}, // 'w'
  {0x44, 0x28, 0x10, 0x28, 0x44}, // 'x'
  {0x0C, 0x50, 0x50, 0x50, 0x3C}, // 'y'
  {0x44, 0x64, 0x54, 0x4C, 0x44}, // 'z'
  {0x00, 0x08, 0x36, 0x41, 0x00}, // '{'
  {0x00, 0x00, 0x7F, 0x00, 0x00}, // '|'
  {0x00, 0x41, 0x36, 0x08, 0x00}, // '}'
  {0x10, 0x08, 0x08, 0x10, 0x08}  // '~' 0x7E
};

static const uint8_t kGlyphDegree[5] = {0x06, 0x09, 0x09, 0x06, 0x00};

inline void swapI16(int16_t& a, int16_t& b) {
  int16_t t = a;
  a = b;
  b = t;
}

inline int16_t absI16(int16_t v) {
  return (v < 0) ? static_cast<int16_t>(-v) : v;
}

} // namespace

RendererSH1106::RendererSH1106(uint8_t i2cAddr)
    : i2cAddr_(i2cAddr),
      brightness_(0xCF),
      initialized_(false),
      displayOn_(false),
      flipped_(false),
      forceFullRefresh_(true),
      shiftX_(0),
      shiftY_(0),
      consecutiveWireErrors_(0),
      i2cFallbackActive_(false) {
  memset(fb_, 0, sizeof(fb_));
  memset(shadow_, 0xFF, sizeof(shadow_));
}

bool RendererSH1106::probeAddress(uint8_t addr) {
#ifdef ARDUINO
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
#else
  (void)addr;
  return true;
#endif
}

void RendererSH1106::handleWireResult(uint8_t err) {
#ifdef ARDUINO
  if (err == 0) {
    consecutiveWireErrors_ = 0;
    return;
  }
  if (consecutiveWireErrors_ < 255) {
    ++consecutiveWireErrors_;
  }
  if (!i2cFallbackActive_ && consecutiveWireErrors_ >= WIRE_ERR_FALLBACK_THRESHOLD) {
    i2cFallbackActive_ = true;
    Wire.setClock(I2C_FREQ_FALLBACK_HZ);
  }
#else
  (void)err;
#endif
}

bool RendererSH1106::sendCommand(uint8_t cmd) {
  return sendCommands(&cmd, 1);
}

bool RendererSH1106::sendCommands(const uint8_t* cmds, size_t len) {
#ifdef ARDUINO
  if (cmds == nullptr || len == 0) {
    return false;
  }
  Wire.beginTransmission(i2cAddr_);
  Wire.write(static_cast<uint8_t>(0x00)); // Control byte: Co=0, D/C#=0 (command stream)
  Wire.write(cmds, len);
  const uint8_t err = Wire.endTransmission();
  handleWireResult(err);
  return err == 0;
#else
  (void)cmds;
  (void)len;
  return true;
#endif
}

bool RendererSH1106::sendPageSpan(uint8_t page, uint8_t startCol, uint8_t endCol) {
#ifdef ARDUINO
  if (page >= NUM_PAGES || startCol > endCol || endCol >= DISPLAY_W) {
    return false;
  }
  const uint8_t shCol = static_cast<uint8_t>(startCol + OLED_COL_OFFSET);
  const uint8_t addrCmds[3] = {
    static_cast<uint8_t>(0xB0U | (page & 0x07U)),
    static_cast<uint8_t>(0x00U | (shCol & 0x0FU)),
    static_cast<uint8_t>(0x10U | ((shCol >> 4) & 0x0FU))
  };
  if (!sendCommands(addrCmds, sizeof(addrCmds))) {
    return false;
  }

  const uint8_t* pagePtr = &fb_[static_cast<size_t>(page) * DISPLAY_W];
  uint16_t col = startCol;
  while (col <= endCol) {
    uint16_t remaining = static_cast<uint16_t>(endCol - col + 1U);
    uint8_t chunk = (remaining > I2C_DATA_CHUNK_BYTES) ? I2C_DATA_CHUNK_BYTES : static_cast<uint8_t>(remaining);
    Wire.beginTransmission(i2cAddr_);
    Wire.write(static_cast<uint8_t>(0x40)); // Control byte: Co=0, D/C#=1 (GDDRAM data)
    Wire.write(&pagePtr[col], chunk);
    const uint8_t err = Wire.endTransmission();
    handleWireResult(err);
    if (err != 0) {
      return false;
    }
    col = static_cast<uint16_t>(col + chunk);
  }
  return true;
#else
  (void)page;
  (void)startCol;
  (void)endCol;
  return true;
#endif
}

bool RendererSH1106::init() {
#ifdef ARDUINO
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(I2C_FREQ_HZ);
  i2cFallbackActive_ = false;
  consecutiveWireErrors_ = 0;

  if (!probeAddress(i2cAddr_)) {
    const uint8_t altAddr = (i2cAddr_ == OLED_I2C_ADDR) ? OLED_I2C_ADDR_ALT : OLED_I2C_ADDR;
    if (probeAddress(altAddr)) {
      i2cAddr_ = altAddr;
    } else {
      // Try fallback I2C speed before giving up on OLED probe.
      i2cFallbackActive_ = true;
      Wire.setClock(I2C_FREQ_FALLBACK_HZ);
      if (probeAddress(OLED_I2C_ADDR)) {
        i2cAddr_ = OLED_I2C_ADDR;
      } else if (probeAddress(OLED_I2C_ADDR_ALT)) {
        i2cAddr_ = OLED_I2C_ADDR_ALT;
      } else {
        initialized_ = false;
        return false;
      }
    }
  }
#endif

  // SH1106 datasheet initialization sequence (128x64, internal DC-DC enabled)
  static const uint8_t kInitSeq[] = {
    0xAE,       // Display OFF
    0xD5, 0x80, // Display clock divide ratio / oscillator frequency
    0xA8, 0x3F, // Multiplex ratio = 64
    0xD3, 0x00, // Display offset = 0
    0x40,       // Display start line = 0
    0xAD, 0x8B, // DC-DC Control Mode Set: internal DC-DC ON
    0xA1,       // Segment re-map (normal orientation)
    0xC8,       // COM output scan direction (remapped)
    0xDA, 0x12, // COM pins hardware configuration
    0x81, 0xCF, // Contrast control
    0xD9, 0x22, // Pre-charge period
    0xDB, 0x35, // VCOMH deselect level
    0xA4,       // Entire display ON (resume from RAM)
    0xA6,       // Normal (non-inverted) display
    0xAF        // Display ON
  };

  if (!sendCommands(kInitSeq, sizeof(kInitSeq))) {
    initialized_ = false;
    return false;
  }

  brightness_ = 0xCF;
  displayOn_ = true;
  flipped_ = false;
  initialized_ = true;
  forceFullRefresh_ = true;
  clear(Color::OFF);
  present();
  return true;
}

void RendererSH1106::clear(Color c) {
  if (c == Color::OFF) {
    memset(fb_, 0x00, sizeof(fb_));
  } else if (c == Color::ON) {
    memset(fb_, 0xFF, sizeof(fb_));
  } else {
    for (size_t i = 0; i < OLED_FB_BYTES; ++i) {
      fb_[i] ^= 0xFFU;
    }
  }
}

void RendererSH1106::drawPixel(int16_t x, int16_t y, Color c) {
  const int16_t sx = static_cast<int16_t>(x + shiftX_);
  const int16_t sy = static_cast<int16_t>(y + shiftY_);
  if (sx < 0 || sx >= DISPLAY_W || sy < 0 || sy >= DISPLAY_H) {
    return;
  }
  const size_t idx = static_cast<size_t>((sy >> 3) * DISPLAY_W + sx);
  const uint8_t mask = static_cast<uint8_t>(1U << (sy & 7));
  if (c == Color::ON) {
    fb_[idx] |= mask;
  } else if (c == Color::OFF) {
    fb_[idx] &= static_cast<uint8_t>(~mask);
  } else {
    fb_[idx] ^= mask;
  }
}

void RendererSH1106::drawFastHLine(int16_t x, int16_t y, int16_t w, Color c) {
  if (w <= 0) {
    return;
  }
  for (int16_t i = 0; i < w; ++i) {
    drawPixel(static_cast<int16_t>(x + i), y, c);
  }
}

void RendererSH1106::drawFastVLine(int16_t x, int16_t y, int16_t h, Color c) {
  if (h <= 0) {
    return;
  }
  for (int16_t i = 0; i < h; ++i) {
    drawPixel(x, static_cast<int16_t>(y + i), c);
  }
}

void RendererSH1106::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, Color c) {
  if (y0 == y1) {
    if (x0 > x1) {
      swapI16(x0, x1);
    }
    drawFastHLine(x0, y0, static_cast<int16_t>(x1 - x0 + 1), c);
    return;
  }
  if (x0 == x1) {
    if (y0 > y1) {
      swapI16(y0, y1);
    }
    drawFastVLine(x0, y0, static_cast<int16_t>(y1 - y0 + 1), c);
    return;
  }

  // Standard integer Bresenham line algorithm
  const bool steep = absI16(static_cast<int16_t>(y1 - y0)) > absI16(static_cast<int16_t>(x1 - x0));
  if (steep) {
    swapI16(x0, y0);
    swapI16(x1, y1);
  }
  if (x0 > x1) {
    swapI16(x0, x1);
    swapI16(y0, y1);
  }

  const int16_t dx = static_cast<int16_t>(x1 - x0);
  const int16_t dy = absI16(static_cast<int16_t>(y1 - y0));
  int16_t err = static_cast<int16_t>(dx / 2);
  const int16_t ystep = (y0 < y1) ? 1 : -1;

  for (; x0 <= x1; ++x0) {
    if (steep) {
      drawPixel(y0, x0, c);
    } else {
      drawPixel(x0, y0, c);
    }
    err = static_cast<int16_t>(err - dy);
    if (err < 0) {
      y0 = static_cast<int16_t>(y0 + ystep);
      err = static_cast<int16_t>(err + dx);
    }
  }
}

void RendererSH1106::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c) {
  if (w <= 0 || h <= 0) {
    return;
  }
  drawFastHLine(x, y, w, c);
  if (h > 1) {
    drawFastHLine(x, static_cast<int16_t>(y + h - 1), w, c);
  }
  if (h > 2) {
    drawFastVLine(x, static_cast<int16_t>(y + 1), static_cast<int16_t>(h - 2), c);
    if (w > 1) {
      drawFastVLine(static_cast<int16_t>(x + w - 1), static_cast<int16_t>(y + 1), static_cast<int16_t>(h - 2), c);
    }
  }
}

void RendererSH1106::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, Color c) {
  if (w <= 0 || h <= 0) {
    return;
  }
  for (int16_t row = 0; row < h; ++row) {
    drawFastHLine(x, static_cast<int16_t>(y + row), w, c);
  }
}

void RendererSH1106::drawCircleHelper(int16_t x0, int16_t y0, int16_t r, uint8_t cornerMask, Color c) {
  if (r <= 0) {
    return;
  }
  int16_t f = static_cast<int16_t>(1 - r);
  int16_t ddFx = 1;
  int16_t ddFy = static_cast<int16_t>(-2 * r);
  int16_t x = 0;
  int16_t y = r;

  while (x < y) {
    if (f >= 0) {
      --y;
      ddFy = static_cast<int16_t>(ddFy + 2);
      f = static_cast<int16_t>(f + ddFy);
    }
    ++x;
    ddFx = static_cast<int16_t>(ddFx + 2);
    f = static_cast<int16_t>(f + ddFx);

    if (cornerMask & 0x04U) {
      drawPixel(static_cast<int16_t>(x0 + x), static_cast<int16_t>(y0 + y), c);
      drawPixel(static_cast<int16_t>(x0 + y), static_cast<int16_t>(y0 + x), c);
    }
    if (cornerMask & 0x02U) {
      drawPixel(static_cast<int16_t>(x0 + x), static_cast<int16_t>(y0 - y), c);
      drawPixel(static_cast<int16_t>(x0 + y), static_cast<int16_t>(y0 - x), c);
    }
    if (cornerMask & 0x08U) {
      drawPixel(static_cast<int16_t>(x0 - y), static_cast<int16_t>(y0 + x), c);
      drawPixel(static_cast<int16_t>(x0 - x), static_cast<int16_t>(y0 + y), c);
    }
    if (cornerMask & 0x01U) {
      drawPixel(static_cast<int16_t>(x0 - y), static_cast<int16_t>(y0 - x), c);
      drawPixel(static_cast<int16_t>(x0 - x), static_cast<int16_t>(y0 - y), c);
    }
  }
}

void RendererSH1106::fillCircleHelper(int16_t x0, int16_t y0, int16_t r, uint8_t cornerMask, int16_t delta, Color c) {
  if (r <= 0) {
    return;
  }
  int16_t f = static_cast<int16_t>(1 - r);
  int16_t ddFx = 1;
  int16_t ddFy = static_cast<int16_t>(-2 * r);
  int16_t x = 0;
  int16_t y = r;
  int16_t px = x;
  int16_t py = y;

  delta = static_cast<int16_t>(delta + 1);

  while (x < y) {
    if (f >= 0) {
      --y;
      ddFy = static_cast<int16_t>(ddFy + 2);
      f = static_cast<int16_t>(f + ddFy);
    }
    ++x;
    ddFx = static_cast<int16_t>(ddFx + 2);
    f = static_cast<int16_t>(f + ddFx);

    if (x < (y + 1)) {
      if (cornerMask & 0x01U) {
        drawFastVLine(static_cast<int16_t>(x0 + x), static_cast<int16_t>(y0 - y), static_cast<int16_t>(2 * y + delta), c);
      }
      if (cornerMask & 0x02U) {
        drawFastVLine(static_cast<int16_t>(x0 - x), static_cast<int16_t>(y0 - y), static_cast<int16_t>(2 * y + delta), c);
      }
    }
    if (y != py) {
      if (cornerMask & 0x01U) {
        drawFastVLine(static_cast<int16_t>(x0 + py), static_cast<int16_t>(y0 - px), static_cast<int16_t>(2 * px + delta), c);
      }
      if (cornerMask & 0x02U) {
        drawFastVLine(static_cast<int16_t>(x0 - py), static_cast<int16_t>(y0 - px), static_cast<int16_t>(2 * px + delta), c);
      }
      py = y;
    }
    px = x;
  }
}

void RendererSH1106::drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c) {
  if (w <= 0 || h <= 0) {
    return;
  }
  const int16_t maxR = static_cast<int16_t>(((w < h) ? w : h) / 2);
  if (r < 0) {
    r = 0;
  } else if (r > maxR) {
    r = maxR;
  }
  if (r == 0) {
    drawRect(x, y, w, h, c);
    return;
  }
  drawFastHLine(static_cast<int16_t>(x + r), y, static_cast<int16_t>(w - 2 * r), c);
  drawFastHLine(static_cast<int16_t>(x + r), static_cast<int16_t>(y + h - 1), static_cast<int16_t>(w - 2 * r), c);
  drawFastVLine(x, static_cast<int16_t>(y + r), static_cast<int16_t>(h - 2 * r), c);
  drawFastVLine(static_cast<int16_t>(x + w - 1), static_cast<int16_t>(y + r), static_cast<int16_t>(h - 2 * r), c);

  drawCircleHelper(static_cast<int16_t>(x + r), static_cast<int16_t>(y + r), r, 0x01U, c);
  drawCircleHelper(static_cast<int16_t>(x + w - r - 1), static_cast<int16_t>(y + r), r, 0x02U, c);
  drawCircleHelper(static_cast<int16_t>(x + w - r - 1), static_cast<int16_t>(y + h - r - 1), r, 0x04U, c);
  drawCircleHelper(static_cast<int16_t>(x + r), static_cast<int16_t>(y + h - r - 1), r, 0x08U, c);
}

void RendererSH1106::fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, Color c) {
  if (w <= 0 || h <= 0) {
    return;
  }
  const int16_t maxR = static_cast<int16_t>(((w < h) ? w : h) / 2);
  if (r < 0) {
    r = 0;
  } else if (r > maxR) {
    r = maxR;
  }
  if (r == 0) {
    fillRect(x, y, w, h, c);
    return;
  }
  fillRect(static_cast<int16_t>(x + r), y, static_cast<int16_t>(w - 2 * r), h, c);
  fillCircleHelper(static_cast<int16_t>(x + w - r - 1), static_cast<int16_t>(y + r), r, 0x01U, static_cast<int16_t>(h - 2 * r - 1), c);
  fillCircleHelper(static_cast<int16_t>(x + r), static_cast<int16_t>(y + r), r, 0x02U, static_cast<int16_t>(h - 2 * r - 1), c);
}

void RendererSH1106::drawCircle(int16_t x0, int16_t y0, int16_t r, Color c) {
  if (r < 0) {
    return;
  }
  if (r == 0) {
    drawPixel(x0, y0, c);
    return;
  }
  int16_t f = static_cast<int16_t>(1 - r);
  int16_t ddFx = 1;
  int16_t ddFy = static_cast<int16_t>(-2 * r);
  int16_t x = 0;
  int16_t y = r;

  drawPixel(x0, static_cast<int16_t>(y0 + r), c);
  drawPixel(x0, static_cast<int16_t>(y0 - r), c);
  drawPixel(static_cast<int16_t>(x0 + r), y0, c);
  drawPixel(static_cast<int16_t>(x0 - r), y0, c);

  while (x < y) {
    if (f >= 0) {
      --y;
      ddFy = static_cast<int16_t>(ddFy + 2);
      f = static_cast<int16_t>(f + ddFy);
    }
    ++x;
    ddFx = static_cast<int16_t>(ddFx + 2);
    f = static_cast<int16_t>(f + ddFx);

    drawPixel(static_cast<int16_t>(x0 + x), static_cast<int16_t>(y0 + y), c);
    drawPixel(static_cast<int16_t>(x0 - x), static_cast<int16_t>(y0 + y), c);
    drawPixel(static_cast<int16_t>(x0 + x), static_cast<int16_t>(y0 - y), c);
    drawPixel(static_cast<int16_t>(x0 - x), static_cast<int16_t>(y0 - y), c);
    if (x != y) {
      drawPixel(static_cast<int16_t>(x0 + y), static_cast<int16_t>(y0 + x), c);
      drawPixel(static_cast<int16_t>(x0 - y), static_cast<int16_t>(y0 + x), c);
      drawPixel(static_cast<int16_t>(x0 + y), static_cast<int16_t>(y0 - x), c);
      drawPixel(static_cast<int16_t>(x0 - y), static_cast<int16_t>(y0 - x), c);
    }
  }
}

void RendererSH1106::fillCircle(int16_t x0, int16_t y0, int16_t r, Color c) {
  if (r < 0) {
    return;
  }
  drawFastVLine(x0, static_cast<int16_t>(y0 - r), static_cast<int16_t>(2 * r + 1), c);
  fillCircleHelper(x0, y0, r, 0x03U, 0, c);
}

void RendererSH1106::drawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c) {
  drawLine(x0, y0, x1, y1, c);
  drawLine(x1, y1, x2, y2, c);
  drawLine(x2, y2, x0, y0, c);
}

void RendererSH1106::fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, Color c) {
  // Sort vertices by ascending Y (y0 <= y1 <= y2)
  if (y0 > y1) {
    swapI16(y0, y1);
    swapI16(x0, x1);
  }
  if (y1 > y2) {
    swapI16(y2, y1);
    swapI16(x2, x1);
  }
  if (y0 > y1) {
    swapI16(y0, y1);
    swapI16(x0, x1);
  }

  if (y0 == y2) {
    int16_t a = x0;
    int16_t b = x0;
    if (x1 < a) a = x1;
    else if (x1 > b) b = x1;
    if (x2 < a) a = x2;
    else if (x2 > b) b = x2;
    drawFastHLine(a, y0, static_cast<int16_t>(b - a + 1), c);
    return;
  }

  const int32_t dx01 = x1 - x0;
  const int32_t dy01 = y1 - y0;
  const int32_t dx02 = x2 - x0;
  const int32_t dy02 = y2 - y0;
  const int32_t dx12 = x2 - x1;
  const int32_t dy12 = y2 - y1;
  int32_t sa = 0;
  int32_t sb = 0;

  const int16_t last = (y1 == y2) ? y1 : static_cast<int16_t>(y1 - 1);
  int16_t y = y0;

  for (; y <= last; ++y) {
    int16_t a = static_cast<int16_t>(x0 + (dy01 != 0 ? (sa / dy01) : 0));
    int16_t b = static_cast<int16_t>(x0 + (sb / dy02));
    sa += dx01;
    sb += dx02;
    if (a > b) {
      swapI16(a, b);
    }
    drawFastHLine(a, y, static_cast<int16_t>(b - a + 1), c);
  }

  sa = dx12 * (y - y1);
  sb = dx02 * (y - y0);
  for (; y <= y2; ++y) {
    int16_t a = static_cast<int16_t>(x1 + (dy12 != 0 ? (sa / dy12) : 0));
    int16_t b = static_cast<int16_t>(x0 + (sb / dy02));
    sa += dx12;
    sb += dx02;
    if (a > b) {
      swapI16(a, b);
    }
    drawFastHLine(a, y, static_cast<int16_t>(b - a + 1), c);
  }
}

void RendererSH1106::drawBitmap1bpp(int16_t x, int16_t y, const uint8_t* bmp, int16_t w, int16_t h, Color c) {
  if (bmp == nullptr || w <= 0 || h <= 0) {
    return;
  }
  const int16_t byteWidth = static_cast<int16_t>((w + 7) / 8);
  for (int16_t j = 0; j < h; ++j) {
    const uint8_t* rowPtr = &bmp[static_cast<size_t>(j) * static_cast<size_t>(byteWidth)];
    for (int16_t i = 0; i < w; ++i) {
      const uint8_t byteVal = rowPtr[i >> 3];
      if (byteVal & static_cast<uint8_t>(0x80U >> (i & 7))) {
        drawPixel(static_cast<int16_t>(x + i), static_cast<int16_t>(y + j), c);
      }
    }
  }
}

void RendererSH1106::drawChar5x7(int16_t x, int16_t y, uint8_t ch, uint8_t scale, Color c) {
  if (scale == 0) {
    scale = 1;
  }
  const uint8_t* glyph = nullptr;
  if (ch >= 0x20U && ch <= 0x7EU) {
    glyph = kFont5x7[ch - 0x20U];
  } else if (ch == 0xB0U || ch == 0xF8U) {
    glyph = kGlyphDegree;
  } else {
    glyph = kFont5x7['?' - 0x20U];
  }

  for (int8_t col = 0; col < 5; ++col) {
    uint8_t colBits = glyph[col];
    for (int8_t row = 0; row < 7; ++row) {
      if (colBits & 0x01U) {
        if (scale == 1) {
          drawPixel(static_cast<int16_t>(x + col), static_cast<int16_t>(y + row), c);
        } else {
          fillRect(static_cast<int16_t>(x + col * scale),
                   static_cast<int16_t>(y + row * scale),
                   scale, scale, c);
        }
      }
      colBits >>= 1;
    }
  }
}

void RendererSH1106::drawText(int16_t x, int16_t y, const char* text, uint8_t scale, Color c) {
  if (text == nullptr) {
    return;
  }
  if (scale == 0) {
    scale = 1;
  }
  const int16_t startX = x;
  int16_t curX = x;
  int16_t curY = y;
  const int16_t advX = static_cast<int16_t>(6 * scale);
  const int16_t advY = static_cast<int16_t>(8 * scale);

  while (*text != '\0') {
    const uint8_t ch = static_cast<uint8_t>(*text++);
    if (ch == '\r') {
      continue;
    }
    if (ch == '\n') {
      curX = startX;
      curY = static_cast<int16_t>(curY + advY);
      continue;
    }
    // Skip UTF-8 lead byte 0xC2 before 0xB0 (degree symbol)
    if (ch == 0xC2U && static_cast<uint8_t>(*text) == 0xB0U) {
      continue;
    }
    drawChar5x7(curX, curY, ch, scale, c);
    curX = static_cast<int16_t>(curX + advX);
  }
}

void RendererSH1106::drawTextCentered(int16_t y, const char* text, uint8_t scale, Color c) {
  if (text == nullptr) {
    return;
  }
  if (scale == 0) {
    scale = 1;
  }
  // Support single or multi-line centered text.
  const int16_t advY = static_cast<int16_t>(8 * scale);
  int16_t curY = y;
  const char* p = text;

  while (*p != '\0') {
    const char* lineStart = p;
    size_t glyphCount = 0;
    while (*p != '\0' && *p != '\n') {
      const uint8_t ch = static_cast<uint8_t>(*p);
      if (ch != '\r' && !(ch == 0xC2U && static_cast<uint8_t>(p[1]) == 0xB0U)) {
        ++glyphCount;
      }
      ++p;
    }

    const int16_t lineW = (glyphCount > 0)
        ? static_cast<int16_t>(glyphCount * 6U * scale - scale)
        : 0;
    int16_t curX = static_cast<int16_t>((width() - lineW) / 2);

    for (const char* q = lineStart; q < p; ++q) {
      const uint8_t ch = static_cast<uint8_t>(*q);
      if (ch == '\r') {
        continue;
      }
      if (ch == 0xC2U && (q + 1) < p && static_cast<uint8_t>(q[1]) == 0xB0U) {
        continue;
      }
      drawChar5x7(curX, curY, ch, scale, c);
      curX = static_cast<int16_t>(curX + 6 * scale);
    }

    if (*p == '\n') {
      ++p;
      curY = static_cast<int16_t>(curY + advY);
    }
  }
}

void RendererSH1106::setBrightness(uint8_t level0To255) {
  if (initialized_ && brightness_ == level0To255) {
    return;
  }
  brightness_ = level0To255;
  if (initialized_) {
    const uint8_t cmds[2] = {0x81, brightness_};
    sendCommands(cmds, sizeof(cmds));
  }
}

void RendererSH1106::setDisplayPower(bool on) {
  if (initialized_ && displayOn_ == on) {
    return;
  }
  displayOn_ = on;
  if (initialized_) {
    sendCommand(on ? 0xAF : 0xAE);
    if (on) {
      forceFullRefresh_ = true;
    }
  }
}

void RendererSH1106::setFlipped(bool upsideDown) {
  if (initialized_ && flipped_ == upsideDown) {
    return;
  }
  flipped_ = upsideDown;
  if (initialized_) {
    const uint8_t cmds[2] = {
      static_cast<uint8_t>(flipped_ ? 0xA0 : 0xA1),
      static_cast<uint8_t>(flipped_ ? 0xC0 : 0xC8)
    };
    sendCommands(cmds, sizeof(cmds));
    forceFullRefresh_ = true;
  }
}

void RendererSH1106::applyBurnInShift(int8_t dx, int8_t dy) {
  if (dx < -2) dx = -2;
  if (dx > 2) dx = 2;
  if (dy < -2) dy = -2;
  if (dy > 2) dy = 2;
  if (shiftX_ != dx || shiftY_ != dy) {
    shiftX_ = dx;
    shiftY_ = dy;
    forceFullRefresh_ = true;
  }
}

void RendererSH1106::present() {
  if (!initialized_ || !displayOn_) {
    return;
  }

  for (uint8_t page = 0; page < NUM_PAGES; ++page) {
    const size_t offset = static_cast<size_t>(page) * DISPLAY_W;
    uint8_t minCol = DISPLAY_W;
    uint8_t maxCol = 0;

    if (forceFullRefresh_) {
      minCol = 0;
      maxCol = DISPLAY_W - 1;
    } else {
      for (uint8_t col = 0; col < DISPLAY_W; ++col) {
        if (fb_[offset + col] != shadow_[offset + col]) {
          if (minCol == DISPLAY_W) {
            minCol = col;
          }
          maxCol = col;
        }
      }
    }

    if (minCol <= maxCol) {
      if (sendPageSpan(page, minCol, maxCol)) {
        memcpy(&shadow_[offset + minCol], &fb_[offset + minCol], static_cast<size_t>(maxCol - minCol + 1U));
      }
    }
  }
  forceFullRefresh_ = false;
}
