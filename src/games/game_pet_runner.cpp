#include "contracts/scene.h"
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t kMaxObstacles = 4;
constexpr uint8_t kMaxPickups   = 2;

enum class ObsKind : uint8_t {
  NONE = 0,
  CACTUS_SMALL,
  CACTUS_WIDE,
  BIRD_LOW,
  BIRD_HIGH
};

struct Obstacle {
  float x;
  float y;
  int8_t w;
  int8_t h;
  ObsKind kind;
};

struct TreatPickup {
  float x;
  float y;
  bool active;
};

class PetRunnerGame final : public IGame {
public:
  uint8_t gameId() const override { return 0; }
  const char* name() const override { return "Pet Runner"; }
  uint8_t controlSchemes() const override {
    return CTRL_TOUCH_2BTN | CTRL_SHAKE_SWING;
  }
  const char* controlHint() const override { return "L/R:Jump Duck:HoldL"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : static_cast<int16_t>(DISPLAY_W);
    h_ = ctx.renderer ? ctx.renderer->height() : static_cast<int16_t>(DISPLAY_H);
    if (w_ < 32) w_ = static_cast<int16_t>(DISPLAY_W);
    if (h_ < 24) h_ = static_cast<int16_t>(DISPLAY_H);

    groundY_ = static_cast<int16_t>(h_ - ((h_ / 9) > 5 ? (h_ / 9) : 5));
    petW_ = static_cast<int8_t>((w_ / 13) > 7 ? (w_ / 13) : 7);
    petStandH_ = static_cast<int8_t>((h_ / 5) > 9 ? (h_ / 5) : 9);
    petDuckH_ = static_cast<int8_t>((h_ / 8) > 6 ? (h_ / 8) : 6);

    petY_ = static_cast<float>(groundY_);
    petVy_ = 0.0f;
    speed_ = static_cast<float>(w_) * 0.56f;
    distAccum_ = 0.0f;
    groundScroll_ = 0.0f;

    score_ = 0;
    prevHigh_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g00", 0) : 0;
    bonusCoins_ = 0;

    spawnDist_ = static_cast<float>(w_) * 0.85f;
    animMs_ = 0;
    coyoteMs_ = 0;
    jumpBufMs_ = 0;
    leftHoldMs_ = 0;
    shakeCdMs_ = 0;
    dyingMs_ = 0;

    onGround_ = true;
    ducking_ = false;
    dying_ = false;
    finished_ = false;
    prevLHeld_ = false;
    prevRHeld_ = false;
    rConsumed_ = false;
    lConsumed_ = false;

    for (uint8_t i = 0; i < kMaxObstacles; ++i) {
      obs_[i].kind = ObsKind::NONE;
    }
    for (uint8_t i = 0; i < kMaxPickups; ++i) {
      pickups_[i].active = false;
    }

    // Mix deterministic non-zero PRNG seed
    uint32_t s = 0x5A3C91E7u ^ (static_cast<uint32_t>(w_) << 16) ^ prevHigh_;
    if (ctx.pet) {
      s ^= ctx.pet->state().xp * 2654435761u;
      s ^= ctx.pet->state().coins * 40503u;
    }
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      s ^= static_cast<uint32_t>(fabsf(snap.axG * 10000.0f)) * 1664525u;
    }
    rng_ = (s == 0) ? 0x13579BDFu : (s ^ (++bootCount_ * 0x9E3779B9u));
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_ || dying_) return;
    rng_ ^= (ev.timestampMs * 2654435761u) + 1u;

    if (ev.type == EventType::INPUT_GESTURE) {
      InputGesture g = ev.data.input.gesture;
      if (g == InputGesture::TAP_R || g == InputGesture::DOUBLE_TAP_R ||
          g == InputGesture::CHORD_BOTH || g == InputGesture::SWIPE_L_TO_R) {
        if (rConsumed_) {
          rConsumed_ = false;
        } else {
          queueJump(ctx);
        }
      } else if (g == InputGesture::TAP_L || g == InputGesture::DOUBLE_TAP_L) {
        if (lConsumed_) {
          lConsumed_ = false;
        } else {
          queueJump(ctx);
        }
      } else if (g == InputGesture::LONG_PRESS_R) {
        rConsumed_ = false;
      } else if (g == InputGesture::LONG_PRESS_L) {
        lConsumed_ = false;
      }
    } else if (ev.type == EventType::MOTION_GESTURE) {
      MotionGesture mg = ev.data.motion.gesture;
      if ((mg == MotionGesture::SHAKE_LIGHT || mg == MotionGesture::SHAKE_HARD ||
           mg == MotionGesture::JUMP || mg == MotionGesture::BODY_TAP_SINGLE) &&
          shakeCdMs_ == 0) {
        queueJump(ctx);
        shakeCdMs_ = 280;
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

    if (shakeCdMs_ > dtMs) shakeCdMs_ -= static_cast<uint16_t>(dtMs);
    else shakeCdMs_ = 0;

    if (jumpBufMs_ > dtMs) jumpBufMs_ -= static_cast<uint16_t>(dtMs);
    else jumpBufMs_ = 0;

    const bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    const bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;

    // Instant R press jump
    if (rHeld && !prevRHeld_) {
      queueJump(ctx);
      rConsumed_ = true;
    }
    if (!rHeld && prevRHeld_) {
      // Clear consumed flag only when gesture arrives or next press
    }

    // L press: hold (>110ms) ducks / fast-falls; quick release jumps
    if (lHeld) {
      if (leftHoldMs_ < 60000) leftHoldMs_ += static_cast<uint16_t>(dtMs);
      if (leftHoldMs_ >= 110 || !onGround_) {
        ducking_ = true;
        lConsumed_ = true;
      }
    } else {
      if (prevLHeld_ && leftHoldMs_ > 0 && leftHoldMs_ < 110) {
        queueJump(ctx);
        lConsumed_ = true;
      }
      leftHoldMs_ = 0;
      ducking_ = false;
    }

    prevLHeld_ = lHeld;
    prevRHeld_ = rHeld;

    // Direct IMU swing/hop impulse check (for snappy shake-to-jump)
    if (ctx.motion && shakeCdMs_ == 0) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        float magSq = snap.axG * snap.axG + snap.ayG * snap.ayG + snap.azG * snap.azG;
        if (magSq > 3.24f) { // > 1.8g net swing/flick
          queueJump(ctx);
          shakeCdMs_ = 300;
        }
      }
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;

    // Coyote time & buffered jump execution
    if (onGround_) {
      coyoteMs_ = 85;
    } else if (coyoteMs_ > dtMs) {
      coyoteMs_ -= static_cast<uint16_t>(dtMs);
    } else {
      coyoteMs_ = 0;
    }

    if (jumpBufMs_ > 0 && coyoteMs_ > 0) {
      petVy_ = -static_cast<float>(h_) * 2.58f;
      onGround_ = false;
      ducking_ = false;
      coyoteMs_ = 0;
      jumpBufMs_ = 0;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
    }

    // Vertical physics with variable jump height & fast-fall
    if (!onGround_) {
      float grav = static_cast<float>(h_) * 7.4f;
      if (petVy_ < 0.0f && rHeld) {
        grav *= 0.66f; // Higher jump when holding R
      } else if (ducking_) {
        grav *= 2.15f; // Fast-fall when holding L in mid-air
      }
      petVy_ += grav * dt;
      petY_ += petVy_ * dt;
      if (petY_ >= static_cast<float>(groundY_)) {
        petY_ = static_cast<float>(groundY_);
        petVy_ = 0.0f;
        onGround_ = true;
      }
    }

    // Speed & score progression
    float targetMaxSpeed = static_cast<float>(w_) * 1.28f;
    float baseSpeed = static_cast<float>(w_) * 0.56f;
    speed_ = baseSpeed + static_cast<float>(score_) * (static_cast<float>(w_) * 0.00055f);
    if (speed_ > targetMaxSpeed) speed_ = targetMaxSpeed;

    float dx = speed_ * dt;
    groundScroll_ += dx;
    if (groundScroll_ >= static_cast<float>(w_)) {
      groundScroll_ -= static_cast<float>(w_);
    }

    distAccum_ += dx;
    float pxPerPoint = static_cast<float>(w_) * 0.042f;
    if (pxPerPoint < 2.0f) pxPerPoint = 2.0f;
    while (distAccum_ >= pxPerPoint) {
      distAccum_ -= pxPerPoint;
      score_ += 1;
    }

    // Spawn obstacles
    spawnDist_ -= dx;
    if (spawnDist_ <= 0.0f) {
      spawnObstacle();
      float minGap = speed_ * 0.56f + static_cast<float>(w_) * 0.18f;
      float extraGap = static_cast<float>(nextRand() % 100u) * 0.01f * (static_cast<float>(w_) * 0.42f);
      spawnDist_ = minGap + extraGap;
    }

    // Pet hitbox (slightly forgiving inset for good arcade feel)
    const int16_t petX = static_cast<int16_t>(w_ / 6);
    const int16_t curH = (ducking_ && onGround_) ? petDuckH_ : petStandH_;
    const float pLeft   = static_cast<float>(petX) + 1.5f;
    const float pRight  = static_cast<float>(petX + petW_) - 1.5f;
    const float pBottom = petY_ - 1.0f;
    const float pTop    = petY_ - static_cast<float>(curH) + 1.5f;

    // Update obstacles & collision
    for (uint8_t i = 0; i < kMaxObstacles; ++i) {
      Obstacle& o = obs_[i];
      if (o.kind == ObsKind::NONE) continue;
      float moveMult = (o.kind == ObsKind::BIRD_LOW || o.kind == ObsKind::BIRD_HIGH) ? 1.12f : 1.0f;
      o.x -= dx * moveMult;
      if (o.x + static_cast<float>(o.w) < -4.0f) {
        o.kind = ObsKind::NONE;
        continue;
      }

      float oLeft   = o.x + 1.0f;
      float oRight  = o.x + static_cast<float>(o.w) - 1.0f;
      float oTop    = o.y + 1.0f;
      float oBottom = o.y + static_cast<float>(o.h) - 1.0f;

      if (pRight > oLeft && pLeft < oRight && pBottom > oTop && pTop < oBottom) {
        dying_ = true;
        dyingMs_ = 420;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
        return;
      }
    }

    // Update collectible treats
    const float pickR = static_cast<float>((h_ / 18) > 3 ? (h_ / 18) : 3);
    for (uint8_t i = 0; i < kMaxPickups; ++i) {
      TreatPickup& t = pickups_[i];
      if (!t.active) continue;
      t.x -= dx;
      if (t.x < -6.0f) {
        t.active = false;
        continue;
      }
      if (pRight > (t.x - pickR) && pLeft < (t.x + pickR) &&
          pBottom > (t.y - pickR) && pTop < (t.y + pickR)) {
        t.active = false;
        score_ += 25;
        bonusCoins_ += 1;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
      }
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    const int16_t w = r.width();
    const int16_t h = r.height();
    r.clear(Color::OFF);

    // Subtle parallax clouds
    int16_t cloudY1 = static_cast<int16_t>(h / 5);
    int16_t cloudY2 = static_cast<int16_t>(h / 3);
    int16_t c1x = static_cast<int16_t>(w - (static_cast<int32_t>(groundScroll_ * 0.25f) % (w + 18)));
    int16_t c2x = static_cast<int16_t>(w - (static_cast<int32_t>(groundScroll_ * 0.25f + w * 0.55f) % (w + 18)));
    drawCloud(r, c1x, cloudY1);
    drawCloud(r, c2x, cloudY2);

    // Ground line & scrolling pebbles
    r.drawLine(0, groundY_, w - 1, groundY_, Color::ON);
    int16_t step = static_cast<int16_t>((w / 10) > 8 ? (w / 10) : 8);
    int16_t offset = static_cast<int16_t>(groundScroll_) % step;
    for (int16_t x = -offset; x < w; x += step) {
      r.drawLine(x, groundY_ + 2, x + 2, groundY_ + 2, Color::ON);
      if ((x + offset) % (step * 2) == 0) {
        r.drawPixel(x + 4, groundY_ + 4, Color::ON);
      }
    }

    // Draw treats
    for (uint8_t i = 0; i < kMaxPickups; ++i) {
      if (!pickups_[i].active) continue;
      int16_t tx = static_cast<int16_t>(pickups_[i].x);
      int16_t ty = static_cast<int16_t>(pickups_[i].y);
      bool pulse = ((animMs_ / 160u) & 1u) != 0;
      r.drawCircle(tx, ty, 3, Color::ON);
      if (pulse) {
        r.drawPixel(tx, ty, Color::ON);
      } else {
        r.drawLine(tx, ty - 1, tx, ty + 1, Color::ON);
      }
    }

    // Draw obstacles
    const bool wingUp = ((animMs_ / 140u) & 1u) != 0;
    for (uint8_t i = 0; i < kMaxObstacles; ++i) {
      const Obstacle& o = obs_[i];
      if (o.kind == ObsKind::NONE) continue;
      int16_t ox = static_cast<int16_t>(o.x);
      int16_t oy = static_cast<int16_t>(o.y);
      if (o.kind == ObsKind::CACTUS_SMALL) {
        drawCactus(r, ox, oy, o.w, o.h, false);
      } else if (o.kind == ObsKind::CACTUS_WIDE) {
        drawCactus(r, ox, oy, o.w, o.h, true);
      } else {
        drawBird(r, ox, oy, o.w, o.h, wingUp);
      }
    }

    // Draw pet
    PetSpecies species = ctx.pet ? ctx.pet->state().species : PetSpecies::CAT;
    const int16_t petX = static_cast<int16_t>(w / 6);
    const int16_t petBottom = static_cast<int16_t>(petY_);
    const bool blinkDie = dying_ && (((dyingMs_ / 70u) & 1u) == 0);
    if (!blinkDie) {
      drawPet(r, petX, petBottom, species);
    }

    // Top HUD
    char buf[20];
    snprintf(buf, sizeof(buf), "%05lu", static_cast<unsigned long>(score_));
    r.drawText(2, 1, buf, 1, Color::ON);

    if (prevHigh_ > 0) {
      snprintf(buf, sizeof(buf), "HI:%lu", static_cast<unsigned long>(prevHigh_));
      int16_t hiX = static_cast<int16_t>(w - static_cast<int16_t>(strlen(buf)) * 6 - 2);
      if (hiX > w / 2) {
        r.drawText(hiX, 1, buf, 1, Color::ON);
      }
    }
  }

  void exit(SystemContext& /*ctx*/) override {}

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    uint16_t coins = static_cast<uint16_t>(score_ / 35u) + bonusCoins_;
    if (coins == 0 && score_ >= 15u) coins = 1;
    if (coins > 500u) coins = 500u;
    return GameScoreResult{ score_, coins, score_ > prevHigh_ };
  }

private:
  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = (x == 0) ? 0xACE1u : x;
    return rng_;
  }

  void queueJump(SystemContext& /*ctx*/) {
    jumpBufMs_ = 110;
  }

  void spawnObstacle() {
    int8_t slot = -1;
    for (uint8_t i = 0; i < kMaxObstacles; ++i) {
      if (obs_[i].kind == ObsKind::NONE) {
        slot = static_cast<int8_t>(i);
        break;
      }
    }
    if (slot < 0) return;

    Obstacle& o = obs_[slot];
    o.x = static_cast<float>(w_ + 4);
    uint32_t r = nextRand() % 100u;

    if (score_ >= 100 && r < 24u) {
      // Swooping bird at head height: duck under or jump over
      o.kind = ObsKind::BIRD_LOW;
      o.w = static_cast<int8_t>((w_ / 12) > 9 ? (w_ / 12) : 9);
      o.h = static_cast<int8_t>((h_ / 10) > 6 ? (h_ / 10) : 6);
      o.y = static_cast<float>(groundY_ - petDuckH_ - o.h - 2);
    } else if (score_ >= 220 && r < 38u) {
      // High bird: run or duck under, punishes mindless jumping
      o.kind = ObsKind::BIRD_HIGH;
      o.w = static_cast<int8_t>((w_ / 12) > 9 ? (w_ / 12) : 9);
      o.h = static_cast<int8_t>((h_ / 10) > 6 ? (h_ / 10) : 6);
      o.y = static_cast<float>(groundY_ - petStandH_ - o.h - 5);
    } else if (r < 68u) {
      // Wide cactus cluster
      o.kind = ObsKind::CACTUS_WIDE;
      o.w = static_cast<int8_t>((w_ / 11) > 10 ? (w_ / 11) : 10);
      o.h = static_cast<int8_t>((h_ / 5) > 10 ? (h_ / 5) : 10);
      o.y = static_cast<float>(groundY_ - o.h);
    } else {
      // Tall single cactus
      o.kind = ObsKind::CACTUS_SMALL;
      o.w = static_cast<int8_t>((w_ / 18) > 6 ? (w_ / 18) : 6);
      o.h = static_cast<int8_t>((h_ / 4) > 12 ? (h_ / 4) : 12);
      o.y = static_cast<float>(groundY_ - o.h);
    }

    // 35% chance to spawn a collectible treat along the safe line
    if ((nextRand() % 100u) < 35u) {
      for (uint8_t i = 0; i < kMaxPickups; ++i) {
        if (!pickups_[i].active) {
          pickups_[i].active = true;
          pickups_[i].x = o.x + static_cast<float>(o.w) * 0.5f;
          if (o.kind == ObsKind::BIRD_LOW) {
            pickups_[i].y = static_cast<float>(groundY_ - 4);
          } else {
            pickups_[i].y = o.y - static_cast<float>((h_ / 6) > 8 ? (h_ / 6) : 8);
          }
          break;
        }
      }
    }
  }

  void drawCloud(IRenderer& r, int16_t x, int16_t y) const {
    r.drawLine(x + 2, y, x + 7, y, Color::ON);
    r.drawLine(x, y + 2, x + 10, y + 2, Color::ON);
    r.drawPixel(x + 1, y + 1, Color::ON);
    r.drawPixel(x + 8, y + 1, Color::ON);
  }

  void drawCactus(IRenderer& r, int16_t x, int16_t y, int8_t w, int8_t h, bool wide) const {
    int16_t mid = x + w / 2;
    r.fillRect(mid - 1, y, 3, h, Color::ON);
    // Left arm
    int16_t armY = y + h / 3;
    r.drawLine(x, armY, mid - 1, armY + 2, Color::ON);
    r.drawLine(x, armY - 2, x, armY, Color::ON);
    // Right arm
    r.drawLine(mid + 1, armY + 1, x + w - 1, armY - 1, Color::ON);
    r.drawLine(x + w - 1, armY - 3, x + w - 1, armY - 1, Color::ON);
    if (wide) {
      r.fillRect(x + 1, y + h / 3, 2, h - h / 3, Color::ON);
      r.fillRect(x + w - 3, y + h / 4, 2, h - h / 4, Color::ON);
    }
  }

  void drawBird(IRenderer& r, int16_t x, int16_t y, int8_t w, int8_t h, bool wingUp) const {
    int16_t cy = y + h / 2;
    // Beak & body
    r.fillRect(x + 2, cy - 1, w - 3, 3, Color::ON);
    r.drawLine(x, cy, x + 2, cy, Color::ON);
    r.drawPixel(x + 3, cy - 1, Color::OFF); // Eye
    // Flapping wing
    int16_t wx = x + w / 2;
    if (wingUp) {
      r.fillTriangle(wx - 2, cy - 1, wx + 2, cy - 1, wx, y, Color::ON);
    } else {
      r.fillTriangle(wx - 2, cy + 1, wx + 2, cy + 1, wx, y + h - 1, Color::ON);
    }
  }

  void drawPet(IRenderer& r, int16_t x, int16_t bottomY, PetSpecies species) const {
    const bool isDuck = (ducking_ && onGround_);
    const int16_t ph = isDuck ? petDuckH_ : petStandH_;
    const int16_t pw = isDuck ? static_cast<int16_t>(petW_ + 2) : petW_;
    const int16_t topY = bottomY - ph;

    // Body
    r.fillRoundRect(x, topY + 2, pw, ph - 4, 2, Color::ON);

    // Species ears/crest
    if (species == PetSpecies::BUNNY) {
      r.drawLine(x + 2, topY - 1, x + 2, topY + 2, Color::ON);
      r.drawLine(x + pw - 3, topY - 1, x + pw - 3, topY + 2, Color::ON);
    } else if (species == PetSpecies::MOCHI_BOT) {
      r.drawLine(x + pw / 2, topY, x + pw / 2, topY + 2, Color::ON);
      r.drawPixel(x + pw / 2, topY - 1, Color::ON);
    } else {
      r.fillTriangle(x + 1, topY + 2, x + 3, topY + 2, x + 2, topY, Color::ON);
      r.fillTriangle(x + pw - 4, topY + 2, x + pw - 2, topY + 2, x + pw - 3, topY, Color::ON);
    }

    // Face eye (cutout)
    int16_t ex = x + pw - 3;
    int16_t ey = topY + 4;
    if (dying_) {
      r.drawPixel(ex - 1, ey - 1, Color::OFF);
      r.drawPixel(ex, ey, Color::OFF);
      r.drawPixel(ex - 1, ey + 1, Color::OFF);
    } else {
      r.fillRect(ex - 1, ey, 2, 2, Color::OFF);
    }

    // Animated legs
    if (onGround_) {
      bool stride = ((animMs_ / 90u) & 1u) != 0;
      int16_t leg1 = stride ? 2 : 0;
      int16_t leg2 = stride ? 0 : 2;
      r.drawLine(x + 2, bottomY - 2, x + 2, bottomY - leg1, Color::ON);
      r.drawLine(x + pw - 3, bottomY - 2, x + pw - 3, bottomY - leg2, Color::ON);
    } else {
      // Tucked jump legs
      r.drawLine(x + 2, bottomY - 2, x + 1, bottomY - 1, Color::ON);
      r.drawLine(x + pw - 3, bottomY - 2, x + pw - 2, bottomY - 1, Color::ON);
    }
  }

  Obstacle obs_[kMaxObstacles]{};
  TreatPickup pickups_[kMaxPickups]{};
  uint32_t score_ = 0;
  uint32_t prevHigh_ = 0;
  uint32_t rng_ = 1;
  float petY_ = 0.0f;
  float petVy_ = 0.0f;
  float speed_ = 0.0f;
  float distAccum_ = 0.0f;
  float groundScroll_ = 0.0f;
  float spawnDist_ = 0.0f;
  int16_t w_ = 0;
  int16_t h_ = 0;
  int16_t groundY_ = 0;
  uint16_t bonusCoins_ = 0;
  uint16_t animMs_ = 0;
  uint16_t coyoteMs_ = 0;
  uint16_t jumpBufMs_ = 0;
  uint16_t leftHoldMs_ = 0;
  uint16_t shakeCdMs_ = 0;
  uint16_t dyingMs_ = 0;
  int8_t petW_ = 0;
  int8_t petStandH_ = 0;
  int8_t petDuckH_ = 0;
  bool onGround_ = true;
  bool ducking_ = false;
  bool dying_ = false;
  bool finished_ = false;
  bool prevLHeld_ = false;
  bool prevRHeld_ = false;
  bool rConsumed_ = false;
  bool lConsumed_ = false;

  static uint32_t bootCount_;
};

uint32_t PetRunnerGame::bootCount_ = 0;

static_assert(sizeof(PetRunnerGame) <= 256, "PetRunnerGame exceeds 256-byte static state budget");

PetRunnerGame g_petRunner;

} // namespace

IGame* getGame_PetRunner() {
  return &g_petRunner;
}
