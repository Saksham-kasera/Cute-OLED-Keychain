#include "contracts/scene.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t STACK_GAME_ID = 7;
constexpr uint8_t MAX_LAYERS    = 14;
constexpr float   INIT_BLOCK_W  = 0.44f;
constexpr float   MIN_BLOCK_W   = 0.026f;
constexpr float   PERFECT_TOL   = 0.015f;

enum StackPhase : uint8_t {
  STACK_PLAYING = 0,
  STACK_OVER    = 1
};

struct PackedLayer {
  uint16_t xQ15;   // [0..32767] -> [0.0..1.0]
  uint16_t wQ15;   // [0..32767] -> [0.0..1.0]
  uint8_t  flags;  // bit0 = perfect
  uint8_t  pad;
};

class GameStackTower final : public IGame {
public:
  uint8_t gameId() const override { return STACK_GAME_ID; }
  const char* name() const override { return "Stack Tower"; }
  uint8_t controlSchemes() const override {
    return static_cast<uint8_t>(CTRL_TOUCH_2BTN);
  }
  const char* controlHint() const override { return "Tap L/R:Drop Block"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    (void)twoPlayerMode;
    memset(layers_, 0, sizeof(layers_));
    phase_         = STACK_PLAYING;
    finished_      = false;
    isNewHigh_     = false;

    score_         = 0;
    coinsEarned_   = 0;
    perfectCoins_  = 0;
    floorCount_    = 0;
    combo_         = 0;
    bestCombo_     = 0;
    perfectCount_  = 0;
    layerHead_     = 0;
    layerCount_    = 0;

    cameraFloor_   = 0.0f;
    calloutMs_     = 0;
    petCheerMs_    = 0;
    endTimerMs_    = 0;
    dropLockMs_    = 120; // Prevent accidental drop on entry tap

    sliceActive_   = false;
    sliceX_        = 0.0f;
    sliceW_        = 0.0f;
    sliceFloorY_   = 0.0f;
    sliceVy_       = 0.0f;

    prevHighScore_ = 0;
    if (ctx.storage) {
      prevHighScore_ = ctx.storage->getU32(NvsNs::SCORES, "g07", 0);
    }

    // Foundation base block (floor 0)
    pushLayer(0.5f - INIT_BLOCK_W * 0.5f, INIT_BLOCK_W, false);
    spawnActiveBlock(INIT_BLOCK_W);
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type != EventType::INPUT_GESTURE) return;
    InputGesture g = ev.data.input.gesture;

    if (phase_ == STACK_OVER) {
      if (endTimerMs_ >= 450 &&
          (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
        finished_ = true;
      }
      return;
    }

    if (dropLockMs_ > 0) return;

    if (g == InputGesture::TAP_L || g == InputGesture::TAP_R ||
        g == InputGesture::DOUBLE_TAP_L || g == InputGesture::DOUBLE_TAP_R ||
        g == InputGesture::CHORD_BOTH) {
      dropActiveBlock(ctx);
      dropLockMs_ = 90;
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    (void)ctx;
    if (finished_) return;
    if (dtMs > 100) dtMs = 100;
    const float dt = static_cast<float>(dtMs) * 0.001f;

    if (dropLockMs_ > 0) {
      dropLockMs_ = (dropLockMs_ > dtMs) ? static_cast<uint16_t>(dropLockMs_ - dtMs) : 0;
    }
    if (calloutMs_ > 0) {
      calloutMs_ = (calloutMs_ > dtMs) ? static_cast<uint16_t>(calloutMs_ - dtMs) : 0;
    }
    if (petCheerMs_ > 0) {
      petCheerMs_ = (petCheerMs_ > dtMs) ? static_cast<uint16_t>(petCheerMs_ - dtMs) : 0;
    }

    // Update falling trimmed overhang slice
    if (sliceActive_) {
      sliceVy_ += 14.0f * dt; // floors/sec^2 gravity
      sliceFloorY_ -= sliceVy_ * dt;
      if (sliceFloorY_ < cameraFloor_ - 3.0f) {
        sliceActive_ = false;
      }
    }

    // Smooth camera scroll upward as tower grows
    float targetCam = (floorCount_ > 5) ? static_cast<float>(floorCount_ - 5) : 0.0f;
    cameraFloor_ += (targetCam - cameraFloor_) * (dt * 7.5f > 1.0f ? 1.0f : dt * 7.5f);

    if (phase_ == STACK_OVER) {
      endTimerMs_ += dtMs;
      if (endTimerMs_ >= 2200) {
        finished_ = true;
      }
      return;
    }

    // Oscillate active block horizontally
    float speed = 0.50f + static_cast<float>(floorCount_ < 30 ? floorCount_ : 30) * 0.028f;
    activeX_ += static_cast<float>(activeDir_) * speed * dt;

    const float minX = 0.03f;
    const float maxX = 0.97f - activeW_;
    if (activeX_ <= minX) {
      activeX_ = minX;
      activeDir_ = 1;
    } else if (activeX_ >= maxX) {
      activeX_ = maxX;
      activeDir_ = -1;
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    const int16_t W = r.width();
    const int16_t H = r.height();
    r.clear(Color::OFF);

    const int16_t hudH = (H >= 48) ? 10 : 8;
    const int16_t playH = H - hudH;
    if (playH <= 16) return;

    // Top HUD: Floors, Score, Combo
    char buf[20];
    snprintf(buf, sizeof(buf), "FL:%u", static_cast<unsigned>(floorCount_));
    r.drawText(1, 1, buf, 1, Color::ON);

    snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score_));
    r.drawTextCentered(1, buf, 1, Color::ON);

    if (combo_ >= 1) {
      snprintf(buf, sizeof(buf), "x%u", static_cast<unsigned>(combo_));
      r.drawText(W - 19, 1, buf, 1, Color::ON);
    }
    r.drawLine(0, hudH - 1, W - 1, hudH - 1, Color::ON);

    // Layer geometry scaled from display height
    int16_t blockH = playH / 9;
    if (blockH < 4) blockH = 4;
    if (blockH > 8) blockH = 8;

    auto floorToScreenY = [&](float floorIdx) -> int16_t {
      float rel = floorIdx - cameraFloor_;
      return static_cast<int16_t>(H - 2 - static_cast<int16_t>(rel * static_cast<float>(blockH)) - blockH);
    };

    // Ground platform when near base
    if (cameraFloor_ < 1.5f) {
      int16_t groundY = floorToScreenY(0.0f) + blockH;
      if (groundY >= hudH && groundY < H) {
        r.drawLine(0, groundY, W - 1, groundY, Color::ON);
      }
    }

    // Draw stacked tower layers from ring buffer
    const uint16_t firstVisibleFloor = (floorCount_ + 1 > layerCount_)
                                           ? static_cast<uint16_t>(floorCount_ + 1 - layerCount_)
                                           : 0;
    for (uint8_t i = 0; i < layerCount_; ++i) {
      uint8_t idx = static_cast<uint8_t>((layerHead_ + MAX_LAYERS - layerCount_ + i) % MAX_LAYERS);
      uint16_t fIdx = static_cast<uint16_t>(firstVisibleFloor + i);
      int16_t by = floorToScreenY(static_cast<float>(fIdx));
      if (by + blockH < hudH || by >= H) continue;

      int16_t bx = static_cast<int16_t>(q15ToFloat(layers_[idx].xQ15) * W);
      int16_t bw = static_cast<int16_t>(q15ToFloat(layers_[idx].wQ15) * W);
      if (bw < 2) bw = 2;

      bool isPerf = (layers_[idx].flags & 1u) != 0;
      drawTowerBlock(r, bx, by, bw, blockH, (fIdx & 1u) != 0, isPerf);
    }

    // Draw active oscillating block
    if (phase_ == STACK_PLAYING) {
      int16_t ay = floorToScreenY(static_cast<float>(floorCount_ + 1));
      int16_t ax = static_cast<int16_t>(activeX_ * W);
      int16_t aw = static_cast<int16_t>(activeW_ * W);
      if (aw < 2) aw = 2;
      if (ay >= hudH - 2 && ay < H) {
        r.fillRect(ax, ay, aw, blockH, Color::ON);
        // Inner hollow stripe so active moving block pops clearly
        if (aw >= 6 && blockH >= 4) {
          r.drawLine(ax + 2, ay + blockH / 2, ax + aw - 3, ay + blockH / 2, Color::OFF);
        }
      }
    }

    // Draw falling trimmed slice
    if (sliceActive_) {
      int16_t sy = floorToScreenY(sliceFloorY_);
      int16_t sx = static_cast<int16_t>(sliceX_ * W);
      int16_t sw = static_cast<int16_t>(sliceW_ * W);
      if (sw < 1) sw = 1;
      if (sy >= hudH && sy < H) {
        r.drawRect(sx, sy, sw, blockH, Color::ON);
      }
    }

    // Cute cheering pet mascot in bottom-right corner
    if (W >= 96 && H >= 48) {
      int16_t hop = (petCheerMs_ > 0 && ((petCheerMs_ / 90u) & 1u)) ? -3 : 0;
      drawCornerPet(r, W - 11, H - 10 + hop, petCheerMs_ > 0);
    }

    // Perfect drop callout
    if (calloutMs_ > 0 && phase_ == STACK_PLAYING) {
      if (combo_ >= 2) {
        snprintf(buf, sizeof(buf), "PERF x%u!", static_cast<unsigned>(combo_));
      } else {
        snprintf(buf, sizeof(buf), "PERFECT!");
      }
      r.drawTextCentered(hudH + 2, buf, 1, Color::ON);
    }

    // Game Over Overlay
    if (phase_ == STACK_OVER) {
      int16_t bw = (W * 3) / 4;
      int16_t bh = (H >= 56) ? 30 : 24;
      int16_t bx = (W - bw) / 2;
      int16_t by = (H - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRoundRect(bx, by, bw, bh, 3, Color::ON);
      r.drawTextCentered(by + 4, "TOWER FALL", 1, Color::ON);
      snprintf(buf, sizeof(buf), "FL:%u +%uC",
               static_cast<unsigned>(floorCount_),
               static_cast<unsigned>(coinsEarned_));
      r.drawTextCentered(by + 15, buf, 1, Color::ON);
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    GameScoreResult res;
    res.score = score_;
    res.coinsEarned = coinsEarned_;
    res.isNewHighScore = isNewHigh_;
    return res;
  }

private:
  // Compact static state (<= 320 bytes)
  PackedLayer layers_[MAX_LAYERS] = {}; // 84 bytes

  float    activeX_       = 0.0f;
  float    activeW_       = INIT_BLOCK_W;
  float    cameraFloor_   = 0.0f;
  float    sliceX_        = 0.0f;
  float    sliceW_        = 0.0f;
  float    sliceFloorY_   = 0.0f;
  float    sliceVy_       = 0.0f;

  uint32_t score_         = 0;
  uint32_t prevHighScore_ = 0;

  uint16_t floorCount_    = 0;
  uint16_t perfectCount_  = 0;
  uint16_t perfectCoins_  = 0;
  uint16_t coinsEarned_   = 0;
  uint16_t calloutMs_     = 0;
  uint16_t petCheerMs_    = 0;
  uint16_t endTimerMs_    = 0;
  uint16_t dropLockMs_    = 0;

  uint8_t  layerHead_     = 0;
  uint8_t  layerCount_    = 0;
  uint8_t  combo_         = 0;
  uint8_t  bestCombo_     = 0;
  uint8_t  phase_         = STACK_PLAYING;
  int8_t   activeDir_     = 1;

  bool     sliceActive_   = false;
  bool     finished_      = false;
  bool     isNewHigh_     = false;

  static uint16_t floatToQ15(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 32767;
    return static_cast<uint16_t>(v * 32767.0f + 0.5f);
  }

  static float q15ToFloat(uint16_t q) {
    return static_cast<float>(q) / 32767.0f;
  }

  void pushLayer(float x, float w, bool perfect) {
    layers_[layerHead_].xQ15  = floatToQ15(x);
    layers_[layerHead_].wQ15  = floatToQ15(w);
    layers_[layerHead_].flags = perfect ? 1u : 0u;
    layers_[layerHead_].pad   = 0;
    layerHead_ = static_cast<uint8_t>((layerHead_ + 1u) % MAX_LAYERS);
    if (layerCount_ < MAX_LAYERS) ++layerCount_;
  }

  const PackedLayer& topLayer() const {
    uint8_t idx = static_cast<uint8_t>((layerHead_ + MAX_LAYERS - 1u) % MAX_LAYERS);
    return layers_[idx];
  }

  void spawnActiveBlock(float w) {
    activeW_ = w;
    // Alternate launch edge each floor
    if ((floorCount_ & 1u) == 0) {
      activeX_ = 0.03f;
      activeDir_ = 1;
    } else {
      activeX_ = 0.97f - activeW_;
      activeDir_ = -1;
    }
  }

  void spawnSlice(float sx, float sw, float floorY) {
    sliceActive_ = true;
    sliceX_      = sx;
    sliceW_      = sw;
    sliceFloorY_ = floorY;
    sliceVy_     = 1.2f;
  }

  void dropActiveBlock(SystemContext& ctx) {
    const PackedLayer& prev = topLayer();
    const float prevX = q15ToFloat(prev.xQ15);
    const float prevW = q15ToFloat(prev.wQ15);

    const float diff = fabsf(activeX_ - prevX);
    if (diff <= PERFECT_TOL) {
      // Perfect drop!
      ++floorCount_;
      ++combo_;
      ++perfectCount_;
      if (combo_ > bestCombo_) bestCombo_ = combo_;

      float newX = prevX;
      float newW = prevW;
      // Combo >= 4 widens block slightly as a skill reward
      if (combo_ >= 4 && newW < INIT_BLOCK_W) {
        float grow = 0.024f;
        if (newW + grow > INIT_BLOCK_W) grow = INIT_BLOCK_W - newW;
        newX -= grow * 0.5f;
        if (newX < 0.04f) newX = 0.04f;
        if (newX + newW + grow > 0.96f) newX = 0.96f - (newW + grow);
        newW += grow;
      }

      pushLayer(newX, newW, true);
      score_ += 25u + static_cast<uint32_t>(combo_) * 15u + static_cast<uint32_t>(floorCount_);
      perfectCoins_ += (combo_ >= 3) ? 2u : 1u;
      calloutMs_  = 750;
      petCheerMs_ = 650;
      if (ctx.audio) {
        ctx.audio->play(combo_ >= 3 ? SoundEffect::GAME_WIN : SoundEffect::GAME_SCORE);
      }
      spawnActiveBlock(newW);
      return;
    }

    // Compute horizontal overlap
    const float leftEdge  = (activeX_ > prevX) ? activeX_ : prevX;
    const float rightA    = activeX_ + activeW_;
    const float rightPrev = prevX + prevW;
    const float rightEdge = (rightA < rightPrev) ? rightA : rightPrev;
    const float overlapW  = rightEdge - leftEdge;

    if (overlapW < MIN_BLOCK_W) {
      // Missed completely or sliver too thin -> Game Over
      spawnSlice(activeX_, activeW_, static_cast<float>(floorCount_ + 1));
      triggerGameOver(ctx);
      return;
    }

    // Trim overhanging portion and animate it falling
    if (activeX_ < prevX) {
      spawnSlice(activeX_, prevX - activeX_, static_cast<float>(floorCount_ + 1));
    } else {
      spawnSlice(rightPrev, rightA - rightPrev, static_cast<float>(floorCount_ + 1));
    }

    combo_ = 0;
    ++floorCount_;
    pushLayer(leftEdge, overlapW, false);
    score_ += 10u + static_cast<uint32_t>(floorCount_);
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
    spawnActiveBlock(overlapW);
  }

  void triggerGameOver(SystemContext& ctx) {
    phase_ = STACK_OVER;
    endTimerMs_ = 0;
    uint32_t c = static_cast<uint32_t>(floorCount_ / 2u)
               + static_cast<uint32_t>(perfectCoins_)
               + static_cast<uint32_t>(bestCombo_);
    if (c == 0 && floorCount_ >= 1) c = 1;
    if (c > 250u) c = 250u;
    coinsEarned_ = static_cast<uint16_t>(c);
    isNewHigh_ = (score_ > prevHighScore_);
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
  }

  void drawTowerBlock(IRenderer& r, int16_t x, int16_t y, int16_t w, int16_t h,
                      bool altStyle, bool isPerfect) const {
    if (altStyle) {
      r.fillRect(x, y, w, h - 1, Color::ON);
      if (isPerfect && w >= 6 && h >= 4) {
        // Sparkle pip on perfect blocks
        r.drawPixel(x + w / 2, y + (h - 1) / 2, Color::OFF);
      }
    } else {
      r.drawRect(x, y, w, h - 1, Color::ON);
      if (w >= 4 && h >= 4) {
        for (int16_t px = x + 2; px < x + w - 2; px += 3) {
          r.drawPixel(px, y + (h - 1) / 2, Color::ON);
        }
      }
    }
  }

  void drawCornerPet(IRenderer& r, int16_t cx, int16_t cy, bool cheering) const {
    r.drawRoundRect(cx - 5, cy - 4, 11, 9, 2, Color::ON);
    // Tiny cat ears
    r.drawPixel(cx - 4, cy - 5, Color::ON);
    r.drawPixel(cx - 3, cy - 5, Color::ON);
    r.drawPixel(cx + 3, cy - 5, Color::ON);
    r.drawPixel(cx + 4, cy - 5, Color::ON);
    // Eyes
    if (cheering) {
      r.drawLine(cx - 3, cy - 1, cx - 2, cy - 2, Color::ON);
      r.drawLine(cx + 2, cy - 2, cx + 3, cy - 1, Color::ON);
      r.drawLine(cx - 1, cy + 2, cx + 1, cy + 2, Color::ON);
    } else {
      r.drawPixel(cx - 2, cy - 1, Color::ON);
      r.drawPixel(cx + 2, cy - 1, Color::ON);
      r.drawPixel(cx, cy + 1, Color::ON);
    }
  }
};

static_assert(sizeof(GameStackTower) <= 320, "GameStackTower static state exceeds 320 bytes");

} // namespace

IGame* getGame_StackTower() {
  static GameStackTower instance;
  return &instance;
}
