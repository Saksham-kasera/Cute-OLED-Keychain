#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kMaxPlatforms = 10;
constexpr float kViewHeight = 100.0f;   // 100 world units = playfield height
constexpr float kJumpVy = 162.0f;       // Peak apex = 162^2 / (2 * 265) = 49.5 units
constexpr float kSpringVy = 258.0f;     // Super spring launch
constexpr float kGravity = 265.0f;
constexpr float kPlatHalfW = 0.095f;    // Platform half-width in normalized [0..1] X

enum PlatType : uint8_t {
  PLAT_NORMAL = 0,
  PLAT_MOVING = 1,
  PLAT_SPRING = 2,
  PLAT_CRUMBLE = 3
};

enum PlatFlags : uint8_t {
  PFLAG_ACTIVE = 0x01,
  PFLAG_BROKEN = 0x02,
  PFLAG_TREAT  = 0x04
};

struct Platform {
  float x;       // Center in [0..1]
  float y;       // World height
  float vx;      // Horizontal speed for PLAT_MOVING
  uint8_t type;
  uint8_t flags;
};

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : (v > hi ? hi : v);
}

class DoodleJumpGame final : public IGame {
public:
  uint8_t gameId() const override { return 10; }
  const char* name() const override { return "Doodle Pet"; }
  uint8_t controlSchemes() const override { return CTRL_TILT_X | CTRL_TOUCH_2BTN; }
  const char* controlHint() const override { return "Tilt or L/R to Land"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : DISPLAY_W;
    h_ = ctx.renderer ? ctx.renderer->height() : DISPLAY_H;
    bestScore_ = 0;
    if (ctx.storage) {
      bestScore_ = ctx.storage->getU32(NvsNs::SCORES, "g10", 0);
    }

    rng_ = 0xB5297A4Du ^ (bestScore_ * 1664525u + 1013904223u);
    if (ctx.pet) rng_ ^= (ctx.pet->state().xp * 37u + 13u);
    if (ctx.motion) rng_ ^= (ctx.motion->getSnapshot().stepCount * 73u + 7u);
    if (rng_ == 0) rng_ = 0x13579BDFu;

    petX_ = 0.5f;
    petY_ = 16.0f;
    petVx_ = 0.0f;
    petVy_ = kJumpVy * 0.85f;
    camY_ = 0.0f;
    maxAlt_ = 0.0f;
    highestPlatY_ = 0.0f;
    score_ = 0;
    treatBonus_ = 0;
    treatsCaught_ = 0;
    coins_ = 0;
    elapsedMs_ = 0;
    stateTimerMs_ = 0;
    springFxMs_ = 0;
    lastWasCrumble_ = false;
    facingRight_ = true;
    state_ = State::PLAYING;
    finished_ = false;
    calibrateTilt(ctx);

    // Seed initial safe platform directly under the pet and climb upward
    plats_[0].x = 0.5f;
    plats_[0].y = 8.0f;
    plats_[0].vx = 0.0f;
    plats_[0].type = PLAT_NORMAL;
    plats_[0].flags = PFLAG_ACTIVE;
    highestPlatY_ = 8.0f;

    for (uint8_t i = 1; i < kMaxPlatforms; ++i) {
      spawnPlatformAbove(plats_[i], i < 4);
    }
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
      if (state_ == State::PLAYING && g == InputGesture::CHORD_BOTH) {
        calibrateTilt(ctx);
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 60) dtMs = 60;
    elapsedMs_ += dtMs;
    if (springFxMs_ > dtMs) springFxMs_ -= dtMs;
    else springFxMs_ = 0;

    if (state_ == State::GAME_OVER) {
      stateTimerMs_ += dtMs;
      if (stateTimerMs_ >= 2400) {
        finished_ = true;
      }
      return;
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;

    // Horizontal control: IMU roll + responsive 2-touch L/R fallback
    float targetVx = 0.0f;
    bool inputActive = false;

    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        float tx = clampF((snap.rollDeg - baseRoll_) / 22.0f, -1.0f, 1.0f);
        if (fabsf(tx) < 0.09f) tx = 0.0f;
        targetVx = tx * 1.15f;
        if (tx != 0.0f) inputActive = true;
      }
    }

    if (ctx.input) {
      const bool left = ctx.input->isLeftHeld();
      const bool right = ctx.input->isRightHeld();
      if (left != right) {
        targetVx = left ? -1.05f : 1.05f;
        inputActive = true;
      }
    }

    const float lerpRate = inputActive ? 11.0f : 6.5f;
    petVx_ += (targetVx - petVx_) * clampF(lerpRate * dt, 0.0f, 1.0f);
    if (petVx_ > 0.08f) facingRight_ = true;
    else if (petVx_ < -0.08f) facingRight_ = false;

    // Move pet & wrap horizontally across screen edges
    const float prevY = petY_;
    petX_ += petVx_ * dt;
    while (petX_ < 0.0f) petX_ += 1.0f;
    while (petX_ >= 1.0f) petX_ -= 1.0f;

    petVy_ -= kGravity * dt;
    petY_ += petVy_ * dt;

    // Update moving platforms & recycle fallen platforms
    for (uint8_t i = 0; i < kMaxPlatforms; ++i) {
      Platform& p = plats_[i];
      if ((p.flags & PFLAG_ACTIVE) == 0) continue;

      if (p.type == PLAT_MOVING) {
        p.x += p.vx * dt;
        if (p.x < kPlatHalfW + 0.02f) {
          p.x = kPlatHalfW + 0.02f;
          p.vx = fabsf(p.vx);
        } else if (p.x > 1.0f - kPlatHalfW - 0.02f) {
          p.x = 1.0f - kPlatHalfW - 0.02f;
          p.vx = -fabsf(p.vx);
        }
      }

      // Check floating sky treat pickup above platform
      if (p.flags & PFLAG_TREAT) {
        float dx = fabsf(petX_ - p.x);
        if (dx > 0.5f) dx = 1.0f - dx; // Wrap-aware distance
        const float dy = fabsf(petY_ - (p.y + 10.0f));
        if (dx < 0.085f && dy < 9.5f) {
          p.flags &= static_cast<uint8_t>(~PFLAG_TREAT);
          treatBonus_ += 25;
          treatsCaught_ = static_cast<uint16_t>(treatsCaught_ + 1);
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
        }
      }

      // One-way landing check while falling downward
      if (petVy_ < 0.0f && (p.flags & PFLAG_BROKEN) == 0) {
        if (prevY >= p.y - 2.0f && petY_ <= p.y + 3.5f) {
          float dx = fabsf(petX_ - p.x);
          if (dx > 0.5f) dx = 1.0f - dx;
          if (dx <= kPlatHalfW + 0.045f) {
            petY_ = p.y + 1.5f;
            if (p.type == PLAT_SPRING) {
              petVy_ = kSpringVy;
              springFxMs_ = 380;
              if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
            } else {
              petVy_ = kJumpVy;
              if (p.type == PLAT_CRUMBLE) {
                p.flags |= PFLAG_BROKEN;
              }
              if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
            }
          }
        }
      }

      if (p.y < camY_ - 10.0f) {
        spawnPlatformAbove(p, false);
      }
    }

    // Track altitude & smoothly scroll camera upward (never downward)
    if (petY_ > maxAlt_) {
      maxAlt_ = petY_;
    }
    const float targetCam = petY_ - kViewHeight * 0.52f;
    if (targetCam > camY_) {
      camY_ += (targetCam - camY_) * clampF(12.0f * dt, 0.0f, 1.0f);
    }

    score_ = static_cast<uint32_t>(maxAlt_ * 0.5f) + treatBonus_;

    // Check fall off bottom of screen
    if (petY_ < camY_ - 10.0f) {
      state_ = State::GAME_OVER;
      stateTimerMs_ = 0;
      uint32_t c = 1u + score_ / 45u + treatsCaught_;
      if (c > 40u) c = 40u;
      coins_ = static_cast<uint16_t>(c);
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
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

    // Subtle parallax stars/clouds in background for sense of climb
    for (uint8_t s = 0; s < 6; ++s) {
      const int16_t sx = static_cast<int16_t>(((s * 29 + 11) * w) / 173 % w);
      const float worldStar = fmodf(static_cast<float>(s) * 23.0f - camY_ * 0.35f, kViewHeight);
      const float wrapped = (worldStar < 0.0f) ? (worldStar + kViewHeight) : worldStar;
      const int16_t sy = hudH + static_cast<int16_t>((wrapped / kViewHeight) * static_cast<float>(playH));
      if (sy >= hudH && sy < h) {
        r.drawPixel(sx, sy, Color::ON);
      }
    }

    // Draw platforms
    const int16_t platHalfPx = (static_cast<int16_t>(kPlatHalfW * static_cast<float>(w)) > 4)
                                   ? static_cast<int16_t>(kPlatHalfW * static_cast<float>(w))
                                   : 4;
    for (uint8_t i = 0; i < kMaxPlatforms; ++i) {
      const Platform& p = plats_[i];
      if ((p.flags & PFLAG_ACTIVE) == 0 || (p.flags & PFLAG_BROKEN) != 0) continue;

      const int16_t py = worldToScreenY(p.y, hudH, playH);
      if (py < hudH - 2 || py > h + 2) continue;

      const int16_t px = static_cast<int16_t>(p.x * static_cast<float>(w));
      const int16_t x0 = px - platHalfPx;
      const int16_t pw = platHalfPx * 2;

      if (p.type == PLAT_CRUMBLE) {
        // Dashed crumbly platform
        for (int16_t dx = 0; dx < pw; dx += 4) {
          const int16_t seg = (dx + 2 <= pw) ? 2 : (pw - dx);
          r.fillRect(x0 + dx, py, seg, 2, Color::ON);
        }
      } else if (p.type == PLAT_MOVING) {
        r.drawRect(x0, py, pw, 3, Color::ON);
        r.drawPixel(px, py + 1, Color::ON);
      } else {
        r.fillRoundRect(x0, py, pw, 3, 1, Color::ON);
        if (p.type == PLAT_SPRING) {
          // Cute spring coil sitting on top of platform
          r.drawLine(px - 3, py - 3, px + 3, py - 3, Color::ON);
          r.drawLine(px - 2, py - 2, px + 2, py - 1, Color::ON);
          r.drawLine(px + 2, py - 2, px - 2, py - 1, Color::ON);
        }
      }

      // Draw floating sky treat star above platform
      if (p.flags & PFLAG_TREAT) {
        const int16_t ty = worldToScreenY(p.y + 10.0f, hudH, playH);
        if (ty >= hudH + 2 && ty < h - 2) {
          r.drawPixel(px, ty - 2, Color::ON);
          r.drawPixel(px, ty + 2, Color::ON);
          r.drawPixel(px - 2, ty, Color::ON);
          r.drawPixel(px + 2, ty, Color::ON);
          r.drawPixel(px, ty, Color::ON);
        }
      }
    }

    // Draw leaping pet (and wrap-around twin near screen edges!)
    const int16_t petSy = worldToScreenY(petY_, hudH, playH) - 4;
    const int16_t petSx = static_cast<int16_t>(petX_ * static_cast<float>(w));
    drawPet(r, petSx, petSy, hudH, h);
    if (petSx < 7) {
      drawPet(r, petSx + w, petSy, hudH, h);
    } else if (petSx > w - 7) {
      drawPet(r, petSx - w, petSy, hudH, h);
    }

    // Top HUD bar (drawn last with dark strip so altitude is always crisp)
    r.fillRect(0, 0, w, hudH, Color::OFF);
    char buf[28];
    snprintf(buf, sizeof(buf), "ALT:%4lu *%u",
             static_cast<unsigned long>(score_),
             static_cast<unsigned>(treatsCaught_));
    r.drawText(1, 0, buf, 1, Color::ON);
    r.drawText(w - 13, 0, imuHealthy_ ? "TL" : "2B", 1, Color::ON);
    r.drawLine(0, hudH - 1, w - 1, hudH - 1, Color::ON);

    // Game Over overlay
    if (state_ == State::GAME_OVER) {
      const int16_t bw = w - 18;
      const int16_t bh = 30;
      const int16_t bx = (w - bw) / 2;
      const int16_t by = hudH + (playH - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRect(bx, by, bw, bh, Color::ON);
      r.drawTextCentered(by + 3, "NICE JUMP!", 1, Color::ON);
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
  enum class State : uint8_t { PLAYING = 0, GAME_OVER };

  int16_t worldToScreenY(float wy, int16_t hudH, int16_t playH) const {
    const float rel = (wy - camY_) / kViewHeight;
    return static_cast<int16_t>(hudH + playH - static_cast<int16_t>(rel * static_cast<float>(playH)));
  }

  void drawPet(IRenderer& r, int16_t sx, int16_t sy, int16_t hudH, int16_t h) const {
    if (sy < hudH - 4 || sy > h + 6) return;
    // Cute round mochi-cat jumper
    r.fillCircle(sx, sy, 4, Color::ON);
    // Ears
    r.drawLine(sx - 4, sy - 2, sx - 3, sy - 6, Color::ON);
    r.drawLine(sx - 3, sy - 6, sx - 1, sy - 3, Color::ON);
    r.drawLine(sx + 4, sy - 2, sx + 3, sy - 6, Color::ON);
    r.drawLine(sx + 3, sy - 6, sx + 1, sy - 3, Color::ON);
    // Eyes facing jump direction
    const int16_t dir = facingRight_ ? 1 : -1;
    r.drawPixel(sx + dir - 1, sy - 1, Color::OFF);
    r.drawPixel(sx + dir + 2, sy - 1, Color::OFF);
    if (springFxMs_ > 0) {
      // Excited open mouth on spring boost
      r.fillRect(sx + dir, sy + 1, 2, 2, Color::OFF);
    } else {
      r.drawPixel(sx + dir, sy + 1, Color::OFF);
    }
    // Little feet stretched down when falling, tucked when rising
    if (petVy_ < 0.0f) {
      r.drawLine(sx - 2, sy + 4, sx - 2, sy + 6, Color::ON);
      r.drawLine(sx + 2, sy + 4, sx + 2, sy + 6, Color::ON);
    } else {
      r.drawPixel(sx - 2, sy + 4, Color::ON);
      r.drawPixel(sx + 2, sy + 4, Color::ON);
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

  void spawnPlatformAbove(Platform& p, bool easyStart) {
    const float diff = clampF(highestPlatY_ / 900.0f, 0.0f, 1.0f);
    const float minGap = easyStart ? 13.0f : (15.0f + diff * 8.0f);
    const float maxGap = easyStart ? 20.0f : (24.0f + diff * 12.0f); // Always <= 36 < 49.5 apex!
    const float rand01 = static_cast<float>(nextRand() & 0xFFu) / 255.0f;
    const float gap = minGap + rand01 * (maxGap - minGap);

    highestPlatY_ += gap;
    p.y = highestPlatY_;
    const float rx = static_cast<float>(nextRand() & 0xFFu) / 255.0f;
    p.x = kPlatHalfW + 0.04f + rx * (1.0f - 2.0f * (kPlatHalfW + 0.04f));
    p.vx = 0.0f;
    p.flags = PFLAG_ACTIVE;

    const uint8_t roll = static_cast<uint8_t>(nextRand() % 100u);
    if (easyStart) {
      p.type = (roll < 15) ? PLAT_SPRING : PLAT_NORMAL;
      lastWasCrumble_ = false;
    } else {
      const uint8_t moveChance = static_cast<uint8_t>(12 + static_cast<uint8_t>(diff * 26.0f));
      const uint8_t crumbleChance = lastWasCrumble_ ? 0 : static_cast<uint8_t>(8 + static_cast<uint8_t>(diff * 14.0f));
      if (roll < 11) {
        p.type = PLAT_SPRING;
        lastWasCrumble_ = false;
      } else if (roll < 11 + moveChance) {
        p.type = PLAT_MOVING;
        const float spd = 0.22f + diff * 0.28f;
        p.vx = ((nextRand() & 1u) != 0) ? spd : -spd;
        lastWasCrumble_ = false;
      } else if (roll < 11 + moveChance + crumbleChance) {
        p.type = PLAT_CRUMBLE;
        lastWasCrumble_ = true;
      } else {
        p.type = PLAT_NORMAL;
        lastWasCrumble_ = false;
      }
    }

    // Occasional collectible sky treat above non-crumble platforms
    if (p.type != PLAT_CRUMBLE && (nextRand() % 6u) == 0) {
      p.flags |= PFLAG_TREAT;
    }
  }

  Platform plats_[kMaxPlatforms];
  int16_t w_ = DISPLAY_W;
  int16_t h_ = DISPLAY_H;
  float petX_ = 0.5f;
  float petY_ = 16.0f;
  float petVx_ = 0.0f;
  float petVy_ = 0.0f;
  float camY_ = 0.0f;
  float maxAlt_ = 0.0f;
  float highestPlatY_ = 0.0f;
  float baseRoll_ = 0.0f;
  uint32_t score_ = 0;
  uint32_t bestScore_ = 0;
  uint32_t treatBonus_ = 0;
  uint32_t elapsedMs_ = 0;
  uint32_t rng_ = 1;
  uint16_t stateTimerMs_ = 0;
  uint16_t springFxMs_ = 0;
  uint16_t treatsCaught_ = 0;
  uint16_t coins_ = 0;
  State state_ = State::PLAYING;
  bool lastWasCrumble_ = false;
  bool facingRight_ = true;
  bool imuHealthy_ = false;
  bool finished_ = false;
};

static_assert(sizeof(DoodleJumpGame) <= 320, "DoodleJumpGame state exceeds 320 bytes");

DoodleJumpGame s_doodleJump;

} // namespace

IGame* getGame_DoodleJump() {
  return &s_doodleJump;
}
