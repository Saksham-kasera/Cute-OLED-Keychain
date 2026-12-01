#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : (v > hi ? hi : v);
}

class BalanceBallGame final : public IGame {
public:
  uint8_t gameId() const override { return 9; }
  const char* name() const override { return "Balance Pet"; }
  uint8_t controlSchemes() const override { return CTRL_TILT_XY | CTRL_TOUCH_2BTN; }
  const char* controlHint() const override { return "Keep Pet Centered!"; }

  void init(SystemContext& ctx, bool /*twoPlayerMode*/) override {
    w_ = ctx.renderer ? ctx.renderer->width() : DISPLAY_W;
    h_ = ctx.renderer ? ctx.renderer->height() : DISPLAY_H;
    bestScore_ = 0;
    if (ctx.storage) {
      bestScore_ = ctx.storage->getU32(NvsNs::SCORES, "g09", 0);
    }

    rng_ = 0x9E3779B9u ^ (bestScore_ * 2654435761u);
    if (ctx.pet) rng_ ^= (ctx.pet->state().xp + 17u);
    if (ctx.motion) rng_ ^= (ctx.motion->getSnapshot().stepCount + 31u);
    if (rng_ == 0) rng_ = 0xA5A55A5Au;

    px_ = 0.0f;
    py_ = 0.0f;
    vx_ = 0.0f;
    vy_ = 0.0f;
    windX_ = 1.0f;
    windY_ = 0.0f;
    windStrength_ = 0.0f;
    score_ = 0;
    scoreAccMs_ = 0;
    surviveMs_ = 0;
    zenMs_ = 0;
    gustTimerMs_ = 2200;
    stateTimerMs_ = 0;
    coins_ = 0;
    mult_ = 1;
    gustState_ = GustState::CALM;
    state_ = State::PLAYING;
    touchAxisY_ = false;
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
        if (g == InputGesture::CHORD_BOTH) {
          if (imuHealthy_) {
            calibrateTilt(ctx);
          } else {
            touchAxisY_ = !touchAxisY_;
          }
          if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        } else if (g == InputGesture::DOUBLE_TAP_L || g == InputGesture::DOUBLE_TAP_R) {
          touchAxisY_ = !touchAxisY_;
          if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        }
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 80) dtMs = 80;

    if (state_ == State::FALLING_OFF) {
      stateTimerMs_ += dtMs;
      const float dt = static_cast<float>(dtMs) * 0.001f;
      px_ += vx_ * dt;
      py_ += vy_ * dt;
      if (stateTimerMs_ >= 550) {
        state_ = State::GAME_OVER;
        stateTimerMs_ = 0;
        computeCoins();
      }
      return;
    }

    if (state_ == State::GAME_OVER) {
      stateTimerMs_ += dtMs;
      if (stateTimerMs_ >= 2400) {
        finished_ = true;
      }
      return;
    }

    surviveMs_ += dtMs;
    const float dt = static_cast<float>(dtMs) * 0.001f;
    const float sec = static_cast<float>(surviveMs_) * 0.001f;
    const float diff = clampF(sec / 45.0f, 0.0f, 1.0f); // Smooth ramp 0..1 over 45s

    // Update wind gust cycle: CALM -> TELEGRAPH -> BLOWING -> CALM
    if (gustTimerMs_ > dtMs) {
      gustTimerMs_ -= dtMs;
    } else {
      if (gustState_ == GustState::CALM) {
        pickWindDir();
        gustState_ = GustState::TELEGRAPH;
        gustTimerMs_ = static_cast<uint16_t>(900 - static_cast<uint16_t>(diff * 250.0f));
        windStrength_ = 0.0f;
      } else if (gustState_ == GustState::TELEGRAPH) {
        gustState_ = GustState::BLOWING;
        gustTimerMs_ = static_cast<uint16_t>(1400 + static_cast<uint16_t>(diff * 600.0f));
        gustDurMs_ = gustTimerMs_;
      } else {
        gustState_ = GustState::CALM;
        gustTimerMs_ = static_cast<uint16_t>(2100 - static_cast<uint16_t>(diff * 950.0f));
        windStrength_ = 0.0f;
      }
    }

    float gustAccel = 0.0f;
    if (gustState_ == GustState::BLOWING && gustDurMs_ > 0) {
      const float p = 1.0f - static_cast<float>(gustTimerMs_) / static_cast<float>(gustDurMs_);
      // Smooth sine bell curve envelope for natural gusts
      const float env = sinf(clampF(p, 0.0f, 1.0f) * 3.1415926f);
      const float peak = 0.72f + diff * 0.68f;
      windStrength_ = env * peak;
      gustAccel = windStrength_;
    }

    // Gentle organic platform wobble + unstable outward tip
    const float wobbleAngle = sec * (1.7f + diff * 0.9f);
    float ax = 0.14f * sinf(wobbleAngle) + windX_ * gustAccel;
    float ay = 0.14f * cosf(wobbleAngle * 1.31f) + windY_ * gustAccel;

    // Slight inverted-pendulum outward drift (stronger as pet gets off-center)
    const float outwardK = 0.42f + diff * 0.30f;
    ax += px_ * outwardK;
    ay += py_ * outwardK;

    // Player tilt control (IMU)
    imuHealthy_ = false;
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      if (snap.sensorHealthy) {
        imuHealthy_ = true;
        float tx = clampF((snap.rollDeg - baseRoll_) / 24.0f, -1.0f, 1.0f);
        float ty = clampF((snap.pitchDeg - basePitch_) / 24.0f, -1.0f, 1.0f);
        if (fabsf(tx) < 0.08f) tx = 0.0f;
        if (fabsf(ty) < 0.08f) ty = 0.0f;
        ax += tx * 2.25f;
        ay += ty * 2.25f;
      }
    }

    // Graceful 2-touch fallback (always active if pressed, primary when IMU unavailable)
    if (ctx.input) {
      const bool left = ctx.input->isLeftHeld();
      const bool right = ctx.input->isRightHeld();
      if (left != right) {
        const float dir = left ? -1.0f : 1.0f;
        if (touchAxisY_) {
          ay += dir * 2.15f;
        } else {
          ax += dir * 2.15f;
        }
      }
      if (!imuHealthy_) {
        // Gentle stabilizing assist on the non-selected axis so 2-button play is fair
        if (touchAxisY_) {
          ax -= px_ * 0.85f + vx_ * 1.1f;
        } else {
          ay -= py_ * 0.85f + vy_ * 1.1f;
        }
      }
    }

    // Integrate physics with damping
    vx_ += ax * dt;
    vy_ += ay * dt;
    const float damp = 1.0f - clampF(2.2f * dt, 0.0f, 0.45f);
    vx_ *= damp;
    vy_ *= damp;
    vx_ = clampF(vx_, -2.4f, 2.4f);
    vy_ = clampF(vy_, -2.4f, 2.4f);

    px_ += vx_ * dt;
    py_ += vy_ * dt;

    // Check platform boundary & Zen center bonus
    const float distSq = px_ * px_ + py_ * py_;
    if (distSq > 1.0f) {
      state_ = State::FALLING_OFF;
      stateTimerMs_ = 0;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
      return;
    }

    if (distSq <= 0.36f * 0.36f) {
      zenMs_ += dtMs;
      if (zenMs_ >= 6000) {
        mult_ = 3;
      } else if (zenMs_ >= 2500) {
        mult_ = 2;
      } else {
        mult_ = 1;
      }
    } else {
      zenMs_ = (zenMs_ > dtMs * 2) ? (zenMs_ - dtMs * 2) : 0;
      if (zenMs_ < 2500) mult_ = 1;
    }

    // Award points every 200ms based on survival + Zen multiplier
    scoreAccMs_ += dtMs;
    while (scoreAccMs_ >= 200) {
      scoreAccMs_ -= 200;
      score_ += static_cast<uint32_t>(2u * mult_);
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

    // HUD: Time, Score, Multiplier, Control Mode
    char buf[28];
    const uint16_t sec = static_cast<uint16_t>(surviveMs_ / 1000UL);
    snprintf(buf, sizeof(buf), "%02u:%02u %4lu x%u",
             static_cast<unsigned>(sec / 60),
             static_cast<unsigned>(sec % 60),
             static_cast<unsigned long>(score_),
             static_cast<unsigned>(mult_));
    r.drawText(1, 0, buf, 1, Color::ON);
    if (!imuHealthy_) {
      r.drawText(w - 13, 0, touchAxisY_ ? "UD" : "LR", 1, Color::ON);
    } else if (gustState_ != GustState::CALM) {
      r.drawText(w - 25, 0, gustState_ == GustState::BLOWING ? "WIND" : "WARN", 1, Color::ON);
    }
    r.drawLine(0, hudH - 1, w - 1, hudH - 1, Color::ON);

    // Circular platform geometry scaled from renderer dimensions
    const int16_t cx = w / 2;
    const int16_t cy = hudH + playH / 2;
    const int16_t maxRx = w / 2 - 14;
    const int16_t maxRy = playH / 2 - 2;
    const int16_t platR = (maxRx < maxRy ? maxRx : maxRy) > 8 ? (maxRx < maxRy ? maxRx : maxRy) : 8;

    const float dist = sqrtf(px_ * px_ + py_ * py_);
    const bool danger = (dist > 0.72f);
    const bool blink = ((surviveMs_ / 140) & 1u) != 0;

    // Platform rim (flashes double-ring when in danger)
    r.drawCircle(cx, cy, platR, Color::ON);
    if (danger && blink && state_ == State::PLAYING) {
      r.drawCircle(cx, cy, platR - 1, Color::ON);
    }

    // Inner Zen bullseye ring (dotted circle)
    const int16_t zenR = static_cast<int16_t>(platR * 0.36f);
    for (int16_t a = 0; a < 12; ++a) {
      const float ang = static_cast<float>(a) * (6.2831853f / 12.0f);
      const int16_t dx = static_cast<int16_t>(cosf(ang) * static_cast<float>(zenR));
      const int16_t dy = static_cast<int16_t>(sinf(ang) * static_cast<float>(zenR));
      r.drawPixel(cx + dx, cy + dy, Color::ON);
    }
    // Center tick
    r.drawPixel(cx, cy, Color::ON);

    // Wind gust visual indicator (left & right margins + directional arrow)
    if (gustState_ != GustState::CALM) {
      const bool show = (gustState_ == GustState::BLOWING) || blink;
      if (show) {
        // Draw wind arrow outside platform pointing in wind direction
        const int16_t ax0 = cx - static_cast<int16_t>(windX_ * static_cast<float>(platR + 10));
        const int16_t ay0 = cy - static_cast<int16_t>(windY_ * static_cast<float>(platR + 6));
        const int16_t ax1 = ax0 + static_cast<int16_t>(windX_ * 8.0f);
        const int16_t ay1 = ay0 + static_cast<int16_t>(windY_ * 8.0f);
        r.drawLine(ax0, ay0, ax1, ay1, Color::ON);
        r.drawCircle(ax1, ay1, 1, Color::ON);

        // Animated breeze streaks on side margins
        const int16_t phase = static_cast<int16_t>((surviveMs_ / 50) % 10);
        for (int16_t i = 0; i < 3; ++i) {
          const int16_t ly = hudH + 7 + i * ((playH - 12) / 2);
          const int16_t lx = (windX_ >= 0.0f) ? (2 + phase) : (w - 14 - phase);
          const int16_t len = (gustState_ == GustState::BLOWING) ? 7 : 4;
          r.drawLine(lx, ly, lx + len, ly, Color::ON);
        }
      }
    }

    // Draw pet on platform (shrinks while tumbling off)
    const int16_t petX = cx + static_cast<int16_t>(px_ * static_cast<float>(platR - 3));
    const int16_t petY = cy + static_cast<int16_t>(py_ * static_cast<float>(platR - 3));
    int16_t petR = (platR >= 20) ? 5 : 4;
    if (state_ == State::FALLING_OFF) {
      petR = (stateTimerMs_ < 260) ? 3 : 2;
    }

    // Drop shadow
    if (state_ == State::PLAYING) {
      r.drawLine(petX - petR + 1, petY + petR + 1, petX + petR - 1, petY + petR + 1, Color::ON);
    }

    // Cute pet head + cat ears
    r.fillCircle(petX, petY, petR, Color::ON);
    if (petR >= 4) {
      r.fillTriangle(petX - petR, petY - 2, petX - petR + 2, petY - petR - 2, petX - 1, petY - petR + 1, Color::ON);
      r.fillTriangle(petX + petR, petY - 2, petX + petR - 2, petY - petR - 2, petX + 1, petY - petR + 1, Color::ON);
    }

    // Dynamic pet facial expression (in Color::OFF inside white face)
    if (state_ != State::PLAYING) {
      // Dizzy eyes
      r.drawPixel(petX - 2, petY - 1, Color::OFF);
      r.drawPixel(petX + 2, petY - 1, Color::OFF);
      r.drawPixel(petX, petY + 2, Color::OFF);
    } else if (danger) {
      // Panicked O_O eyes + sweat pixel outside head
      r.fillRect(petX - 3, petY - 2, 2, 2, Color::OFF);
      r.fillRect(petX + 1, petY - 2, 2, 2, Color::OFF);
      r.drawLine(petX - 1, petY + 2, petX + 1, petY + 2, Color::OFF);
      if (blink) r.drawPixel(petX + petR + 2, petY - petR, Color::ON);
    } else if (mult_ >= 2) {
      // Happy Zen ^_^ smile
      r.drawLine(petX - 3, petY - 1, petX - 1, petY - 1, Color::OFF);
      r.drawLine(petX + 1, petY - 1, petX + 3, petY - 1, Color::OFF);
      r.drawPixel(petX - 1, petY + 1, Color::OFF);
      r.drawPixel(petX, petY + 2, Color::OFF);
      r.drawPixel(petX + 1, petY + 1, Color::OFF);
    } else {
      // Focused eyes looking toward center
      r.drawPixel(petX - 2, petY - 1, Color::OFF);
      r.drawPixel(petX + 2, petY - 1, Color::OFF);
      r.drawPixel(petX, petY + 1, Color::OFF);
    }

    // 2-touch axis indicator ticks around pet
    if (!imuHealthy_ && state_ == State::PLAYING) {
      if (touchAxisY_) {
        r.drawPixel(petX, petY - petR - 3, Color::ON);
        r.drawPixel(petX, petY + petR + 3, Color::ON);
      } else {
        r.drawPixel(petX - petR - 3, petY, Color::ON);
        r.drawPixel(petX + petR + 3, petY, Color::ON);
      }
    }

    // Game Over overlay
    if (state_ == State::GAME_OVER) {
      const int16_t bw = w - 18;
      const int16_t bh = 30;
      const int16_t bx = (w - bw) / 2;
      const int16_t by = hudH + (playH - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRect(bx, by, bw, bh, Color::ON);
      r.drawTextCentered(by + 3, "TUMBLED OFF!", 1, Color::ON);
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
  enum class State : uint8_t { PLAYING = 0, FALLING_OFF, GAME_OVER };
  enum class GustState : uint8_t { CALM = 0, TELEGRAPH, BLOWING };

  uint32_t nextRand() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = x;
    return x;
  }

  void pickWindDir() {
    const float ang = static_cast<float>(nextRand() & 0xFFu) * (6.2831853f / 256.0f);
    windX_ = cosf(ang);
    windY_ = sinf(ang);
  }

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

  void computeCoins() {
    uint32_t c = 1u + score_ / 55u + (surviveMs_ / 15000UL);
    if (c > 35u) c = 35u;
    coins_ = static_cast<uint16_t>(c);
  }

  int16_t w_ = DISPLAY_W;
  int16_t h_ = DISPLAY_H;
  float px_ = 0.0f;
  float py_ = 0.0f;
  float vx_ = 0.0f;
  float vy_ = 0.0f;
  float windX_ = 1.0f;
  float windY_ = 0.0f;
  float windStrength_ = 0.0f;
  float basePitch_ = 0.0f;
  float baseRoll_ = 0.0f;
  uint32_t score_ = 0;
  uint32_t bestScore_ = 0;
  uint32_t surviveMs_ = 0;
  uint32_t zenMs_ = 0;
  uint32_t rng_ = 1;
  uint16_t scoreAccMs_ = 0;
  uint16_t gustTimerMs_ = 0;
  uint16_t gustDurMs_ = 1400;
  uint16_t stateTimerMs_ = 0;
  uint16_t coins_ = 0;
  uint8_t mult_ = 1;
  GustState gustState_ = GustState::CALM;
  State state_ = State::PLAYING;
  bool touchAxisY_ = false;
  bool imuHealthy_ = false;
  bool finished_ = false;
};

static_assert(sizeof(BalanceBallGame) <= 320, "BalanceBallGame state exceeds 320 bytes");

BalanceBallGame s_balanceBall;

} // namespace

IGame* getGame_BalanceBall() {
  return &s_balanceBall;
}
