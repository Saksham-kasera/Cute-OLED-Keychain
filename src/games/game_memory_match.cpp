#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kGameId     = 14;
constexpr uint8_t kGridCols   = 4;
constexpr uint8_t kGridRows   = 3;
constexpr uint8_t kTotalCards = kGridCols * kGridRows;  // 12 cards (6 pairs)
constexpr uint8_t kNumPairs   = 6;

enum CardState : uint8_t {
  CARD_DOWN    = 0,
  CARD_UP      = 1,
  CARD_MATCHED = 2
};

// 6 cute 8x8 1-bpp MSB-first icon bitmaps stored in Flash (zero RAM)
// 0: Heart
static const uint8_t kBmpHeart[8] = {
  0b00000000,
  0b01100110,
  0b11111111,
  0b11111111,
  0b01111110,
  0b00111100,
  0b00011000,
  0b00000000
};
// 1: Star
static const uint8_t kBmpStar[8] = {
  0b00011000,
  0b00011000,
  0b11111111,
  0b01111110,
  0b00111100,
  0b01100110,
  0b11000011,
  0b00000000
};
// 2: Paw
static const uint8_t kBmpPaw[8] = {
  0b01100110,
  0b01100110,
  0b10000001,
  0b10011001,
  0b00111100,
  0b01111110,
  0b01111110,
  0b00100100
};
// 3: Fish
static const uint8_t kBmpFish[8] = {
  0b00000000,
  0b00011100,
  0b10111110,
  0b11111011,
  0b10111110,
  0b00011100,
  0b00000000,
  0b00000000
};
// 4: Crown
static const uint8_t kBmpCrown[8] = {
  0b00000000,
  0b10011001,
  0b10111101,
  0b11111111,
  0b11111111,
  0b11111111,
  0b01111110,
  0b00000000
};
// 5: Bolt
static const uint8_t kBmpBolt[8] = {
  0b00011100,
  0b00111000,
  0b01110000,
  0b11111110,
  0b00011100,
  0b00111000,
  0b01100000,
  0b00000000
};

static const uint8_t* const kPairIcons[kNumPairs] = {
  kBmpHeart, kBmpStar, kBmpPaw, kBmpFish, kBmpCrown, kBmpBolt
};

static inline void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) ctx.audio->play(fx);
}

static void drawTinyHudPet(IRenderer& r, int16_t cx, int16_t cy, int8_t mood) {
  // Tiny 9px-wide pet emblem in HUD bar
  r.drawPixel(cx - 3, cy - 3, Color::ON);
  r.drawPixel(cx + 3, cy - 3, Color::ON);
  r.drawRect(cx - 4, cy - 2, 9, 7, Color::ON);
  if (mood > 0) {
    // Happy ^ ^
    r.drawPixel(cx - 2, cy, Color::ON);
    r.drawPixel(cx + 2, cy, Color::ON);
    r.drawLine(cx - 1, cy + 2, cx + 1, cy + 2, Color::ON);
  } else if (mood < 0) {
    // Oops o_o
    r.drawPixel(cx - 2, cy, Color::ON);
    r.drawPixel(cx + 2, cy, Color::ON);
    r.drawPixel(cx, cy + 2, Color::ON);
  } else {
    // Neutral
    r.drawPixel(cx - 2, cy + 1, Color::ON);
    r.drawPixel(cx + 2, cy + 1, Color::ON);
  }
}

class MemoryMatchGame final : public IGame {
public:
  uint8_t gameId() const override { return kGameId; }
  const char* name() const override { return "Memory Match"; }
  uint8_t controlSchemes() const override { return CTRL_TOUCH_2BTN; }
  const char* controlHint() const override { return "L/R:Move Chord:Flip"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    (void)twoPlayerMode;
    rngState_ = esp_random() ^ millis() ^ 0xCAFE5EEDUL;
    if (rngState_ == 0) rngState_ = 0x11223344UL;

    prevBest_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g14", 0) : 0;

    // Populate 6 pairs & Fisher-Yates shuffle
    for (uint8_t i = 0; i < kTotalCards; ++i) {
      cards_[i] = i / 2;
      cardState_[i] = CARD_DOWN;
    }
    for (uint8_t i = kTotalCards - 1; i > 0; --i) {
      const uint8_t j = (uint8_t)(nextRand() % (uint32_t)(i + 1));
      const uint8_t tmp = cards_[i];
      cards_[i] = cards_[j];
      cards_[j] = tmp;
    }

    cursor_ = 0;
    firstPick_ = kNoPick;
    secondPick_ = kNoPick;
    moves_ = 0;
    pairsFound_ = 0;
    petMood_ = 0;
    phaseElapsedMs_ = 0;
    totalPlayMs_ = 0;
    finished_ = false;
    result_ = {0, 0, false};
    phase_ = Phase::PLAYING;
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_ || ev.type != EventType::INPUT_GESTURE) return;
    const InputGesture g = ev.data.input.gesture;

    if (phase_ == Phase::SUMMARY) {
      if ((g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH) &&
          phaseElapsedMs_ >= 650) {
        finished_ = true;
        playFx(ctx, SoundEffect::UI_CONFIRM);
      }
      return;
    }

    // Fast-close mismatch peek on input after brief glance
    if (phase_ == Phase::PEEK_MISMATCH) {
      if (phaseElapsedMs_ >= 240) {
        closeMismatch();
        if (g == InputGesture::CHORD_BOTH ||
            g == InputGesture::DOUBLE_TAP_L ||
            g == InputGesture::DOUBLE_TAP_R) {
          playFx(ctx, SoundEffect::UI_CLICK);
          return;
        }
      } else {
        return;
      }
    }

    if (phase_ != Phase::PLAYING) return;

    if (g == InputGesture::TAP_L || g == InputGesture::SWIPE_R_TO_L) {
      moveCursor(-1);
      playFx(ctx, SoundEffect::UI_CLICK);
    } else if (g == InputGesture::TAP_R || g == InputGesture::SWIPE_L_TO_R) {
      moveCursor(+1);
      playFx(ctx, SoundEffect::UI_CLICK);
    } else if (g == InputGesture::CHORD_BOTH ||
               g == InputGesture::DOUBLE_TAP_L ||
               g == InputGesture::DOUBLE_TAP_R) {
      flipCurrentCard(ctx);
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 200) dtMs = 200;

    phaseElapsedMs_ += dtMs;
    if (phase_ != Phase::SUMMARY) {
      totalPlayMs_ += dtMs;
    }

    switch (phase_) {
      case Phase::PLAYING:
        if (petMood_ != 0 && phaseElapsedMs_ >= 900) {
          petMood_ = 0;
        }
        break;

      case Phase::PEEK_MISMATCH:
        if (phaseElapsedMs_ >= 920) {
          closeMismatch();
        }
        break;

      case Phase::PEEK_MATCH:
        if (phaseElapsedMs_ >= 420) {
          cardState_[firstPick_] = CARD_MATCHED;
          cardState_[secondPick_] = CARD_MATCHED;
          firstPick_ = kNoPick;
          secondPick_ = kNoPick;
          pairsFound_++;

          if (pairsFound_ >= kNumPairs) {
            finalizeGame(ctx);
          } else {
            phase_ = Phase::PLAYING;
            phaseElapsedMs_ = 0;
            if (cardState_[cursor_] == CARD_MATCHED) {
              moveCursor(+1);
            }
          }
        }
        break;

      case Phase::SUMMARY:
        if (phaseElapsedMs_ >= 4000) {
          finished_ = true;
        }
        break;
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    r.clear(Color::OFF);
    const int16_t w = r.width();
    const int16_t h = r.height();

    // Top HUD bar
    const int16_t hudH = 11;
    char leftBuf[14];
    char rightBuf[14];
    snprintf(leftBuf, sizeof(leftBuf), "MV:%u", (unsigned)moves_);
    snprintf(rightBuf, sizeof(rightBuf), "%u/%u", (unsigned)pairsFound_, (unsigned)kNumPairs);
    r.drawText(2, 1, leftBuf, 1);
    drawTinyHudPet(r, w / 2, 5, petMood_);
    r.drawText(w - 22, 1, rightBuf, 1);
    r.drawLine(0, hudH - 1, w - 1, hudH - 1, Color::ON);

    if (phase_ == Phase::SUMMARY) {
      drawSummary(r, w, h, hudH);
      return;
    }

    // 4x3 Card Grid scaled dynamically from r.width() & r.height()
    const int16_t padX = 3;
    const int16_t padY = 2;
    const int16_t availW = w - padX * 2;
    const int16_t availH = h - hudH - padY;
    const int16_t cellW = availW / kGridCols;
    const int16_t cellH = availH / kGridRows;
    const int16_t gridX = (w - cellW * kGridCols) / 2;
    const int16_t gridY = hudH + (h - hudH - cellH * kGridRows) / 2;

    const int16_t cardW = cellW - 3;
    const int16_t cardH = cellH - 2;

    for (uint8_t idx = 0; idx < kTotalCards; ++idx) {
      const uint8_t col = idx % kGridCols;
      const uint8_t row = idx / kGridCols;
      const int16_t cx = gridX + col * cellW + 1;
      const int16_t cy = gridY + row * cellH + 1;
      const bool isCur = (idx == cursor_ && phase_ == Phase::PLAYING);
      const uint8_t st = cardState_[idx];

      if (st == CARD_MATCHED) {
        // Soft corner ticks to mark cleared slot without visual clutter
        r.drawPixel(cx + 2, cy + 2, Color::ON);
        r.drawPixel(cx + cardW - 3, cy + 2, Color::ON);
        r.drawPixel(cx + 2, cy + cardH - 3, Color::ON);
        r.drawPixel(cx + cardW - 3, cy + cardH - 3, Color::ON);
        if (isCur) {
          r.drawRect(cx, cy, cardW, cardH, Color::ON);
        }
        continue;
      }

      if (st == CARD_UP) {
        // Face-up card: inverted on match celebration flash, crisp white frame otherwise
        const bool matchFlash = (phase_ == Phase::PEEK_MATCH) &&
                                (idx == firstPick_ || idx == secondPick_) &&
                                (((phaseElapsedMs_ / 100) & 1) == 0);
        if (matchFlash) {
          r.fillRoundRect(cx, cy, cardW, cardH, 2, Color::ON);
        } else {
          r.drawRoundRect(cx, cy, cardW, cardH, 2, Color::ON);
          if (isCur) {
            r.drawRect(cx - 1, cy - 1, cardW + 2, cardH + 2, Color::ON);
          }
        }
        const int16_t ix = cx + (cardW - 8) / 2;
        const int16_t iy = cy + (cardH - 8) / 2;
        r.drawBitmap1bpp(ix, iy, kPairIcons[cards_[idx]], 8, 8,
                         matchFlash ? Color::OFF : Color::ON);
      } else {
        // Face-down card
        if (isCur) {
          // Inverted card back with "?" so cursor pops immediately on 1-bpp OLED
          r.fillRoundRect(cx, cy, cardW, cardH, 2, Color::ON);
          r.drawText(cx + (cardW - 6) / 2, cy + (cardH - 7) / 2, "?", 1, Color::OFF);
        } else {
          r.drawRoundRect(cx, cy, cardW, cardH, 2, Color::ON);
          // Cute minimal center diamond on card back
          const int16_t mx = cx + cardW / 2;
          const int16_t my = cy + cardH / 2;
          r.drawPixel(mx, my - 2, Color::ON);
          r.drawPixel(mx - 2, my, Color::ON);
          r.drawPixel(mx + 2, my, Color::ON);
          r.drawPixel(mx, my + 2, Color::ON);
        }
      }
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }
  GameScoreResult result() const override { return result_; }

private:
  enum class Phase : uint8_t {
    PLAYING = 0,
    PEEK_MISMATCH,
    PEEK_MATCH,
    SUMMARY
  };

  static constexpr uint8_t kNoPick = 0xFF;

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  void moveCursor(int8_t delta) {
    for (uint8_t tries = 0; tries < kTotalCards; ++tries) {
      cursor_ = (uint8_t)((cursor_ + kTotalCards + delta) % kTotalCards);
      if (cardState_[cursor_] != CARD_MATCHED) return;
    }
  }

  void flipCurrentCard(SystemContext& ctx) {
    if (cardState_[cursor_] != CARD_DOWN) {
      playFx(ctx, SoundEffect::UI_BACK);
      return;
    }

    cardState_[cursor_] = CARD_UP;
    if (firstPick_ == kNoPick) {
      firstPick_ = cursor_;
      playFx(ctx, SoundEffect::UI_CONFIRM);
      // Convenience: nudge cursor to next available face-down card?
      // Keeping cursor on card lets user see what they flipped; they tap L/R next.
    } else {
      secondPick_ = cursor_;
      moves_++;
      if (cards_[firstPick_] == cards_[secondPick_]) {
        petMood_ = 1;
        phase_ = Phase::PEEK_MATCH;
        phaseElapsedMs_ = 0;
        playFx(ctx, SoundEffect::GAME_SCORE);
      } else {
        petMood_ = -1;
        phase_ = Phase::PEEK_MISMATCH;
        phaseElapsedMs_ = 0;
        playFx(ctx, SoundEffect::GAME_HIT);
      }
    }
  }

  void closeMismatch() {
    if (firstPick_ < kTotalCards && cardState_[firstPick_] == CARD_UP) {
      cardState_[firstPick_] = CARD_DOWN;
    }
    if (secondPick_ < kTotalCards && cardState_[secondPick_] == CARD_UP) {
      cardState_[secondPick_] = CARD_DOWN;
    }
    firstPick_ = kNoPick;
    secondPick_ = kNoPick;
    phase_ = Phase::PLAYING;
    phaseElapsedMs_ = 0;
  }

  void finalizeGame(SystemContext& ctx) {
    // Fewest-moves bonus: 6 moves is perfection!
    const uint32_t baseScore = (uint32_t)kNumPairs * 100UL;
    uint32_t moveBonus = 0;
    if (moves_ <= kNumPairs) {
      moveBonus = 1000UL;
    } else {
      const uint32_t extra = (uint32_t)(moves_ - kNumPairs);
      moveBonus = (extra * 70UL < 1000UL) ? (1000UL - extra * 70UL) : 0UL;
    }
    const uint32_t secs = totalPlayMs_ / 1000UL;
    const uint32_t timeBonus = (secs < 60UL) ? ((60UL - secs) * 5UL) : 0UL;
    const uint32_t score = baseScore + moveBonus + timeBonus;

    uint16_t coins = (uint16_t)(8 + (moves_ <= 8 ? 20 : (moves_ <= 12 ? 12 : 5)) + (score / 220));
    if (coins > 55) coins = 55;

    result_.score = score;
    result_.coinsEarned = coins;
    result_.isNewHighScore = (score > prevBest_ && score > 0);
    petMood_ = 1;

    playFx(ctx, SoundEffect::GAME_WIN);
    phase_ = Phase::SUMMARY;
    phaseElapsedMs_ = 0;
  }

  void drawSummary(IRenderer& r, int16_t w, int16_t h, int16_t hudH) const {
    const int16_t midY = hudH + (h - hudH) / 2;
    // Cute trophy / crown icon on left
    r.drawRoundRect(8, midY - 12, 22, 22, 4, Color::ON);
    r.drawBitmap1bpp(15, midY - 5, kBmpCrown, 8, 8, Color::ON);

    char b1[22], b2[22], b3[22];
    snprintf(b1, sizeof(b1), "%s", result_.isNewHighScore ? "NEW BEST!" : "ALL MATCHED!");
    snprintf(b2, sizeof(b2), "MOVES: %u", (unsigned)moves_);
    snprintf(b3, sizeof(b3), "PTS:%lu +%uC",
             (unsigned long)result_.score, (unsigned)result_.coinsEarned);

    r.drawText(36, hudH + 5, b1, 1);
    r.drawText(36, hudH + 19, b2, 1);
    r.drawText(36, hudH + 33, b3, 1);
    (void)w;
  }

  uint32_t rngState_ = 1;
  uint32_t prevBest_ = 0;
  uint32_t phaseElapsedMs_ = 0;
  uint32_t totalPlayMs_ = 0;

  GameScoreResult result_{0, 0, false};

  uint8_t cards_[kTotalCards]{};
  uint8_t cardState_[kTotalCards]{};

  Phase phase_ = Phase::PLAYING;
  uint8_t cursor_ = 0;
  uint8_t firstPick_ = kNoPick;
  uint8_t secondPick_ = kNoPick;
  uint8_t moves_ = 0;
  uint8_t pairsFound_ = 0;
  int8_t petMood_ = 0;
  bool finished_ = false;
};

static_assert(sizeof(MemoryMatchGame) <= 320, "MemoryMatchGame exceeds 320B state budget");

static MemoryMatchGame s_gameMemoryMatch;

}  // namespace

IGame* getGame_MemoryMatch() {
  return &s_gameMemoryMatch;
}
