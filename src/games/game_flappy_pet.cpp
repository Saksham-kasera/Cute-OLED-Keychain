#include "contracts/scene.h"
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t kMaxPipes = 4;

struct Pipe {
  float x;
  int16_t gapY; // Center Y of opening
  int16_t gapH;
  bool active;
  bool scored;
};

class FlappyPetGame final : public IGame {
public:
  uint8_t gameId() const override { return 1; }
  const char* name() const override { return "Flappy Pet"; }
  uint8_t controlSchemes() const override {
    return CTRL_TOUCH_2BTN | CTRL_TILT_X;
  }
  const char* controlHint() const override { return "Tap:Flap Tilt:Glide"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : static_cast<int16_t>(DISPLAY_W);
    h_ = ctx.renderer ? ctx.renderer->height() : static_cast<int16_t>(DISPLAY_H);
    if (w_ < 32) w_ = static_cast<int16_t>(DISPLAY_W);
    if (h_ < 24) h_ = static_cast<int16_t>(DISPLAY_H);

    floorY_ = static_cast<int16_t>(h_ - ((h_ / 14) > 4 ? (h_ / 14) : 4));
    petR_ = static_cast<int8_t>((h_ / 16) > 3 ? (h_ / 16) : 3);
    pipeW_ = static_cast<int8_t>((w_ / 10) > 10 ? (w_ / 10) : 10);

    petX_ = static_cast<float>(w_) * 0.26f;
    petY_ = static_cast<float>(floorY_) * 0.48f;
    petVy_ = -static_cast<float>(h_) * 0.55f; // Gentle lift on start
    scrollX_ = 0.0f;

    score_ = 0;
    prevHigh_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g01", 0) : 0;
    lastGapY_ = static_cast<int16_t>(floorY_ / 2);

    animMs_ = 0;
    flapAnimMs_ = 160;
    flapCdMs_ = 0;
    dyingMs_ = 0;
    graceMs_ = 750;

    gliding_ = false;
    dying_ = false;
    finished_ = false;
    prevLHeld_ = false;
    prevRHeld_ = false;
    edgeConsumed_ = false;

    uint32_t s = 0x71C4A92Du ^ (static_cast<uint32_t>(w_) << 12) ^ prevHigh_;
    if (ctx.pet) {
      s ^= ctx.pet->state().xp * 1103515245u;
    }
    rng_ = (s == 0) ? 0x2468ACE1u : (s ^ (++bootCount_ * 0x9E3779B9u));

    // Pre-populate evenly spaced pipes starting off-screen to the right
    float spacing = static_cast<float>(w_) * 0.48f;
    for (uint8_t i = 0; i < kMaxPipes; ++i) {
      pipes_[i].active = true;
      pipes_[i].scored = false;
      pipes_[i].x = static_cast<float>(w_) * 0.92f + static_cast<float>(i) * spacing;
      pipes_[i].gapH = currentGapH();
      pipes_[i].gapY = pickNextGapY(pipes_[i].gapH);
    }
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_ || dying_) return;
    rng_ ^= (ev.timestampMs * 2654435761u) + 3u;

    if (ev.type == EventType::INPUT_GESTURE) {
      InputGesture g = ev.data.input.gesture;
      if (g == InputGesture::TAP_L || g == InputGesture::TAP_R ||
          g == InputGesture::DOUBLE_TAP_L || g == InputGesture::DOUBLE_TAP_R ||
          g == InputGesture::CHORD_BOTH) {
        if (edgeConsumed_) {
          edgeConsumed_ = false;
        } else {
          doFlap(ctx);
        }
      } else if (g == InputGesture::LONG_PRESS_L || g == InputGesture::LONG_PRESS_R) {
        edgeConsumed_ = false;
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 50) dtMs = 50;
    if (dtMs == 0) return;

    animMs_ += static_cast<uint16_t>(dtMs);
    if (flapAnimMs_ > dtMs) flapAnimMs_ -= static_cast<uint16_t>(dtMs);
    else flapAnimMs_ = 0;

    if (flapCdMs_ > dtMs) flapCdMs_ -= static_cast<uint16_t>(dtMs);
    else flapCdMs_ = 0;

    if (graceMs_ > dtMs) graceMs_ -= static_cast<uint16_t>(dtMs);
    else graceMs_ = 0;

    if (dying_) {
      // Short dramatic tumble before results
      float dt = static_cast<float>(dtMs) * 0.001f;
      petVy_ += static_cast<float>(h_) * 5.0f * dt;
      petY_ += petVy_ * dt;
      if (petY_ > static_cast<float>(floorY_ - petR_)) {
        petY_ = static_cast<float>(floorY_ - petR_);
      }
      if (dyingMs_ <= dtMs) {
        dyingMs_ = 0;
        finished_ = true;
      } else {
        dyingMs_ -= static_cast<uint16_t>(dtMs);
      }
      return;
    }

    // Low-latency press-edge flap
    const bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    const bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;
    if ((lHeld && !prevLHeld_) || (rHeld && !prevRHeld_)) {
      doFlap(ctx);
      edgeConsumed_ = true;
    }
    prevLHeld_ = lHeld;
    prevRHeld_ = rHeld;

    const float dt = static_cast<float>(dtMs) * 0.001f;

    // Optional IMU X-tilt gliding & subtle horizontal positioning
    gliding_ = false;
    float gravScale = 1.0f;
    float maxFall = static_cast<float>(h_) * 2.15f;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        float roll = snap.rollDeg;
        if (fabsf(roll) > 10.0f) {
          float norm = (fabsf(roll) - 10.0f) / 25.0f;
          if (norm > 1.0f) norm = 1.0f;
          if (petVy_ > 0.0f) {
            gliding_ = true;
            gravScale = 1.0f - 0.36f * norm;
            maxFall = static_cast<float>(h_) * (1.85f - 0.65f * norm);
          }
          // Gentle horizontal shift within safe corridor
          float dir = (roll > 0.0f) ? 1.0f : -1.0f;
          petX_ += dir * norm * static_cast<float>(w_) * 0.16f * dt;
        }
      }
    }
    float minX = static_cast<float>(w_) * 0.18f;
    float maxX = static_cast<float>(w_) * 0.36f;
    if (petX_ < minX) petX_ = minX;
    if (petX_ > maxX) petX_ = maxX;

    // Vertical physics
    float gravity = static_cast<float>(h_) * 3.75f * gravScale;
    petVy_ += gravity * dt;
    if (petVy_ > maxFall) petVy_ = maxFall;
    petY_ += petVy_ * dt;

    // Soft ceiling clamp
    float minY = static_cast<float>(petR_ + 1);
    if (petY_ < minY) {
      petY_ = minY;
      if (petVy_ < 0.0f) petVy_ = 0.0f;
    }

    // Floor collision
    if (petY_ + static_cast<float>(petR_) >= static_cast<float>(floorY_)) {
      if (graceMs_ > 0) {
        petY_ = static_cast<float>(floorY_ - petR_ - 1);
        petVy_ = -static_cast<float>(h_) * 0.8f;
      } else {
        triggerCrash(ctx);
        return;
      }
    }

    // Scroll speed scales with score
    float speed = static_cast<float>(w_) * (0.34f + static_cast<float>(score_) * 0.008f);
    float maxSpeed = static_cast<float>(w_) * 0.56f;
    if (speed > maxSpeed) speed = maxSpeed;
    float dx = speed * dt;

    scrollX_ += dx;
    if (scrollX_ >= static_cast<float>(w_)) scrollX_ -= static_cast<float>(w_);

    // Find rightmost pipe for seamless recycling
    float maxPipeX = 0.0f;
    for (uint8_t i = 0; i < kMaxPipes; ++i) {
      if (pipes_[i].x > maxPipeX) maxPipeX = pipes_[i].x;
    }

    float spacing = static_cast<float>(w_) * (0.48f - static_cast<float>(score_) * 0.003f);
    float minSpacing = static_cast<float>(w_) * 0.38f;
    if (spacing < minSpacing) spacing = minSpacing;

    // Slightly forgiving circle-box collision
    const float hitR = static_cast<float>(petR_) - 0.8f;

    for (uint8_t i = 0; i < kMaxPipes; ++i) {
      Pipe& p = pipes_[i];
      p.x -= dx;

      // Score when pet clears pipe center
      if (!p.scored && (p.x + static_cast<float>(pipeW_) * 0.5f) < petX_) {
        p.scored = true;
        score_ += 1;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
      }

      // Recycle off-screen pipe
      if (p.x + static_cast<float>(pipeW_) + 2.0f < 0.0f) {
        p.x = maxPipeX + spacing;
        maxPipeX = p.x;
        p.scored = false;
        p.gapH = currentGapH();
        p.gapY = pickNextGapY(p.gapH);
      }

      // Collision check
      float pLeft = p.x;
      float pRight = p.x + static_cast<float>(pipeW_);
      if (petX_ + hitR > pLeft && petX_ - hitR < pRight) {
        float topPipeBottom = static_cast<float>(p.gapY - p.gapH / 2);
        float botPipeTop    = static_cast<float>(p.gapY + p.gapH / 2);
        if (petY_ - hitR < topPipeBottom || petY_ + hitR > botPipeTop) {
          triggerCrash(ctx);
          return;
        }
      }
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    const int16_t w = r.width();
    const int16_t h = r.height();
    r.clear(Color::OFF);

    // Distant tiny stars/clouds
    int16_t bgShift = static_cast<int16_t>(scrollX_ * 0.25f);
    for (uint8_t i = 0; i < 4; ++i) {
      int16_t sx = static_cast<int16_t>((static_cast<int32_t>(i) * (w / 4) + w - (bgShift % w)) % w);
      int16_t sy = static_cast<int16_t>((h / 6) + (i & 1) * (h / 5));
      r.drawPixel(sx, sy, Color::ON);
      r.drawPixel(sx + 1, sy, Color::ON);
    }

    // Draw pipes with crisp lip caps
    for (uint8_t i = 0; i < kMaxPipes; ++i) {
      const Pipe& p = pipes_[i];
      int16_t px = static_cast<int16_t>(p.x);
      if (px > w + 2 || px + pipeW_ < -2) continue;

      int16_t topBottom = static_cast<int16_t>(p.gapY - p.gapH / 2);
      int16_t botTop = static_cast<int16_t>(p.gapY + p.gapH / 2);
      int16_t capH = 4;

      // Top pipe
      if (topBottom > 0) {
        r.drawRect(px, 0, pipeW_, topBottom, Color::ON);
        r.drawLine(px + 2, 0, px + 2, topBottom - 1, Color::ON);
        int16_t capY = (topBottom >= capH) ? static_cast<int16_t>(topBottom - capH) : 0;
        r.fillRect(px - 1, capY, pipeW_ + 2, topBottom - capY, Color::ON);
        if (topBottom - capY >= 3) {
          r.drawLine(px + 1, capY + 1, px + 1, topBottom - 2, Color::OFF);
        }
      }

      // Bottom pipe
      if (botTop < floorY_) {
        int16_t bh = floorY_ - botTop;
        r.drawRect(px, botTop, pipeW_, bh, Color::ON);
        r.drawLine(px + 2, botTop, px + 2, floorY_ - 1, Color::ON);
        int16_t ch = (bh >= capH) ? capH : bh;
        r.fillRect(px - 1, botTop, pipeW_ + 2, ch, Color::ON);
        if (ch >= 3) {
          r.drawLine(px + 1, botTop + 1, px + 1, botTop + ch - 2, Color::OFF);
        }
      }
    }

    // Scrolling striped ground strip
    r.drawLine(0, floorY_, w - 1, floorY_, Color::ON);
    int16_t stripe = 6;
    int16_t off = static_cast<int16_t>(scrollX_) % stripe;
    for (int16_t x = -off; x < w; x += stripe) {
      r.drawLine(x, floorY_ + 1, x - 2, h - 1, Color::ON);
    }

    // Draw winged pet
    PetSpecies species = ctx.pet ? ctx.pet->state().species : PetSpecies::CAT;
    drawFlappyPet(r, static_cast<int16_t>(petX_), static_cast<int16_t>(petY_), species);

    // Centered score badge with dark halo so pipes don't obscure it
    char buf[12];
    snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score_));
    int16_t tw = static_cast<int16_t>(strlen(buf)) * 6;
    int16_t bx = static_cast<int16_t>((w - tw) / 2 - 2);
    r.fillRect(bx, 1, tw + 4, 9, Color::OFF);
    r.drawTextCentered(2, buf, 1, Color::ON);
  }

  void exit(SystemContext& /*ctx*/) override {}

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    uint16_t coins = static_cast<uint16_t>(score_ * 2u);
    if (coins > 500u) coins = 500u;
    return GameScoreResult{ score_, coins, score_ > prevHigh_ };
  }

private:
  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = (x == 0) ? 0xBEEFu : x;
    return rng_;
  }

  int16_t currentGapH() const {
    float frac = 0.44f - static_cast<float>(score_) * 0.0085f;
    if (frac < 0.30f) frac = 0.30f;
    int16_t g = static_cast<int16_t>(static_cast<float>(floorY_) * frac);
    int16_t minAllowed = static_cast<int16_t>(petR_ * 4 + 5);
    return (g > minAllowed) ? g : minAllowed;
  }

  int16_t pickNextGapY(int16_t gapH) {
    int16_t margin = static_cast<int16_t>(gapH / 2 + (floorY_ / 9));
    int16_t minY = margin;
    int16_t maxY = floorY_ - margin;
    if (maxY <= minY) return floorY_ / 2;

    // Limit max delta from previous pipe so transitions are always fair
    int16_t maxStep = static_cast<int16_t>(floorY_ * 0.36f);
    int16_t lo = lastGapY_ - maxStep;
    int16_t hi = lastGapY_ + maxStep;
    if (lo < minY) lo = minY;
    if (hi > maxY) hi = maxY;
    if (hi <= lo) return minY;

    int16_t chosen = static_cast<int16_t>(lo + static_cast<int16_t>(nextRand() % static_cast<uint32_t>(hi - lo + 1)));
    lastGapY_ = chosen;
    return chosen;
  }

  void doFlap(SystemContext& ctx) {
    if (flapCdMs_ > 0) return;
    petVy_ = -static_cast<float>(h_) * 1.36f;
    flapAnimMs_ = 160;
    flapCdMs_ = 75;
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
  }

  void triggerCrash(SystemContext& ctx) {
    dying_ = true;
    dyingMs_ = 420;
    petVy_ = -static_cast<float>(h_) * 0.9f;
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
  }

  void drawFlappyPet(IRenderer& r, int16_t cx, int16_t cy, PetSpecies species) const {
    // Wind streak when gliding
    if (gliding_) {
      r.drawLine(cx - petR_ - 5, cy - 1, cx - petR_ - 2, cy - 1, Color::ON);
      r.drawLine(cx - petR_ - 4, cy + 2, cx - petR_ - 2, cy + 2, Color::ON);
    }

    // Round body
    r.fillCircle(cx, cy, petR_, Color::ON);

    // Cute ears
    if (species == PetSpecies::BUNNY) {
      r.drawLine(cx - 1, cy - petR_ - 2, cx - 1, cy - petR_, Color::ON);
      r.drawLine(cx + 1, cy - petR_ - 2, cx + 1, cy - petR_, Color::ON);
    } else {
      r.drawPixel(cx - 2, cy - petR_ - 1, Color::ON);
      r.drawPixel(cx + 1, cy - petR_ - 1, Color::ON);
    }

    // Tiny snout/beak on right
    r.drawPixel(cx + petR_ + 1, cy, Color::ON);

    // Eye
    if (dying_) {
      r.drawPixel(cx + 1, cy - 1, Color::OFF);
      r.drawPixel(cx + 2, cy, Color::OFF);
    } else {
      r.drawPixel(cx + 2, cy - 1, Color::OFF);
    }

    // Animated wing
    if (flapAnimMs_ > 60) {
      // Downstroke
      r.drawLine(cx - 3, cy + 1, cx - 1, cy + 3, Color::OFF);
      r.fillTriangle(cx - petR_, cy, cx - 1, cy + 1, cx - petR_ - 2, cy + 3, Color::ON);
    } else if (gliding_) {
      // Spread glide wing
      r.drawLine(cx - petR_ - 3, cy - 2, cx - 1, cy, Color::ON);
      r.drawLine(cx - petR_ - 2, cy - 1, cx - 1, cy, Color::ON);
    } else {
      // Upstroke
      r.fillTriangle(cx - petR_, cy, cx - 1, cy - 1, cx - petR_ - 2, cy - 3, Color::ON);
    }
  }

  Pipe pipes_[kMaxPipes]{};
  uint32_t score_ = 0;
  uint32_t prevHigh_ = 0;
  uint32_t rng_ = 1;
  float petX_ = 0.0f;
  float petY_ = 0.0f;
  float petVy_ = 0.0f;
  float scrollX_ = 0.0f;
  int16_t w_ = 0;
  int16_t h_ = 0;
  int16_t floorY_ = 0;
  int16_t lastGapY_ = 0;
  uint16_t animMs_ = 0;
  uint16_t flapAnimMs_ = 0;
  uint16_t flapCdMs_ = 0;
  uint16_t dyingMs_ = 0;
  uint16_t graceMs_ = 0;
  int8_t petR_ = 0;
  int8_t pipeW_ = 0;
  bool gliding_ = false;
  bool dying_ = false;
  bool finished_ = false;
  bool prevLHeld_ = false;
  bool prevRHeld_ = false;
  bool edgeConsumed_ = false;

  static uint32_t bootCount_;
};

uint32_t FlappyPetGame::bootCount_ = 0;

static_assert(sizeof(FlappyPetGame) <= 256, "FlappyPetGame exceeds 256-byte static state budget");

FlappyPetGame g_flappyPet;

} // namespace

IGame* getGame_FlappyPet() {
  return &g_flappyPet;
}
