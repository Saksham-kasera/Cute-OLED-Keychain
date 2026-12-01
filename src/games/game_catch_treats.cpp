#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kMaxItems = 8;
constexpr uint8_t kMaxLives = 3;
constexpr float kBasketHalfW = 0.11f; // Normalized [0..1] half-width

enum ItemKind : uint8_t {
  ITEM_TREAT = 0,
  ITEM_GOLD  = 1,
  ITEM_HEART = 2,
  ITEM_BOMB  = 3
};

struct FallingItem {
  float x;       // Normalized [0..1]
  float y;       // Normalized [0..1] from top of playfield to bottom
  float vy;      // Normalized units/sec
  uint8_t kind;
  uint8_t active;
};

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : (v > hi ? hi : v);
}

class CatchTreatsGame final : public IGame {
public:
  uint8_t gameId() const override { return 11; }
  const char* name() const override { return "Treat Catch"; }
  uint8_t controlSchemes() const override {
    return CTRL_TILT_X | CTRL_SHAKE_SWING | CTRL_TOUCH_2BTN;
  }
  const char* controlHint() const override { return "Tilt/LR + Shake Bonus!"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : DISPLAY_W;
    h_ = ctx.renderer ? ctx.renderer->height() : DISPLAY_H;
    bestScore_ = 0;
    if (ctx.storage) {
      bestScore_ = ctx.storage->getU32(NvsNs::SCORES, "g11", 0);
    }

    rng_ = 0x51F15E5u ^ (bestScore_ * 2246822519u + 3266489917u);
    if (ctx.pet) rng_ ^= (ctx.pet->state().xp * 19u + 5u);
    if (ctx.motion) rng_ ^= (ctx.motion->getSnapshot().stepCount * 41u + 9u);
    if (rng_ == 0) rng_ = 0xCAFEBABEu;

    for (uint8_t i = 0; i < kMaxItems; ++i) {
      items_[i].active = 0;
      items_[i].x = 0.5f;
      items_[i].y = 0.0f;
      items_[i].vy = 0.0f;
      items_[i].kind = ITEM_TREAT;
    }

    basketX_ = 0.5f;
    basketVx_ = 0.0f;
    score_ = 0;
    elapsedMs_ = 0;
    spawnTimerMs_ = 450;
    feverTimerMs_ = 0;
    shakeBurstCdMs_ = 0;
    hitFlashMs_ = 0;
    catchAnimMs_ = 0;
    popTimerMs_ = 0;
    stateTimerMs_ = 0;
    coins_ = 0;
    goldenCaught_ = 0;
    fever_ = 0;
    lives_ = kMaxLives;
    combo_ = 0;
    popX_ = 0.5f;
    popText_ = 0;
    state_ = State::PLAYING;
    shakeQueued_ = false;
    finished_ = false;
    calibrateTilt(ctx);
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type == EventType::INPUT_GESTURE) {
      const InputGesture g = ev.data.input.gesture;
      if (state_ == State::GAME_OVER) {
        if (stateTimerMs_ >= 450 &&
            (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
          finished_ = true;
        }
        return;
      }
      if (state_ == State::PLAYING) {
        if (g == InputGesture::CHORD_BOTH ||
            g == InputGesture::DOUBLE_TAP_L ||
            g == InputGesture::DOUBLE_TAP_R) {
          // 2-touch fallback for Shake-to-Feed Fever trigger!
          if (fever_ >= 100 || feverTimerMs_ > 0) {
            shakeQueued_ = true;
          } else if (g == InputGesture::CHORD_BOTH && imuHealthy_) {
            calibrateTilt(ctx);
            if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
          }
        }
      }
    } else if (ev.type == EventType::MOTION_GESTURE && state_ == State::PLAYING) {
      const MotionGesture mg = ev.data.motion.gesture;
      if (mg == MotionGesture::SHAKE_LIGHT ||
          mg == MotionGesture::SHAKE_HARD ||
          mg == MotionGesture::JUMP) {
        shakeQueued_ = true;
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 60) dtMs = 60;
    elapsedMs_ += dtMs;

    if (hitFlashMs_ > dtMs) hitFlashMs_ -= dtMs;
    else hitFlashMs_ = 0;
    if (catchAnimMs_ > dtMs) catchAnimMs_ -= dtMs;
    else catchAnimMs_ = 0;
    if (popTimerMs_ > dtMs) popTimerMs_ -= dtMs;
    else popTimerMs_ = 0;
    if (shakeBurstCdMs_ > dtMs) shakeBurstCdMs_ -= dtMs;
    else shakeBurstCdMs_ = 0;

    if (state_ == State::GAME_OVER) {
      stateTimerMs_ += dtMs;
      if (stateTimerMs_ >= 2400) {
        finished_ = true;
      }
      return;
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;
    const float diff = clampF(static_cast<float>(elapsedMs_) / 60000.0f, 0.0f, 1.0f);

    // Handle Fever Shake-to-Feed trigger or Fever Shake Burst
    if (shakeQueued_) {
      shakeQueued_ = false;
      if (fever_ >= 100 && feverTimerMs_ == 0) {
        // Activate Shake-to-Feed Fever Mode (3x multiplier + convert bombs to golden treats!)
        fever_ = 0;
        feverTimerMs_ = 6000;
        shakeBurstCdMs_ = 700;
        for (uint8_t i = 0; i < kMaxItems; ++i) {
          if (items_[i].active && items_[i].kind == ITEM_BOMB) {
            items_[i].kind = ITEM_GOLD;
          }
        }
        triggerPop(basketX_, 3); // "FEV!"
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
      } else if (feverTimerMs_ > 0 && shakeBurstCdMs_ == 0) {
        // Shaking during active Fever gives a joyful Shake-to-Feed bonus burst!
        shakeBurstCdMs_ = 850;
        score_ += 20;
        catchAnimMs_ = 260;
        // Convert any active bomb on screen into a treat
        for (uint8_t i = 0; i < kMaxItems; ++i) {
          if (items_[i].active && items_[i].kind == ITEM_BOMB) {
            items_[i].kind = ITEM_TREAT;
          }
        }
        triggerPop(basketX_, 4); // "+20"
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
      }
    }

    if (feverTimerMs_ > dtMs) {
      feverTimerMs_ -= dtMs;
    } else {
      feverTimerMs_ = 0;
    }

    // Horizontal basket steering: IMU roll + responsive 2-touch L/R fallback
    float targetVx = 0.0f;
    bool inputActive = false;

    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        float tx = clampF((snap.rollDeg - baseRoll_) / 22.0f, -1.0f, 1.0f);
        if (fabsf(tx) < 0.09f) tx = 0.0f;
        targetVx = tx * 1.35f;
        if (tx != 0.0f) inputActive = true;
      }
    }

    if (ctx.input) {
      const bool left = ctx.input->isLeftHeld();
      const bool right = ctx.input->isRightHeld();
      if (left != right) {
        targetVx = left ? -1.25f : 1.25f;
        inputActive = true;
      }
    }

    const float resp = inputActive ? 13.0f : 9.0f;
    basketVx_ += (targetVx - basketVx_) * clampF(resp * dt, 0.0f, 1.0f);
    basketX_ = clampF(basketX_ + basketVx_ * dt, kBasketHalfW, 1.0f - kBasketHalfW);

    // Spawn falling treats and bombs (faster shower during Fever!)
    if (spawnTimerMs_ > dtMs) {
      spawnTimerMs_ -= dtMs;
    } else {
      spawnItem(diff, feverTimerMs_ > 0);
      const uint16_t baseInterval = static_cast<uint16_t>(860 - static_cast<uint16_t>(diff * 410.0f));
      spawnTimerMs_ = (feverTimerMs_ > 0)
                          ? static_cast<uint16_t>(baseInterval * 6 / 10)
                          : baseInterval;
    }

    // Update falling items & handle basket catches
    const uint8_t mult = (feverTimerMs_ > 0) ? 3u : 1u;
    constexpr float kCatchY = 0.80f;

    for (uint8_t i = 0; i < kMaxItems; ++i) {
      FallingItem& it = items_[i];
      if (!it.active) continue;

      it.y += it.vy * dt;

      // Basket catch zone
      if (it.y >= kCatchY && it.y <= 0.96f) {
        if (fabsf(it.x - basketX_) <= kBasketHalfW + 0.035f) {
          it.active = 0;
          if (it.kind == ITEM_BOMB) {
            hitFlashMs_ = 420;
            combo_ = 0;
            if (feverTimerMs_ > 0) feverTimerMs_ = feverTimerMs_ / 2;
            triggerPop(it.x, 5); // "OW!"
            if (lives_ > 0) --lives_;
            if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
            if (lives_ == 0) {
              finishRun(ctx);
              return;
            }
          } else {
            catchAnimMs_ = 220;
            if (combo_ < 99) ++combo_;
            if (it.kind == ITEM_GOLD) {
              score_ += static_cast<uint32_t>(25u * mult);
              goldenCaught_ = static_cast<uint16_t>(goldenCaught_ + 1);
              addFever(34);
              triggerPop(it.x, (mult > 1) ? 2 : 1);
            } else if (it.kind == ITEM_HEART) {
              if (lives_ < kMaxLives) ++lives_;
              score_ += static_cast<uint32_t>(15u * mult);
              addFever(20);
              triggerPop(it.x, 6); // "+HP"
            } else {
              score_ += static_cast<uint32_t>(10u * mult);
              addFever(16);
              triggerPop(it.x, (mult > 1) ? 2 : 0);
            }
            if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
          }
          continue;
        }
      }

      // Fell past bottom
      if (it.y > 1.05f) {
        if (it.kind == ITEM_TREAT || it.kind == ITEM_GOLD) {
          combo_ = 0;
        }
        it.active = 0;
      }
    }
  }

  void draw(SystemContext& /*ctx*/, IRenderer& r) override {
    const int16_t w = r.width();
    const int16_t h = r.height();
    w_ = w;
    h_ = h;
    r.clear(Color::OFF);

    const int16_t hudH = (h / 6 < 9) ? 9 : ((h / 6 > 11) ? 11 : static_cast<int16_t>(h / 6));
    const int16_t playH = h - hudH;
    const bool blink = ((elapsedMs_ / 150) & 1u) != 0;

    // HUD: Hearts on left, Score center, Fever bar / Shake prompt on right
    for (uint8_t i = 0; i < kMaxLives; ++i) {
      drawMiniHeart(r, 4 + i * 8, 3, i < lives_);
    }

    char buf[24];
    snprintf(buf, sizeof(buf), "%4lu", static_cast<unsigned long>(score_));
    r.drawText(w / 2 - 14, 0, buf, 1, Color::ON);

    // Fever indicator on right side of HUD
    const int16_t barW = (w / 4 > 24) ? (w / 4) : 24;
    const int16_t barX = w - barW - 2;
    if (feverTimerMs_ > 0) {
      if (blink) {
        r.drawText(barX, 0, "FEVx3", 1, Color::ON);
      } else {
        const int16_t fill = static_cast<int16_t>((static_cast<uint32_t>(barW - 2) * feverTimerMs_) / 6000UL);
        r.drawRect(barX, 1, barW, 6, Color::ON);
        if (fill > 0) r.fillRect(barX + 1, 2, fill, 4, Color::ON);
      }
    } else if (fever_ >= 100) {
      if (blink) {
        r.drawText(barX - 4, 0, imuHealthy_ ? "SHAKE!" : "2B:FEV", 1, Color::ON);
      } else {
        r.fillRect(barX, 1, barW, 6, Color::ON);
      }
    } else {
      r.drawRect(barX, 1, barW, 6, Color::ON);
      const int16_t fill = static_cast<int16_t>((static_cast<uint32_t>(barW - 2) * fever_) / 100UL);
      if (fill > 0) r.fillRect(barX + 1, 2, fill, 4, Color::ON);
    }
    r.drawLine(0, hudH - 1, w - 1, hudH - 1, Color::ON);

    // Fever sparkle border ticks when active
    if (feverTimerMs_ > 0 && blink) {
      r.drawLine(0, hudH, 0, h - 1, Color::ON);
      r.drawLine(w - 1, hudH, w - 1, h - 1, Color::ON);
    }

    // Draw falling items
    for (uint8_t i = 0; i < kMaxItems; ++i) {
      const FallingItem& it = items_[i];
      if (!it.active) continue;
      const int16_t ix = static_cast<int16_t>(it.x * static_cast<float>(w));
      const int16_t iy = hudH + static_cast<int16_t>(it.y * static_cast<float>(playH));
      if (iy < hudH || iy >= h) continue;

      if (it.kind == ITEM_TREAT) {
        // Cute pet biscuit / fish treat
        r.fillCircle(ix, iy, 2, Color::ON);
        r.drawPixel(ix - 3, iy, Color::ON);
        r.drawPixel(ix + 3, iy, Color::ON);
      } else if (it.kind == ITEM_GOLD) {
        // Twinkling golden star treat
        r.drawLine(ix - 3, iy, ix + 3, iy, Color::ON);
        r.drawLine(ix, iy - 3, ix, iy + 3, Color::ON);
        if (blink) {
          r.drawPixel(ix - 2, iy - 2, Color::ON);
          r.drawPixel(ix + 2, iy - 2, Color::ON);
          r.drawPixel(ix - 2, iy + 2, Color::ON);
          r.drawPixel(ix + 2, iy + 2, Color::ON);
        }
      } else if (it.kind == ITEM_HEART) {
        drawMiniHeart(r, ix, iy, true);
      } else {
        // Bomb: solid sphere + fuse + flickering spark
        r.fillCircle(ix, iy, 3, Color::ON);
        r.drawPixel(ix - 1, iy - 1, Color::OFF); // Gloss highlight
        r.drawLine(ix + 1, iy - 3, ix + 3, iy - 5, Color::ON);
        if (blink) {
          r.drawPixel(ix + 4, iy - 5, Color::ON);
          r.drawPixel(ix + 3, iy - 6, Color::ON);
        }
      }
    }

    // Draw pet & basket at bottom (brief horizontal jiggle on bomb hit)
    int16_t jiggle = 0;
    if (hitFlashMs_ > 0) {
      jiggle = ((hitFlashMs_ / 55) & 1u) ? 2 : -2;
    }
    const int16_t bx = static_cast<int16_t>(basketX_ * static_cast<float>(w)) + jiggle;
    const int16_t bHalf = (static_cast<int16_t>(kBasketHalfW * static_cast<float>(w)) > 7)
                              ? static_cast<int16_t>(kBasketHalfW * static_cast<float>(w))
                              : 7;
    const int16_t by = h - 7;

    // Pet head peeking out above the basket
    const int16_t petY = by - 4;
    r.fillCircle(bx, petY, 4, Color::ON);
    // Cute ears
    r.drawPixel(bx - 4, petY - 3, Color::ON);
    r.drawPixel(bx - 3, petY - 4, Color::ON);
    r.drawPixel(bx + 4, petY - 3, Color::ON);
    r.drawPixel(bx + 3, petY - 4, Color::ON);
    // Facial expression
    if (hitFlashMs_ > 0) {
      // Dizzy X_X
      r.drawPixel(bx - 2, petY - 1, Color::OFF);
      r.drawPixel(bx + 2, petY - 1, Color::OFF);
      r.drawLine(bx - 1, petY + 1, bx + 1, petY + 1, Color::OFF);
    } else if (feverTimerMs_ > 0 || catchAnimMs_ > 0) {
      // Delighted happy face
      r.drawLine(bx - 3, petY - 1, bx - 1, petY - 1, Color::OFF);
      r.drawLine(bx + 1, petY - 1, bx + 3, petY - 1, Color::OFF);
      r.fillRect(bx - 1, petY + 1, 3, 2, Color::OFF);
    } else {
      r.drawPixel(bx - 2, petY - 1, Color::OFF);
      r.drawPixel(bx + 2, petY - 1, Color::OFF);
      r.drawPixel(bx, petY + 1, Color::OFF);
    }

    // Woven basket bowl
    r.fillRoundRect(bx - bHalf, by, bHalf * 2 + 1, 6, 2, Color::ON);
    // Basket rim & weave notches
    for (int16_t wx = bx - bHalf + 3; wx <= bx + bHalf - 3; wx += 4) {
      r.drawPixel(wx, by + 2, Color::OFF);
      r.drawPixel(wx + 2, by + 4, Color::OFF);
    }

    // Floating pop feedback text
    if (popTimerMs_ > 0) {
      const char* lbl = "+10";
      if (popText_ == 1) lbl = "+25";
      else if (popText_ == 2) lbl = "x3!";
      else if (popText_ == 3) lbl = "FEV!";
      else if (popText_ == 4) lbl = "+20!";
      else if (popText_ == 5) lbl = "OW!";
      else if (popText_ == 6) lbl = "+HP";
      const int16_t px = clampI16(static_cast<int16_t>(popX_ * static_cast<float>(w)) - 9, 2, w - 24);
      const int16_t py = by - 14 - static_cast<int16_t>((450 - popTimerMs_) / 50);
      if (py >= hudH + 1) {
        r.drawText(px, py, lbl, 1, Color::ON);
      }
    }

    // Game Over overlay
    if (state_ == State::GAME_OVER) {
      const int16_t bw = w - 18;
      const int16_t bh = 30;
      const int16_t ox = (w - bw) / 2;
      const int16_t oy = hudH + (playH - bh) / 2;
      r.fillRect(ox, oy, bw, bh, Color::OFF);
      r.drawRect(ox, oy, bw, bh, Color::ON);
      r.drawTextCentered(oy + 3, "FULL BELLY!", 1, Color::ON);
      snprintf(buf, sizeof(buf), "SC:%lu +%uC",
               static_cast<unsigned long>(score_),
               static_cast<unsigned>(coins_));
      r.drawTextCentered(oy + 13, buf, 1, Color::ON);
      if (score_ > bestScore_) {
        r.drawTextCentered(oy + 21, "NEW BEST!", 1, Color::ON);
      }
    }
  }

  void exit(SystemContext& /*ctx*/) override {}

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    GameScoreResult res;
    res.score = score_;
    res.coinsEarned = coins_;
    res.isNewHighScore = (score_ > bestScore_);
    return res;
  }

private:
  enum class State : uint8_t { PLAYING = 0, GAME_OVER };

  static int16_t clampI16(int16_t v, int16_t lo, int16_t hi) {
    return (v < lo) ? lo : (v > hi ? hi : v);
  }

  static void drawMiniHeart(IRenderer& r, int16_t cx, int16_t cy, bool filled) {
    r.drawPixel(cx - 1, cy - 1, Color::ON);
    r.drawPixel(cx + 1, cy - 1, Color::ON);
    r.drawPixel(cx - 2, cy, Color::ON);
    r.drawPixel(cx + 2, cy, Color::ON);
    r.drawPixel(cx - 1, cy + 1, Color::ON);
    r.drawPixel(cx + 1, cy + 1, Color::ON);
    r.drawPixel(cx, cy + 2, Color::ON);
    if (filled) {
      r.drawPixel(cx - 1, cy, Color::ON);
      r.drawPixel(cx, cy, Color::ON);
      r.drawPixel(cx + 1, cy, Color::ON);
      r.drawPixel(cx, cy + 1, Color::ON);
    }
  }

  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = x;
    return x;
  }

  void calibrateTilt(SystemContext& ctx) {
    baseRoll_ = 0.0f;
    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        baseRoll_ = clampF(snap.rollDeg, -45.0f, 45.0f);
      }
    }
  }

  void addFever(uint8_t amt) {
    if (feverTimerMs_ > 0) return;
    uint16_t sum = static_cast<uint16_t>(fever_) + amt;
    fever_ = (sum > 100u) ? 100u : static_cast<uint8_t>(sum);
  }

  void triggerPop(float nx, uint8_t kind) {
    popX_ = nx;
    popText_ = kind;
    popTimerMs_ = 450;
  }

  void spawnItem(float diff, bool inFever) {
    for (uint8_t i = 0; i < kMaxItems; ++i) {
      if (items_[i].active) continue;
      FallingItem& it = items_[i];
      it.active = 1;
      const float rx = static_cast<float>(nextRand() & 0xFFu) / 255.0f;
      it.x = 0.09f + rx * 0.82f;
      it.y = 0.0f;
      const float speedJitter = static_cast<float>((nextRand() >> 8) & 0x3Fu) / 63.0f;
      it.vy = 0.42f + diff * 0.36f + speedJitter * 0.14f;

      const uint8_t roll = static_cast<uint8_t>(nextRand() % 100u);
      if (inFever) {
        // Fever rains juicy treats and extra golden stars, very few bombs!
        it.kind = (roll < 35) ? ITEM_GOLD : ((roll < 92) ? ITEM_TREAT : ITEM_BOMB);
      } else {
        const uint8_t bombPct = static_cast<uint8_t>(16 + static_cast<uint8_t>(diff * 20.0f));
        const uint8_t heartPct = (lives_ < kMaxLives) ? 6 : 0;
        if (roll < bombPct) {
          it.kind = ITEM_BOMB;
        } else if (roll < bombPct + heartPct) {
          it.kind = ITEM_HEART;
        } else if (roll < bombPct + heartPct + 14) {
          it.kind = ITEM_GOLD;
        } else {
          it.kind = ITEM_TREAT;
        }
      }
      return;
    }
  }

  void finishRun(SystemContext& ctx) {
    state_ = State::GAME_OVER;
    stateTimerMs_ = 0;
    uint32_t c = 1u + score_ / 45u + goldenCaught_;
    if (c > 40u) c = 40u;
    coins_ = static_cast<uint16_t>(c);
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
  }

  FallingItem items_[kMaxItems];
  int16_t w_ = DISPLAY_W;
  int16_t h_ = DISPLAY_H;
  float basketX_ = 0.5f;
  float basketVx_ = 0.0f;
  float baseRoll_ = 0.0f;
  float popX_ = 0.5f;
  uint32_t score_ = 0;
  uint32_t bestScore_ = 0;
  uint32_t elapsedMs_ = 0;
  uint32_t rng_ = 1;
  uint16_t spawnTimerMs_ = 0;
  uint16_t feverTimerMs_ = 0;
  uint16_t shakeBurstCdMs_ = 0;
  uint16_t hitFlashMs_ = 0;
  uint16_t catchAnimMs_ = 0;
  uint16_t popTimerMs_ = 0;
  uint16_t stateTimerMs_ = 0;
  uint16_t coins_ = 0;
  uint16_t goldenCaught_ = 0;
  uint8_t fever_ = 0;
  uint8_t lives_ = kMaxLives;
  uint8_t combo_ = 0;
  uint8_t popText_ = 0;
  State state_ = State::PLAYING;
  bool shakeQueued_ = false;
  bool imuHealthy_ = false;
  bool finished_ = false;
};

static_assert(sizeof(CatchTreatsGame) <= 320, "CatchTreatsGame state exceeds 320 bytes");

CatchTreatsGame s_catchTreats;

} // namespace

IGame* getGame_CatchTreats() {
  return &s_catchTreats;
}
