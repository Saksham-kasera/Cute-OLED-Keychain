#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kMazeCount = 5;
constexpr uint8_t kCols = 15;
constexpr uint8_t kRows = 7;
constexpr uint8_t kMaxTreats = 3;

struct TreatPos {
  uint8_t col;
  uint8_t row;
};

struct MazeDef {
  uint16_t rows[kRows]; // Bit (kCols - 1 - c) == 1 means wall
  uint8_t startCol;
  uint8_t startRow;
  uint8_t goalCol;
  uint8_t goalRow;
  uint8_t timeLimitSec;
  uint8_t treatCount;
  TreatPos treats[kMaxTreats];
};

// Compile-time helper to turn a 15-char ASCII row ('#' = wall) into a 15-bit mask
constexpr uint16_t MROW(const char (&s)[16]) {
  uint16_t m = 0;
  for (uint8_t c = 0; c < kCols; ++c) {
    if (s[c] == '#') {
      m |= static_cast<uint16_t>(1u << (kCols - 1 - c));
    }
  }
  return m;
}

// 5 progressively trickier verified-solvable 15x7 mazes (stored in flash)
constexpr MazeDef kMazes[kMazeCount] = {
  // Maze 1: Warmup winding path with 2 side treats
  {
    {
      MROW("###############"),
      MROW("#.....#.......#"),
      MROW("#####.#.#####.#"),
      MROW("#.....#.#...#.#"),
      MROW("#.#####.#.#.#.#"),
      MROW("#.........#...#"),
      MROW("###############")
    },
    1, 1, 13, 5, 28, 2, {{1, 5}, {9, 3}, {0, 0}}
  },
  // Maze 2: Clockwise outer spiral into inner den
  {
    {
      MROW("###############"),
      MROW("#.............#"),
      MROW("#############.#"),
      MROW("#...........#.#"),
      MROW("#.###########.#"),
      MROW("#.............#"),
      MROW("###############")
    },
    1, 1, 9, 3, 28, 3, {{13, 1}, {1, 5}, {11, 3}}
  },
  // Maze 3: Zig-zag pillars with tempting treat dead-ends
  {
    {
      MROW("###############"),
      MROW("#...#.....#...#"),
      MROW("#.#.#.###.#.#.#"),
      MROW("#.#...#.#...#.#"),
      MROW("#.#####.#####.#"),
      MROW("#.......#.....#"),
      MROW("###############")
    },
    1, 1, 13, 5, 32, 3, {{7, 3}, {9, 5}, {5, 1}}
  },
  // Maze 4: The Comb (tight vertical switchbacks)
  {
    {
      MROW("###############"),
      MROW("#.#...#...#...#"),
      MROW("#.#.#.#.#.#.###"),
      MROW("#.#.#.#.#.#...#"),
      MROW("#.#.#.#.#.###.#"),
      MROW("#...#...#.....#"),
      MROW("###############")
    },
    1, 1, 13, 1, 35, 3, {{5, 1}, {9, 5}, {13, 3}}
  },
  // Maze 5: Grand Finale twin chambers
  {
    {
      MROW("###############"),
      MROW("#...#.....#...#"),
      MROW("#.#.#.###.#.#.#"),
      MROW("#.#...#...#.#.#"),
      MROW("###.###.###.###"),
      MROW("#...#.........#"),
      MROW("###############")
    },
    1, 3, 13, 3, 38, 3, {{1, 5}, {5, 5}, {13, 5}}
  }
};

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : (v > hi ? hi : v);
}

inline bool isWallCell(uint8_t level, int16_t c, int16_t r) {
  if (c < 0 || c >= kCols || r < 0 || r >= kRows) return true;
  return (kMazes[level].rows[r] & static_cast<uint16_t>(1u << (kCols - 1 - c))) != 0;
}

class TiltMazeGame final : public IGame {
public:
  uint8_t gameId() const override { return 8; }
  const char* name() const override { return "Tilt Maze"; }
  uint8_t controlSchemes() const override { return CTRL_TILT_XY | CTRL_TOUCH_2BTN; }
  const char* controlHint() const override { return "Tilt to Roll to Goal"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : DISPLAY_W;
    h_ = ctx.renderer ? ctx.renderer->height() : DISPLAY_H;
    bestScore_ = 0;
    if (ctx.storage) {
      bestScore_ = ctx.storage->getU32(NvsNs::SCORES, "g08", 0);
    }

    score_ = 0;
    coins_ = 0;
    level_ = 0;
    elapsedMs_ = 0;
    stateTimerMs_ = 0;
    hitCooldownMs_ = 0;
    touchAxisY_ = false;
    finished_ = false;
    calibrateTilt(ctx);
    loadLevel(0);
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type == EventType::INPUT_GESTURE) {
      const InputGesture g = ev.data.input.gesture;
      if (state_ == State::GAME_OVER || state_ == State::VICTORY) {
        if (stateTimerMs_ >= 450 &&
            (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
          finished_ = true;
        }
        return;
      }
      if (state_ == State::PLAYING) {
        if (g == InputGesture::CHORD_BOTH) {
          if (imuHealthy_) {
            calibrateTilt(ctx);
          } else {
            touchAxisY_ = !touchAxisY_;
          }
          if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        } else if (g == InputGesture::DOUBLE_TAP_L || g == InputGesture::DOUBLE_TAP_R) {
          // Always allow double-tap to flip H/V axis for effortless 2-touch fallback
          touchAxisY_ = !touchAxisY_;
          if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        }
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 80) dtMs = 80;
    elapsedMs_ += dtMs;
    if (hitCooldownMs_ > dtMs) hitCooldownMs_ -= dtMs;
    else hitCooldownMs_ = 0;

    if (state_ == State::LEVEL_CLEAR) {
      stateTimerMs_ += dtMs;
      if (stateTimerMs_ >= 1000) {
        if (level_ + 1 < kMazeCount) {
          loadLevel(level_ + 1);
        } else {
          coins_ = static_cast<uint16_t>(coins_ + 5); // All-clear bonus
          state_ = State::VICTORY;
          stateTimerMs_ = 0;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
        }
      }
      return;
    }

    if (state_ == State::GAME_OVER || state_ == State::VICTORY) {
      stateTimerMs_ += dtMs;
      if (stateTimerMs_ >= 2400) {
        finished_ = true;
      }
      return;
    }

    // Countdown timer
    if (levelTimeMs_ > dtMs) {
      levelTimeMs_ -= dtMs;
    } else {
      levelTimeMs_ = 0;
      state_ = State::GAME_OVER;
      stateTimerMs_ = 0;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
      return;
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;
    float ax = 0.0f;
    float ay = 0.0f;

    // Read IMU if healthy
    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        float tx = clampF((snap.rollDeg - baseRoll_) / 25.0f, -1.0f, 1.0f);
        float ty = clampF((snap.pitchDeg - basePitch_) / 25.0f, -1.0f, 1.0f);
        if (fabsf(tx) < 0.10f) tx = 0.0f;
        if (fabsf(ty) < 0.10f) ty = 0.0f;
        ax = tx * 16.0f;
        ay = ty * 16.0f;
      }
    }

    // Graceful 2-touch fallback (also works as manual nudge anytime)
    if (ctx.input) {
      const bool left = ctx.input->isLeftHeld();
      const bool right = ctx.input->isRightHeld();
      if (left != right) {
        const float dir = left ? -1.0f : 1.0f;
        if (touchAxisY_) {
          ay = dir * 14.5f;
          if (!imuHealthy_) vx_ *= (1.0f - clampF(6.0f * dt, 0.0f, 0.6f));
        } else {
          ax = dir * 14.5f;
          if (!imuHealthy_) vy_ *= (1.0f - clampF(6.0f * dt, 0.0f, 0.6f));
        }
      }
    }

    // Integrate velocity with smooth rolling friction
    vx_ += ax * dt;
    vy_ += ay * dt;
    const float damp = 1.0f - clampF(3.0f * dt, 0.0f, 0.5f);
    vx_ *= damp;
    vy_ *= damp;

    constexpr float kMaxSpeed = 6.2f;
    vx_ = clampF(vx_, -kMaxSpeed, kMaxSpeed);
    vy_ = clampF(vy_, -kMaxSpeed, kMaxSpeed);

    // Move & resolve collisions per axis with subtle corner assist
    constexpr float kRad = 0.29f;
    bool bounced = false;

    px_ += vx_ * dt;
    if (collidesWall(px_, py_, kRad)) {
      // Try slight vertical corner nudge if moving mostly horizontally
      if (!collidesWall(px_, py_ + 0.14f, kRad)) {
        py_ += 0.14f;
      } else if (!collidesWall(px_, py_ - 0.14f, kRad)) {
        py_ -= 0.14f;
      } else {
        px_ -= vx_ * dt;
        if (fabsf(vx_) > 1.8f) bounced = true;
        vx_ = -vx_ * 0.35f;
      }
    }

    py_ += vy_ * dt;
    if (collidesWall(px_, py_, kRad)) {
      if (!collidesWall(px_ + 0.14f, py_, kRad)) {
        px_ += 0.14f;
      } else if (!collidesWall(px_ - 0.14f, py_, kRad)) {
        px_ -= 0.14f;
      } else {
        py_ -= vy_ * dt;
        if (fabsf(vy_) > 1.8f) bounced = true;
        vy_ = -vy_ * 0.35f;
      }
    }

    if (bounced && hitCooldownMs_ == 0) {
      hitCooldownMs_ = 180;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
    }

    // Collect bonus treats
    const MazeDef& m = kMazes[level_];
    for (uint8_t i = 0; i < m.treatCount; ++i) {
      if ((treatsMask_ & (1u << i)) == 0) continue;
      const float dx = px_ - (static_cast<float>(m.treats[i].col) + 0.5f);
      const float dy = py_ - (static_cast<float>(m.treats[i].row) + 0.5f);
      if (dx * dx + dy * dy < 0.30f) {
        treatsMask_ &= static_cast<uint8_t>(~(1u << i));
        score_ += 50;
        coins_ = static_cast<uint16_t>(coins_ + 1);
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
      }
    }

    // Check goal reached
    const float gdx = px_ - (static_cast<float>(m.goalCol) + 0.5f);
    const float gdy = py_ - (static_cast<float>(m.goalRow) + 0.5f);
    if (gdx * gdx + gdy * gdy < 0.28f) {
      const uint16_t secLeft = static_cast<uint16_t>((levelTimeMs_ + 999) / 1000);
      lastBonus_ = static_cast<uint16_t>(120 + level_ * 40 + secLeft * 10);
      score_ += lastBonus_;
      coins_ = static_cast<uint16_t>(coins_ + 2 + secLeft / 7);
      state_ = State::LEVEL_CLEAR;
      stateTimerMs_ = 0;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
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

    // HUD
    char buf[28];
    const uint16_t secLeft = static_cast<uint16_t>((levelTimeMs_ + 999) / 1000);
    snprintf(buf, sizeof(buf), "M%u/%u %2us %4lu",
             static_cast<unsigned>(level_ + 1),
             static_cast<unsigned>(kMazeCount),
             static_cast<unsigned>(secLeft),
             static_cast<unsigned long>(score_));
    r.drawText(1, 0, buf, 1, Color::ON);

    // Control mode badge on right of HUD
    if (imuHealthy_) {
      // Tiny tilt dot indicator
      const int16_t gx = w - 8;
      const int16_t gy = hudH / 2 - 1;
      r.drawCircle(gx, gy, 3, Color::ON);
      r.drawPixel(gx + static_cast<int16_t>(clampF(vx_ * 0.4f, -2.0f, 2.0f)),
                  gy + static_cast<int16_t>(clampF(vy_ * 0.4f, -2.0f, 2.0f)), Color::ON);
    } else {
      r.drawText(w - 13, 0, touchAxisY_ ? "UD" : "LR", 1, Color::ON);
    }
    r.drawLine(0, hudH - 1, w - 1, hudH - 1, Color::ON);

    // Compute dynamic cell layout from renderer dimensions
    const int16_t cellW = (w / kCols > 2) ? static_cast<int16_t>(w / kCols) : 2;
    const int16_t cellH = (playH / kRows > 2) ? static_cast<int16_t>(playH / kRows) : 2;
    const int16_t mazeW = cellW * kCols;
    const int16_t mazeH = cellH * kRows;
    const int16_t ox = (w - mazeW) / 2;
    const int16_t oy = hudH + (playH - mazeH) / 2;

    // Draw maze walls
    for (uint8_t row = 0; row < kRows; ++row) {
      for (uint8_t col = 0; col < kCols; ++col) {
        if (isWallCell(level_, col, row)) {
          const int16_t cx = ox + col * cellW;
          const int16_t cy = oy + row * cellH;
          r.fillRect(cx, cy, cellW, cellH, Color::ON);
          // Subtle inner bevel dot on interior walls for crisp texture
          if (cellW >= 6 && cellH >= 6 && row > 0 && row + 1 < kRows && col > 0 && col + 1 < kCols) {
            r.drawPixel(cx + cellW / 2, cy + cellH / 2, Color::OFF);
          }
        }
      }
    }

    const MazeDef& m = kMazes[level_];
    const bool blink = ((elapsedMs_ / 220) & 1u) != 0;

    // Draw bonus treats (sparkling diamonds)
    for (uint8_t i = 0; i < m.treatCount; ++i) {
      if ((treatsMask_ & (1u << i)) == 0) continue;
      const int16_t tx = ox + m.treats[i].col * cellW + cellW / 2;
      const int16_t ty = oy + m.treats[i].row * cellH + cellH / 2;
      r.drawPixel(tx, ty - 1, Color::ON);
      r.drawPixel(tx, ty + 1, Color::ON);
      r.drawPixel(tx - 1, ty, Color::ON);
      r.drawPixel(tx + 1, ty, Color::ON);
      if (blink) r.drawPixel(tx, ty, Color::ON);
    }

    // Draw goal (pulsing flag/star beacon)
    const int16_t gx = ox + m.goalCol * cellW + cellW / 2;
    const int16_t gy = oy + m.goalRow * cellH + cellH / 2;
    const int16_t gr = (cellH >= 7 && blink) ? 3 : 2;
    r.drawCircle(gx, gy, gr, Color::ON);
    r.drawPixel(gx, gy, Color::ON);

    // Draw rolling pet avatar
    const int16_t sx = ox + static_cast<int16_t>(px_ * static_cast<float>(cellW));
    const int16_t sy = oy + static_cast<int16_t>(py_ * static_cast<float>(cellH));
    const int16_t pr = (cellW < cellH ? cellW : cellH) >= 7 ? 2 : 1;
    r.fillCircle(sx, sy, pr, Color::ON);
    // Cute tiny cat ears above pet ball
    r.drawPixel(sx - pr, sy - pr, Color::ON);
    r.drawPixel(sx + pr, sy - pr, Color::ON);
    // Eyes looking slightly in movement direction
    const int16_t lookX = (vx_ > 0.8f) ? 1 : (vx_ < -0.8f ? -1 : 0);
    if (pr >= 2) {
      r.drawPixel(sx - 1 + lookX, sy, Color::OFF);
      r.drawPixel(sx + 1 + lookX, sy, Color::OFF);
    }

    // Draw axis cue around pet when in 2-touch fallback
    if (!imuHealthy_ && state_ == State::PLAYING) {
      if (touchAxisY_) {
        r.drawPixel(sx, sy - pr - 2, Color::ON);
        r.drawPixel(sx, sy + pr + 2, Color::ON);
      } else {
        r.drawPixel(sx - pr - 2, sy, Color::ON);
        r.drawPixel(sx + pr + 2, sy, Color::ON);
      }
    }

    // Banners
    if (state_ == State::LEVEL_CLEAR) {
      const int16_t bw = w - 24;
      const int16_t bh = 22;
      const int16_t bx = (w - bw) / 2;
      const int16_t by = hudH + (playH - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRect(bx, by, bw, bh, Color::ON);
      snprintf(buf, sizeof(buf), "CLEAR! +%u", static_cast<unsigned>(lastBonus_));
      r.drawTextCentered(by + 7, buf, 1, Color::ON);
    } else if (state_ == State::GAME_OVER || state_ == State::VICTORY) {
      const int16_t bw = w - 16;
      const int16_t bh = 30;
      const int16_t bx = (w - bw) / 2;
      const int16_t by = hudH + (playH - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRect(bx, by, bw, bh, Color::ON);
      r.drawTextCentered(by + 3, state_ == State::VICTORY ? "ALL MAZES WON!" : "TIME UP!", 1, Color::ON);
      snprintf(buf, sizeof(buf), "SC:%lu +%uC",
               static_cast<unsigned long>(score_),
               static_cast<unsigned>(coins_));
      r.drawTextCentered(by + 13, buf, 1, Color::ON);
      if (score_ > bestScore_) {
        r.drawTextCentered(by + 21, "NEW BEST!", 1, Color::ON);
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
  enum class State : uint8_t { PLAYING = 0, LEVEL_CLEAR, GAME_OVER, VICTORY };

  void calibrateTilt(SystemContext& ctx) {
    basePitch_ = 0.0f;
    baseRoll_ = 0.0f;
    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        basePitch_ = clampF(snap.pitchDeg, -45.0f, 45.0f);
        baseRoll_ = clampF(snap.rollDeg, -45.0f, 45.0f);
      }
    }
  }

  void loadLevel(uint8_t idx) {
    level_ = idx;
    const MazeDef& m = kMazes[level_];
    px_ = static_cast<float>(m.startCol) + 0.5f;
    py_ = static_cast<float>(m.startRow) + 0.5f;
    vx_ = 0.0f;
    vy_ = 0.0f;
    levelTimeMs_ = static_cast<uint32_t>(m.timeLimitSec) * 1000UL;
    treatsMask_ = static_cast<uint8_t>((1u << m.treatCount) - 1u);
    state_ = State::PLAYING;
    stateTimerMs_ = 0;
  }

  bool collidesWall(float cx, float cy, float rad) const {
    const int16_t minC = static_cast<int16_t>(floorf(cx - rad));
    const int16_t maxC = static_cast<int16_t>(floorf(cx + rad));
    const int16_t minR = static_cast<int16_t>(floorf(cy - rad));
    const int16_t maxR = static_cast<int16_t>(floorf(cy + rad));
    for (int16_t r = minR; r <= maxR; ++r) {
      for (int16_t c = minC; c <= maxC; ++c) {
        if (isWallCell(level_, c, r)) {
          return true;
        }
      }
    }
    return false;
  }

  int16_t w_ = DISPLAY_W;
  int16_t h_ = DISPLAY_H;
  float px_ = 1.5f;
  float py_ = 1.5f;
  float vx_ = 0.0f;
  float vy_ = 0.0f;
  float basePitch_ = 0.0f;
  float baseRoll_ = 0.0f;
  uint32_t score_ = 0;
  uint32_t bestScore_ = 0;
  uint32_t elapsedMs_ = 0;
  uint32_t levelTimeMs_ = 0;
  uint16_t stateTimerMs_ = 0;
  uint16_t hitCooldownMs_ = 0;
  uint16_t coins_ = 0;
  uint16_t lastBonus_ = 0;
  uint8_t level_ = 0;
  uint8_t treatsMask_ = 0;
  State state_ = State::PLAYING;
  bool touchAxisY_ = false;
  bool imuHealthy_ = false;
  bool finished_ = false;
};

static_assert(sizeof(TiltMazeGame) <= 320, "TiltMazeGame state exceeds 320 bytes");

TiltMazeGame s_tiltMaze;

} // namespace

IGame* getGame_TiltMaze() {
  return &s_tiltMaze;
}
