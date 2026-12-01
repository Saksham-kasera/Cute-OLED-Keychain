#include "contracts/scene.h"
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t kMaxSnakeLen = 160;
constexpr uint8_t kInvalidCell = 255;

// Direction indices: 0=Right, 1=Down, 2=Left, 3=Up
constexpr int8_t kDirDx[4] = { 1, 0, -1, 0 };
constexpr int8_t kDirDy[4] = { 0, 1, 0, -1 };

class PetSnakeGame final : public IGame {
public:
  uint8_t gameId() const override { return 2; }
  const char* name() const override { return "Pet Snake"; }
  uint8_t controlSchemes() const override {
    return CTRL_TOUCH_2BTN | CTRL_TILT_XY;
  }
  const char* controlHint() const override { return "L:Left R:Right Tilt"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : static_cast<int16_t>(DISPLAY_W);
    h_ = ctx.renderer ? ctx.renderer->height() : static_cast<int16_t>(DISPLAY_H);
    if (w_ < 32) w_ = static_cast<int16_t>(DISPLAY_W);
    if (h_ < 24) h_ = static_cast<int16_t>(DISPLAY_H);

    computeGridLayout(w_, h_);

    score_ = 0;
    prevHigh_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g02", 0) : 0;
    applesEaten_ = 0;
    goldenEaten_ = 0;

    // Seed PRNG
    uint32_t s = 0x9B42E15Du ^ (static_cast<uint32_t>(cols_) << 8) ^ prevHigh_;
    if (ctx.pet) {
      s ^= ctx.pet->state().xp * 2654435761u;
    }
    rng_ = (s == 0) ? 0xCAFEBABEu : (s ^ (++bootCount_ * 0x9E3779B9u));

    // Start centered, length 3, moving Right
    uint8_t startX = static_cast<uint8_t>(cols_ / 2);
    uint8_t startY = static_cast<uint8_t>(rows_ / 2);
    if (startX < 3) startX = 3;

    headIdx_ = 2;
    len_ = 3;
    body_[0] = packCell(static_cast<uint8_t>(startX - 2), startY);
    body_[1] = packCell(static_cast<uint8_t>(startX - 1), startY);
    body_[2] = packCell(startX, startY);

    dir_ = 0;        // Right
    queuedTurn_ = 0; // -1 CCW, +1 CW
    queuedAbsDir_ = -1;
    stepAccumMs_ = 0;
    stepIntervalMs_ = 215;
    goldenTimerMs_ = 0;
    animMs_ = 0;
    dyingMs_ = 0;

    appleCell_ = kInvalidCell;
    goldenCell_ = kInvalidCell;

    dying_ = false;
    won_ = false;
    finished_ = false;
    prevLHeld_ = false;
    prevRHeld_ = false;
    lConsumed_ = false;
    rConsumed_ = false;
    touchTurnedThisStep_ = false;

    spawnApple(false);
  }

  void onEvent(SystemContext& /*ctx*/, const Event& ev) override {
    if (finished_ || dying_) return;
    rng_ ^= (ev.timestampMs * 2654435761u) + 7u;

    if (ev.type == EventType::INPUT_GESTURE) {
      InputGesture g = ev.data.input.gesture;
      if (g == InputGesture::TAP_L || g == InputGesture::DOUBLE_TAP_L) {
        if (lConsumed_) {
          lConsumed_ = false;
        } else {
          queueRelativeTurn(-1);
        }
      } else if (g == InputGesture::TAP_R || g == InputGesture::DOUBLE_TAP_R) {
        if (rConsumed_) {
          rConsumed_ = false;
        } else {
          queueRelativeTurn(+1);
        }
      } else if (g == InputGesture::LONG_PRESS_L) {
        lConsumed_ = false;
      } else if (g == InputGesture::LONG_PRESS_R) {
        rConsumed_ = false;
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 50) dtMs = 50;
    if (dtMs == 0) return;

    animMs_ += static_cast<uint16_t>(dtMs);

    if (dying_) {
      if (dyingMs_ <= dtMs) {
        dyingMs_ = 0;
        finished_ = true;
      } else {
        dyingMs_ -= static_cast<uint16_t>(dtMs);
      }
      return;
    }

    // Immediate press-edge turn for snappy arcade feel
    const bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    const bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;
    if (lHeld && !prevLHeld_) {
      queueRelativeTurn(-1);
      lConsumed_ = true;
    }
    if (rHeld && !prevRHeld_) {
      queueRelativeTurn(+1);
      rConsumed_ = true;
    }
    prevLHeld_ = lHeld;
    prevRHeld_ = rHeld;

    // Optional IMU tilt steering (CTRL_TILT_XY) when touch didn't turn this step
    if (!touchTurnedThisStep_ && ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        float ax = snap.rollDeg;
        float ay = snap.pitchDeg;
        float absX = fabsf(ax);
        float absY = fabsf(ay);
        if (absX > 24.0f || absY > 24.0f) {
          int8_t desired = -1;
          if (absX >= absY) {
            desired = (ax > 0.0f) ? 0 : 2; // Right or Left
          } else {
            desired = (ay > 0.0f) ? 1 : 3; // Down or Up
          }
          // Reject 180-degree self-reversal
          if (desired >= 0 && ((desired ^ 2) != static_cast<int8_t>(dir_))) {
            queuedAbsDir_ = desired;
          }
        }
      }
    }

    // Golden bonus apple countdown
    if (goldenCell_ != kInvalidCell) {
      if (goldenTimerMs_ <= dtMs) {
        goldenTimerMs_ = 0;
        goldenCell_ = kInvalidCell;
      } else {
        goldenTimerMs_ -= static_cast<uint16_t>(dtMs);
      }
    }

    // Grid movement step
    stepAccumMs_ += static_cast<uint16_t>(dtMs);
    if (stepAccumMs_ < stepIntervalMs_) return;
    stepAccumMs_ -= stepIntervalMs_;

    // Apply queued turn (touch priority over tilt)
    if (queuedTurn_ != 0) {
      dir_ = static_cast<uint8_t>((static_cast<int8_t>(dir_) + queuedTurn_ + 4) & 3);
      queuedTurn_ = 0;
      queuedAbsDir_ = -1;
    } else if (queuedAbsDir_ >= 0) {
      if ((queuedAbsDir_ ^ 2) != static_cast<int8_t>(dir_)) {
        dir_ = static_cast<uint8_t>(queuedAbsDir_);
      }
      queuedAbsDir_ = -1;
    }
    touchTurnedThisStep_ = false;

    uint8_t hx = 0, hy = 0;
    unpackCell(body_[headIdx_], hx, hy);
    int16_t nx = static_cast<int16_t>(hx) + kDirDx[dir_];
    int16_t ny = static_cast<int16_t>(hy) + kDirDy[dir_];

    // Wall collision
    if (nx < 0 || nx >= static_cast<int16_t>(cols_) ||
        ny < 0 || ny >= static_cast<int16_t>(rows_)) {
      triggerDeath(ctx, false);
      return;
    }

    uint8_t nextCell = packCell(static_cast<uint8_t>(nx), static_cast<uint8_t>(ny));
    bool eatApple = (nextCell == appleCell_);
    bool eatGolden = (nextCell == goldenCell_);
    bool growing = eatApple || eatGolden;

    // Self collision (tail tip vacates if not growing)
    if (isCellOccupied(nextCell, !growing)) {
      triggerDeath(ctx, false);
      return;
    }

    // Advance ring buffer
    headIdx_ = static_cast<uint8_t>((headIdx_ + 1u) % kMaxSnakeLen);
    body_[headIdx_] = nextCell;

    if (growing) {
      if (len_ < kMaxSnakeLen) {
        len_ += 1;
      }
      if (eatApple) {
        score_ += 10;
        applesEaten_ += 1;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
        // Progressive speed-up
        uint16_t target = (215u > applesEaten_ * 5u) ? static_cast<uint16_t>(215u - applesEaten_ * 5u) : 95u;
        stepIntervalMs_ = (target < 95u) ? 95u : target;

        if (len_ >= kMaxSnakeLen || len_ >= static_cast<uint8_t>(cols_ * rows_)) {
          score_ += 100;
          triggerDeath(ctx, true);
          return;
        }
        spawnApple(false);

        // Spawn golden bonus apple every 5 regular apples
        if ((applesEaten_ % 5u) == 0u && goldenCell_ == kInvalidCell) {
          spawnApple(true);
          goldenTimerMs_ = 7000;
        }
      }
      if (eatGolden) {
        score_ += 30;
        goldenEaten_ += 1;
        goldenCell_ = kInvalidCell;
        goldenTimerMs_ = 0;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
      }
    }
  }

  void draw(SystemContext& /*ctx*/, IRenderer& r) override {
    const int16_t w = r.width();
    const int16_t h = r.height();
    if (w != w_ || h != h_) {
      w_ = w;
      h_ = h;
      computeGridLayout(w, h);
    }

    r.clear(Color::OFF);

    // Top HUD strip
    char buf[20];
    snprintf(buf, sizeof(buf), "SC:%lu", static_cast<unsigned long>(score_));
    r.drawText(2, 0, buf, 1, Color::ON);

    if (goldenCell_ != kInvalidCell) {
      // Mini golden countdown bar in top-right
      int16_t barW = static_cast<int16_t>(w / 4);
      int16_t barX = static_cast<int16_t>(w - barW - 2);
      int16_t fillW = static_cast<int16_t>((static_cast<uint32_t>(barW - 2) * goldenTimerMs_) / 7000u);
      r.drawRect(barX, 1, barW, 6, Color::ON);
      if (fillW > 0) r.fillRect(barX + 1, 2, fillW, 4, Color::ON);
    } else {
      snprintf(buf, sizeof(buf), "LEN:%u", static_cast<unsigned>(len_));
      int16_t rx = static_cast<int16_t>(w - static_cast<int16_t>(strlen(buf)) * 6 - 2);
      r.drawText(rx, 0, buf, 1, Color::ON);
    }

    // Playfield border
    int16_t arenaW = static_cast<int16_t>(cols_ * cell_ + 2);
    int16_t arenaH = static_cast<int16_t>(rows_ * cell_ + 2);
    r.drawRect(originX_ - 1, originY_ - 1, arenaW, arenaH, Color::ON);

    // Draw regular treat apple
    if (appleCell_ != kInvalidCell) {
      uint8_t ax = 0, ay = 0;
      unpackCell(appleCell_, ax, ay);
      int16_t px = static_cast<int16_t>(originX_ + ax * cell_);
      int16_t py = static_cast<int16_t>(originY_ + ay * cell_);
      int16_t cx = px + cell_ / 2;
      int16_t cy = py + cell_ / 2;
      int16_t rad = static_cast<int16_t>((cell_ / 2) > 1 ? (cell_ / 2) : 1);
      r.fillCircle(cx, cy, rad, Color::ON);
      r.drawPixel(cx, py, Color::OFF); // Tiny stem notch
    }

    // Draw golden bonus apple (pulsing ring/diamond)
    if (goldenCell_ != kInvalidCell) {
      uint8_t gx = 0, gy = 0;
      unpackCell(goldenCell_, gx, gy);
      int16_t px = static_cast<int16_t>(originX_ + gx * cell_);
      int16_t py = static_cast<int16_t>(originY_ + gy * cell_);
      bool blink = ((animMs_ / 130u) & 1u) != 0;
      if (blink) {
        r.drawRect(px, py, cell_, cell_, Color::ON);
        r.drawPixel(px + cell_ / 2, py + cell_ / 2, Color::ON);
      } else {
        r.fillRect(px + 1, py + 1, cell_ - 2, cell_ - 2, Color::ON);
      }
    }

    // Draw snake (blink on crash)
    const bool hideSnake = dying_ && !won_ && (((dyingMs_ / 70u) & 1u) == 0);
    if (!hideSnake) {
      for (uint8_t i = 0; i < len_; ++i) {
        uint8_t idx = static_cast<uint8_t>((headIdx_ + kMaxSnakeLen - i) % kMaxSnakeLen);
        uint8_t cx = 0, cy = 0;
        unpackCell(body_[idx], cx, cy);
        int16_t px = static_cast<int16_t>(originX_ + cx * cell_);
        int16_t py = static_cast<int16_t>(originY_ + cy * cell_);

        if (i == 0) {
          // Cute pet head with eyes facing dir_
          r.fillRoundRect(px, py, cell_, cell_, 1, Color::ON);
          int16_t ex1 = px + 1, ey1 = py + 1;
          int16_t ex2 = px + cell_ - 2, ey2 = py + cell_ - 2;
          if (dir_ == 0) { // Right
            ex1 = px + cell_ - 2; ey1 = py + 1;
            ex2 = px + cell_ - 2; ey2 = py + cell_ - 2;
          } else if (dir_ == 2) { // Left
            ex1 = px + 1; ey1 = py + 1;
            ex2 = px + 1; ey2 = py + cell_ - 2;
          } else if (dir_ == 1) { // Down
            ex1 = px + 1; ey1 = py + cell_ - 2;
            ex2 = px + cell_ - 2; ey2 = py + cell_ - 2;
          } else { // Up
            ex1 = px + 1; ey1 = py + 1;
            ex2 = px + cell_ - 2; ey2 = py + 1;
          }
          r.drawPixel(ex1, ey1, Color::OFF);
          r.drawPixel(ex2, ey2, Color::OFF);
        } else if (i == len_ - 1 && cell_ >= 4) {
          // Tapered cute tail tip
          r.fillRect(px + 1, py + 1, cell_ - 2, cell_ - 2, Color::ON);
        } else {
          // Segmented body
          r.fillRect(px, py, cell_, cell_, Color::ON);
          if ((i & 1u) != 0 && cell_ >= 4) {
            r.drawPixel(px + cell_ / 2, py + cell_ / 2, Color::OFF);
          }
        }
      }
    }
  }

  void exit(SystemContext& /*ctx*/) override {}

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    uint16_t coins = static_cast<uint16_t>(score_ / 10u) + static_cast<uint16_t>(goldenEaten_ * 2u);
    if (won_) coins += 25u;
    if (coins > 500u) coins = 500u;
    return GameScoreResult{ score_, coins, score_ > prevHigh_ };
  }

private:
  void computeGridLayout(int16_t w, int16_t h) {
    int16_t hudH = static_cast<int16_t>((h / 7) > 9 ? (h / 7) : 9);
    int16_t availW = static_cast<int16_t>(w - 4);
    int16_t availH = static_cast<int16_t>(h - hudH - 3);

    int16_t cW = static_cast<int16_t>(availW / 20);
    int16_t cH = static_cast<int16_t>(availH / 10);
    int16_t c = (cW < cH) ? cW : cH;
    if (c < 3) c = 3;

    int16_t cols = static_cast<int16_t>(availW / c);
    int16_t rows = static_cast<int16_t>(availH / c);
    // Keep total cells <= 240 so every cell index fits in uint8_t (< 255)
    while (cols * rows > 240) {
      ++c;
      cols = static_cast<int16_t>(availW / c);
      rows = static_cast<int16_t>(availH / c);
    }
    if (cols < 6) cols = 6;
    if (rows < 5) rows = 5;

    cell_ = static_cast<uint8_t>(c);
    cols_ = static_cast<uint8_t>(cols);
    rows_ = static_cast<uint8_t>(rows);
    originX_ = static_cast<int16_t>((w - cols_ * cell_) / 2);
    originY_ = static_cast<int16_t>(hudH + (h - hudH - rows_ * cell_) / 2);
  }

  uint8_t packCell(uint8_t x, uint8_t y) const {
    return static_cast<uint8_t>(y * cols_ + x);
  }

  void unpackCell(uint8_t cell, uint8_t& x, uint8_t& y) const {
    x = static_cast<uint8_t>(cell % cols_);
    y = static_cast<uint8_t>(cell / cols_);
  }

  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = (x == 0) ? 0xD00Du : x;
    return rng_;
  }

  void queueRelativeTurn(int8_t delta) {
    queuedTurn_ = delta;
    queuedAbsDir_ = -1;
    touchTurnedThisStep_ = true;
  }

  bool isCellOccupied(uint8_t cell, bool ignoreTail) const {
    uint8_t checkCount = (ignoreTail && len_ > 0) ? static_cast<uint8_t>(len_ - 1u) : len_;
    for (uint8_t i = 0; i < checkCount; ++i) {
      uint8_t idx = static_cast<uint8_t>((headIdx_ + kMaxSnakeLen - i) % kMaxSnakeLen);
      if (body_[idx] == cell) return true;
    }
    return false;
  }

  void spawnApple(bool isGolden) {
    uint16_t total = static_cast<uint16_t>(cols_) * static_cast<uint16_t>(rows_);
    if (total == 0) return;
    uint16_t start = static_cast<uint16_t>(nextRand() % total);
    for (uint16_t k = 0; k < total; ++k) {
      uint8_t cand = static_cast<uint8_t>((start + k) % total);
      if (cand == appleCell_ || cand == goldenCell_) continue;
      if (!isCellOccupied(cand, false)) {
        if (isGolden) goldenCell_ = cand;
        else appleCell_ = cand;
        return;
      }
    }
  }

  void triggerDeath(SystemContext& ctx, bool isWin) {
    dying_ = true;
    won_ = isWin;
    dyingMs_ = 450;
    if (ctx.audio) {
      ctx.audio->play(isWin ? SoundEffect::GAME_WIN : SoundEffect::GAME_OVER);
    }
  }

  uint8_t body_[kMaxSnakeLen]{};
  uint32_t score_ = 0;
  uint32_t prevHigh_ = 0;
  uint32_t rng_ = 1;
  int16_t w_ = 0;
  int16_t h_ = 0;
  int16_t originX_ = 0;
  int16_t originY_ = 0;
  uint16_t stepAccumMs_ = 0;
  uint16_t stepIntervalMs_ = 215;
  uint16_t goldenTimerMs_ = 0;
  uint16_t animMs_ = 0;
  uint16_t dyingMs_ = 0;
  uint8_t cols_ = 0;
  uint8_t rows_ = 0;
  uint8_t cell_ = 4;
  uint8_t headIdx_ = 0;
  uint8_t len_ = 0;
  uint8_t dir_ = 0;
  uint8_t appleCell_ = kInvalidCell;
  uint8_t goldenCell_ = kInvalidCell;
  uint8_t applesEaten_ = 0;
  uint8_t goldenEaten_ = 0;
  int8_t queuedTurn_ = 0;
  int8_t queuedAbsDir_ = -1;
  bool dying_ = false;
  bool won_ = false;
  bool finished_ = false;
  bool prevLHeld_ = false;
  bool prevRHeld_ = false;
  bool lConsumed_ = false;
  bool rConsumed_ = false;
  bool touchTurnedThisStep_ = false;

  static uint32_t bootCount_;
};

uint32_t PetSnakeGame::bootCount_ = 0;

static_assert(sizeof(PetSnakeGame) <= 256, "PetSnakeGame exceeds 256-byte static state budget");

PetSnakeGame g_petSnake;

} // namespace

IGame* getGame_Snake() {
  return &g_petSnake;
}
