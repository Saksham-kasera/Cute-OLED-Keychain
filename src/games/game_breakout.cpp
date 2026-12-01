#include "contracts/scene.h"
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t kBrickCols = 8;
constexpr uint8_t kBrickRows = 4;
constexpr uint8_t kTotalBricks = kBrickCols * kBrickRows;
static_assert(kTotalBricks <= 32, "Total bricks must fit in uint32_t bitmask");

class BreakoutGame final : public IGame {
public:
  uint8_t gameId() const override { return 3; }
  const char* name() const override { return "Breakout"; }
  uint8_t controlSchemes() const override {
    return CTRL_TOUCH_2BTN | CTRL_TILT_X;
  }
  const char* controlHint() const override { return "L/R or Tilt Paddle"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : static_cast<int16_t>(DISPLAY_W);
    h_ = ctx.renderer ? ctx.renderer->height() : static_cast<int16_t>(DISPLAY_H);
    if (w_ < 32) w_ = static_cast<int16_t>(DISPLAY_W);
    if (h_ < 24) h_ = static_cast<int16_t>(DISPLAY_H);

    computeMetrics(w_, h_);

    score_ = 0;
    prevHigh_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g03", 0) : 0;
    level_ = 1;
    lives_ = 3;
    combo_ = 0;
    bricksBrokenLevel_ = 0;

    uint32_t s = 0x4E81C37Fu ^ (static_cast<uint32_t>(w_) << 10) ^ prevHigh_;
    if (ctx.pet) s ^= ctx.pet->state().xp * 1664525u;
    rng_ = (s == 0) ? 0x12345678u : (s ^ (++bootCount_ * 0x9E3779B9u));

    dying_ = false;
    finished_ = false;
    bannerMs_ = 0;
    dyingMs_ = 0;

    setupLevel(1);
    resetBallOnPaddle();
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_ || dying_) return;
    rng_ ^= (ev.timestampMs * 2654435761u) + 11u;

    if (ev.type == EventType::INPUT_GESTURE) {
      InputGesture g = ev.data.input.gesture;
      if (waitingServe_ && bannerMs_ == 0 &&
          (g == InputGesture::TAP_L || g == InputGesture::TAP_R ||
           g == InputGesture::CHORD_BOTH)) {
        launchBall(ctx);
      } else if (g == InputGesture::TAP_L) {
        nudgePaddle(-static_cast<float>(w_) * 0.055f);
      } else if (g == InputGesture::TAP_R) {
        nudgePaddle(static_cast<float>(w_) * 0.055f);
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 40) dtMs = 40;
    if (dtMs == 0) return;

    if (dying_) {
      if (dyingMs_ <= dtMs) {
        dyingMs_ = 0;
        finished_ = true;
      } else {
        dyingMs_ -= static_cast<uint16_t>(dtMs);
      }
      return;
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;

    // Smooth paddle control: Touch hold takes priority, else IMU roll tilt
    const bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    const bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;
    const float paddleSpeed = static_cast<float>(w_) * 0.92f;

    if (lHeld && !rHeld) {
      paddleX_ -= paddleSpeed * dt;
    } else if (rHeld && !lHeld) {
      paddleX_ += paddleSpeed * dt;
    } else if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        float roll = snap.rollDeg;
        if (fabsf(roll) > 6.5f) {
          float sign = (roll > 0.0f) ? 1.0f : -1.0f;
          float mag = (fabsf(roll) - 6.5f) / 22.0f;
          if (mag > 1.0f) mag = 1.0f;
          paddleX_ += sign * mag * paddleSpeed * 1.15f * dt;
        }
      }
    }
    clampPaddle();

    // Level transition banner pause
    if (bannerMs_ > 0) {
      if (bannerMs_ <= dtMs) bannerMs_ = 0;
      else bannerMs_ -= static_cast<uint16_t>(dtMs);
      keepBallOnPaddle();
      return;
    }

    // Serve state
    if (waitingServe_) {
      keepBallOnPaddle();
      if (serveMs_ <= dtMs) {
        launchBall(ctx);
      } else {
        serveMs_ -= static_cast<uint16_t>(dtMs);
      }
      return;
    }

    // Sub-stepped ball movement to eliminate tunneling at high speeds
    prevBallX_ = ballX_;
    prevBallY_ = ballY_;
    constexpr uint8_t kSubSteps = 2;
    const float subDt = dt / static_cast<float>(kSubSteps);

    for (uint8_t step = 0; step < kSubSteps; ++step) {
      ballX_ += ballVx_ * subDt;
      ballY_ += ballVy_ * subDt;

      // Left / Right walls
      if (ballX_ - static_cast<float>(ballR_) <= 1.0f) {
        ballX_ = 1.0f + static_cast<float>(ballR_);
        if (ballVx_ < 0.0f) ballVx_ = -ballVx_;
      } else if (ballX_ + static_cast<float>(ballR_) >= static_cast<float>(w_ - 2)) {
        ballX_ = static_cast<float>(w_ - 2) - static_cast<float>(ballR_);
        if (ballVx_ > 0.0f) ballVx_ = -ballVx_;
      }

      // Top ceiling (below HUD divider)
      float ceilingY = static_cast<float>(hudH_ + 1);
      if (ballY_ - static_cast<float>(ballR_) <= ceilingY) {
        ballY_ = ceilingY + static_cast<float>(ballR_);
        if (ballVy_ < 0.0f) ballVy_ = -ballVy_;
      }

      // Paddle collision
      if (ballVy_ > 0.0f) {
        float padTop = static_cast<float>(paddleY_);
        float padBot = static_cast<float>(paddleY_ + paddleH_ + 2);
        if (ballY_ + static_cast<float>(ballR_) >= padTop &&
            ballY_ - static_cast<float>(ballR_) <= padBot &&
            ballX_ + static_cast<float>(ballR_) >= paddleX_ - 1.0f &&
            ballX_ - static_cast<float>(ballR_) <= paddleX_ + static_cast<float>(paddleW_) + 1.0f) {
          float center = paddleX_ + static_cast<float>(paddleW_) * 0.5f;
          float rel = (ballX_ - center) / (static_cast<float>(paddleW_) * 0.5f);
          if (rel < -1.0f) rel = -1.0f;
          if (rel > 1.0f) rel = 1.0f;

          // Map hit offset to [-62..+62] deg from vertical
          float angleRad = rel * 1.08f;
          float spd = currentBallSpeed();
          ballVx_ = sinf(angleRad) * spd;
          ballVy_ = -cosf(angleRad) * spd;
          ballY_ = padTop - static_cast<float>(ballR_) - 0.5f;
          combo_ = 0;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
        }
      }

      // Brick collisions
      if (checkBrickCollisions(ctx)) {
        // Check if entire level cleared!
        if (brickAlive_ == 0u) {
          score_ += 50u * static_cast<uint32_t>(level_);
          level_ = (level_ < 9u) ? static_cast<uint8_t>(level_ + 1u) : 9u;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
          setupLevel(level_);
          resetBallOnPaddle();
          bannerMs_ = 900;
          return;
        }
      }

      // Bottom miss
      if (ballY_ - static_cast<float>(ballR_) > static_cast<float>(h_ + 2)) {
        if (lives_ > 1u) {
          lives_ -= 1u;
          combo_ = 0;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
          resetBallOnPaddle();
          return;
        } else {
          lives_ = 0;
          dying_ = true;
          dyingMs_ = 420;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
          return;
        }
      }
    }
  }

  void draw(SystemContext& /*ctx*/, IRenderer& r) override {
    const int16_t w = r.width();
    const int16_t h = r.height();
    if (w != w_ || h != h_) {
      w_ = w;
      h_ = h;
      computeMetrics(w, h);
    }

    r.clear(Color::OFF);

    // Top HUD strip
    char buf[16];
    snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score_));
    r.drawText(2, 0, buf, 1, Color::ON);

    snprintf(buf, sizeof(buf), "L%u", static_cast<unsigned>(level_));
    r.drawTextCentered(0, buf, 1, Color::ON);

    // Mini life pips (cute paw/heart dots) on top-right
    for (uint8_t i = 0; i < lives_; ++i) {
      int16_t lx = static_cast<int16_t>(w - 4 - i * 6);
      r.fillRect(lx - 1, 2, 3, 3, Color::ON);
      r.drawPixel(lx, 5, Color::ON);
    }

    // Playfield frame (top + left + right)
    r.drawLine(0, hudH_, w - 1, hudH_, Color::ON);
    r.drawLine(0, hudH_, 0, h - 1, Color::ON);
    r.drawLine(w - 1, hudH_, w - 1, h - 1, Color::ON);

    // Draw bricks
    for (uint8_t row = 0; row < kBrickRows; ++row) {
      for (uint8_t col = 0; col < kBrickCols; ++col) {
        uint8_t idx = static_cast<uint8_t>(row * kBrickCols + col);
        uint32_t bit = (1u << idx);
        if ((brickAlive_ & bit) == 0u) continue;

        int16_t bx = static_cast<int16_t>(brickStartX_ + col * (brickW_ + 1));
        int16_t by = static_cast<int16_t>(brickStartY_ + row * (brickH_ + 1));
        bool armored = (brickArmor_ & bit) != 0u;

        if (armored) {
          // 2-hit armored brick: crisp hollow frame + inner bar
          r.drawRect(bx, by, brickW_, brickH_, Color::ON);
          if (brickH_ >= 4 && brickW_ >= 6) {
            r.drawLine(bx + 2, by + brickH_ / 2, bx + brickW_ - 3, by + brickH_ / 2, Color::ON);
          }
        } else {
          // Standard brick: solid filled block with subtle top-left bevel
          r.fillRect(bx, by, brickW_, brickH_, Color::ON);
          if (brickW_ >= 5 && brickH_ >= 3) {
            r.drawPixel(bx + brickW_ - 1, by + brickH_ - 1, Color::OFF);
          }
        }
      }
    }

    // Draw pet-themed paddle (rounded bar + cute tiny ear nubs)
    int16_t px = static_cast<int16_t>(paddleX_);
    r.fillRoundRect(px, paddleY_, paddleW_, paddleH_, 1, Color::ON);
    r.drawPixel(px + 2, paddleY_ - 1, Color::ON);
    r.drawPixel(px + paddleW_ - 3, paddleY_ - 1, Color::ON);

    // Draw ball + tiny motion trail
    if (!dying_ || (((dyingMs_ / 70u) & 1u) != 0)) {
      if (!waitingServe_) {
        r.drawPixel(static_cast<int16_t>(prevBallX_), static_cast<int16_t>(prevBallY_), Color::ON);
      }
      r.fillCircle(static_cast<int16_t>(ballX_), static_cast<int16_t>(ballY_), ballR_, Color::ON);
    }

    // Level banner overlay
    if (bannerMs_ > 0) {
      int16_t by = static_cast<int16_t>(h / 2 - 5);
      int16_t bw = static_cast<int16_t>(w / 2);
      int16_t bx = static_cast<int16_t>((w - bw) / 2);
      r.fillRect(bx, by, bw, 11, Color::OFF);
      r.drawRect(bx, by, bw, 11, Color::ON);
      snprintf(buf, sizeof(buf), "LEVEL %u", static_cast<unsigned>(level_));
      r.drawTextCentered(by + 2, buf, 1, Color::ON);
    }
  }

  void exit(SystemContext& /*ctx*/) override {}

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    uint16_t coins = static_cast<uint16_t>(score_ / 15u);
    if (coins == 0 && score_ >= 10u) coins = 1;
    if (coins > 500u) coins = 500u;
    return GameScoreResult{ score_, coins, score_ > prevHigh_ };
  }

private:
  void computeMetrics(int16_t w, int16_t h) {
    hudH_ = static_cast<int16_t>((h / 7) > 8 ? (h / 7) : 8);
    int16_t innerW = static_cast<int16_t>(w - 6);
    brickW_ = static_cast<int8_t>((innerW - (kBrickCols - 1)) / kBrickCols);
    if (brickW_ < 4) brickW_ = 4;
    brickH_ = static_cast<int8_t>((h / 15) > 3 ? (h / 15) : 3);

    int16_t totalWallW = static_cast<int16_t>(kBrickCols * brickW_ + (kBrickCols - 1));
    brickStartX_ = static_cast<int16_t>((w - totalWallW) / 2);
    brickStartY_ = static_cast<int16_t>(hudH_ + 3);

    paddleH_ = static_cast<int8_t>((h / 20) > 3 ? (h / 20) : 3);
    paddleY_ = static_cast<int16_t>(h - paddleH_ - 3);
    ballR_ = static_cast<int8_t>((h / 32) > 1 ? (h / 32) : 1);
  }

  void setupLevel(uint8_t lvl) {
    bricksBrokenLevel_ = 0;
    // Gently shrink paddle on higher levels
    float pwFrac = 0.23f - static_cast<float>(lvl - 1u) * 0.012f;
    if (pwFrac < 0.16f) pwFrac = 0.16f;
    paddleW_ = static_cast<int8_t>(static_cast<float>(w_) * pwFrac);
    if (paddleW_ < 14) paddleW_ = 14;
    paddleX_ = static_cast<float>(w_ - paddleW_) * 0.5f;

    brickAlive_ = 0u;
    brickArmor_ = 0u;

    for (uint8_t row = 0; row < kBrickRows; ++row) {
      for (uint8_t col = 0; col < kBrickCols; ++col) {
        uint8_t idx = static_cast<uint8_t>(row * kBrickCols + col);
        uint32_t bit = (1u << idx);
        bool present = true;
        bool armored = false;

        if (lvl == 1) {
          present = true;
          armored = false;
        } else if (lvl == 2) {
          present = true;
          armored = (row == 0);
        } else if (lvl == 3) {
          // Checkerboard fortress
          present = ((row + col) % 2u == 0u) || (row == 0) || (row == 2);
          armored = (row == 0) && ((col & 1u) == 0u);
        } else {
          // Higher levels: dense armored top rows
          present = !((row == 3) && (col == 0 || col == kBrickCols - 1));
          armored = (row == 0) || (row == 1 && ((col + lvl) & 1u) == 0u);
        }

        if (present) {
          brickAlive_ |= bit;
          if (armored) brickArmor_ |= bit;
        }
      }
    }
  }

  void resetBallOnPaddle() {
    waitingServe_ = true;
    serveMs_ = 950;
    keepBallOnPaddle();
    prevBallX_ = ballX_;
    prevBallY_ = ballY_;
  }

  void keepBallOnPaddle() {
    ballX_ = paddleX_ + static_cast<float>(paddleW_) * 0.5f;
    ballY_ = static_cast<float>(paddleY_ - ballR_ - 1);
  }

  void launchBall(SystemContext& ctx) {
    waitingServe_ = false;
    serveMs_ = 0;
    float spd = currentBallSpeed();
    // Slight randomized launch angle (-30..+30 deg, avoiding dead vertical)
    uint32_t r = nextRand();
    float angle = (0.28f + static_cast<float>(r % 25u) * 0.01f) * (((r & 1u) == 0u) ? 1.0f : -1.0f);
    ballVx_ = sinf(angle) * spd;
    ballVy_ = -cosf(angle) * spd;
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
  }

  float currentBallSpeed() const {
    float base = static_cast<float>(h_) * 0.96f;
    float lvlScale = 1.0f + static_cast<float>(level_ - 1u) * 0.13f;
    float brickScale = 1.0f + static_cast<float>(bricksBrokenLevel_ / 4u) * 0.025f;
    float spd = base * lvlScale * brickScale;
    float cap = static_cast<float>(h_) * 1.92f;
    return (spd > cap) ? cap : spd;
  }

  void nudgePaddle(float deltaX) {
    paddleX_ += deltaX;
    clampPaddle();
  }

  void clampPaddle() {
    float minX = 2.0f;
    float maxX = static_cast<float>(w_ - paddleW_ - 2);
    if (paddleX_ < minX) paddleX_ = minX;
    if (paddleX_ > maxX) paddleX_ = maxX;
  }

  bool checkBrickCollisions(SystemContext& ctx) {
    const float r = static_cast<float>(ballR_);
    for (uint8_t row = 0; row < kBrickRows; ++row) {
      float by = static_cast<float>(brickStartY_ + row * (brickH_ + 1));
      if (ballY_ + r < by || ballY_ - r > by + static_cast<float>(brickH_)) continue;

      for (uint8_t col = 0; col < kBrickCols; ++col) {
        uint8_t idx = static_cast<uint8_t>(row * kBrickCols + col);
        uint32_t bit = (1u << idx);
        if ((brickAlive_ & bit) == 0u) continue;

        float bx = static_cast<float>(brickStartX_ + col * (brickW_ + 1));
        float bw = static_cast<float>(brickW_);
        float bh = static_cast<float>(brickH_);

        if (ballX_ + r >= bx && ballX_ - r <= bx + bw &&
            ballY_ + r >= by && ballY_ - r <= by + bh) {
          // Determine reflection axis from minimum penetration overlap
          float overlapL = (ballX_ + r) - bx;
          float overlapR = (bx + bw) - (ballX_ - r);
          float overlapT = (ballY_ + r) - by;
          float overlapB = (by + bh) - (ballY_ - r);
          float minX = (overlapL < overlapR) ? overlapL : overlapR;
          float minY = (overlapT < overlapB) ? overlapT : overlapB;

          if (minX < minY) {
            ballVx_ = -ballVx_;
          } else {
            ballVy_ = -ballVy_;
          }

          if ((brickArmor_ & bit) != 0u) {
            brickArmor_ &= ~bit;
            score_ += 5u;
            if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
          } else {
            brickAlive_ &= ~bit;
            bricksBrokenLevel_ += 1u;
            if (combo_ < 15u) combo_ += 1u;
            score_ += 10u + static_cast<uint32_t>(combo_ * 2u);
            if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
          }
          return true;
        }
      }
    }
    return false;
  }

  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = (x == 0) ? 0x5150u : x;
    return rng_;
  }

  uint32_t brickAlive_ = 0;
  uint32_t brickArmor_ = 0;
  uint32_t score_ = 0;
  uint32_t prevHigh_ = 0;
  uint32_t rng_ = 1;
  float paddleX_ = 0.0f;
  float ballX_ = 0.0f;
  float ballY_ = 0.0f;
  float prevBallX_ = 0.0f;
  float prevBallY_ = 0.0f;
  float ballVx_ = 0.0f;
  float ballVy_ = 0.0f;
  int16_t w_ = 0;
  int16_t h_ = 0;
  int16_t hudH_ = 0;
  int16_t brickStartX_ = 0;
  int16_t brickStartY_ = 0;
  int16_t paddleY_ = 0;
  uint16_t serveMs_ = 0;
  uint16_t bannerMs_ = 0;
  uint16_t dyingMs_ = 0;
  int8_t brickW_ = 0;
  int8_t brickH_ = 0;
  int8_t paddleW_ = 0;
  int8_t paddleH_ = 0;
  int8_t ballR_ = 1;
  uint8_t level_ = 1;
  uint8_t lives_ = 3;
  uint8_t combo_ = 0;
  uint8_t bricksBrokenLevel_ = 0;
  bool waitingServe_ = true;
  bool dying_ = false;
  bool finished_ = false;

  static uint32_t bootCount_;
};

uint32_t BreakoutGame::bootCount_ = 0;

static_assert(sizeof(BreakoutGame) <= 256, "BreakoutGame exceeds 256-byte static state budget");

BreakoutGame g_breakout;

} // namespace

IGame* getGame_Breakout() {
  return &g_breakout;
}
