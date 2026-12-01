#include "contracts/scene.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t  PONG_GAME_ID      = 4;
constexpr uint8_t  PONG_WIN_SCORE    = 7;
constexpr uint8_t  PKT_HELLO         = 0x01;
constexpr uint8_t  PKT_HOST_STATE    = 0x02;
constexpr uint8_t  PKT_GUEST_INPUT   = 0x03;
constexpr uint16_t SYNC_INTERVAL_MS  = 33;
constexpr uint16_t HELLO_INTERVAL_MS = 200;
constexpr uint16_t PEER_TIMEOUT_MS   = 4500;

enum PongPhase : uint8_t {
  PHASE_WAIT_2P = 0,
  PHASE_SERVE   = 1,
  PHASE_PLAY    = 2,
  PHASE_OVER    = 3
};

class GamePong final : public IGame {
public:
  uint8_t gameId() const override { return PONG_GAME_ID; }
  const char* name() const override { return "Pet Pong"; }
  uint8_t controlSchemes() const override {
    return static_cast<uint8_t>(CTRL_TOUCH_2BTN | CTRL_TILT_X | CTRL_ESPNOW_2P);
  }
  const char* controlHint() const override { return "L/R or Tilt | 2P OK"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    twoPlayer_     = twoPlayerMode;
    isHost_        = true;
    peerLinked_    = false;
    peerLost_      = false;
    finished_      = false;
    isNewHigh_     = false;

    leftScore_     = 0;
    rightScore_    = 0;
    rally_         = 0;
    bestRally_     = 0;
    totalHits_     = 0;
    finalScore_    = 0;
    coinsEarned_   = 0;

    // Normalized coordinate space: X in [0.0, 1.0], Y in [0.0, 1.0] (playfield below HUD)
    leftPadY_      = 0.50f;
    rightPadY_     = 0.50f;
    aiTargetY_     = 0.50f;
    aiErrorOffset_ = 0.0f;

    phaseTimerMs_  = 0;
    syncTimerMs_   = 0;
    peerSilentMs_  = 0;
    scoreFlashMs_  = 0;
    elapsedMs_     = 0;
    txSeq_         = 0;
    lastScoredSide_= 0;
    serveDir_      = 1;

    // Seed PRNG without relying on Arduino globals
    uint32_t seed = 0x504F4E47u ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this));
    if (ctx.pet) {
      seed ^= ctx.pet->state().xp ^ (ctx.pet->state().coins << 7);
    }
    if (ctx.motion) {
      ImuSnapshot snap = ctx.motion->getSnapshot();
      seed ^= static_cast<uint32_t>(static_cast<int32_t>(snap.axG * 1000.0f)) << 11;
      seed ^= static_cast<uint32_t>(static_cast<int32_t>(snap.rollDeg * 100.0f));
    }
    rngState_ = (seed == 0) ? 0x13579BDFu : seed;
    myPeerId_ = nextRand() | 1u;

    prevHighScore_ = 0;
    if (ctx.storage) {
      prevHighScore_ = ctx.storage->getU32(NvsNs::SCORES, "g04", 0);
    }

    for (uint8_t i = 0; i < 3; ++i) {
      trailX_[i] = 0.5f;
      trailY_[i] = 0.5f;
    }

    resetBall(1);

    if (twoPlayer_) {
      if (ctx.espnow && !ctx.espnow->isRunning()) {
        ctx.espnow->start();
      }
      if (ctx.espnow && ctx.espnow->isRunning()) {
        phase_ = PHASE_WAIT_2P;
        sendHello(ctx);
      } else {
        // Radio unavailable -> gracefully run solo vs AI
        twoPlayer_ = false;
        phase_ = PHASE_SERVE;
        phaseTimerMs_ = 650;
      }
    } else {
      phase_ = PHASE_SERVE;
      phaseTimerMs_ = 650;
    }
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type != EventType::INPUT_GESTURE) {
      return;
    }
    rngState_ ^= ev.timestampMs + 0x9E3779B9u;
    InputGesture g = ev.data.input.gesture;

    if (phase_ == PHASE_WAIT_2P) {
      if (g == InputGesture::CHORD_BOTH || g == InputGesture::DOUBLE_TAP_R) {
        // Fallback to Solo AI if peer is not around
        twoPlayer_ = false;
        isHost_ = true;
        phase_ = PHASE_SERVE;
        phaseTimerMs_ = 550;
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CONFIRM);
      } else if (g == InputGesture::LONG_PRESS_L) {
        finished_ = true;
      }
      return;
    }

    if (phase_ == PHASE_OVER) {
      if (phaseTimerMs_ >= 450 &&
          (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
        finished_ = true;
      }
      return;
    }

    // Quick discrete paddle nudge on short tap for responsive finger-tapping
    float& myPad = (twoPlayer_ && !isHost_) ? rightPadY_ : leftPadY_;
    if (g == InputGesture::TAP_L || g == InputGesture::DOUBLE_TAP_L) {
      myPad -= 0.085f;
      clampPaddle(myPad);
    } else if (g == InputGesture::TAP_R || g == InputGesture::DOUBLE_TAP_R) {
      myPad += 0.085f;
      clampPaddle(myPad);
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 100) dtMs = 100;
    elapsedMs_ += dtMs;
    if (scoreFlashMs_ > 0) {
      scoreFlashMs_ = (scoreFlashMs_ > dtMs) ? static_cast<uint16_t>(scoreFlashMs_ - dtMs) : 0;
    }

    if (twoPlayer_) {
      processEspNowRx(ctx, dtMs);
    }

    if (phase_ == PHASE_WAIT_2P) {
      syncTimerMs_ += dtMs;
      if (syncTimerMs_ >= HELLO_INTERVAL_MS) {
        syncTimerMs_ = 0;
        sendHello(ctx);
      }
      return;
    }

    if (phase_ == PHASE_OVER) {
      phaseTimerMs_ += dtMs;
      if (phaseTimerMs_ >= 2200) {
        finished_ = true;
      }
      return;
    }

    // Update local player paddle (touch hold has priority over tilt)
    float dt = static_cast<float>(dtMs) * 0.001f;
    float& myPad = (twoPlayer_ && !isHost_) ? rightPadY_ : leftPadY_;
    updateLocalPaddle(ctx, myPad, dt);

    // 2P Guest path: send paddle, dead-reckon ball lightly between host packets
    if (twoPlayer_ && !isHost_) {
      syncTimerMs_ += dtMs;
      if (syncTimerMs_ >= SYNC_INTERVAL_MS) {
        syncTimerMs_ = 0;
        sendGuestInput(ctx);
      }
      if (phase_ == PHASE_PLAY) {
        ballX_ += ballVx_ * dt * 0.65f;
        ballY_ += ballVy_ * dt * 0.65f;
        if (ballY_ < 0.04f) { ballY_ = 0.04f; ballVy_ = fabsf(ballVy_); }
        if (ballY_ > 0.96f) { ballY_ = 0.96f; ballVy_ = -fabsf(ballVy_); }
        pushTrail();
      }
      return;
    }

    // Host or Solo AI path
    if (!twoPlayer_) {
      updateAdaptiveAi(dt);
    }

    if (phase_ == PHASE_SERVE) {
      if (phaseTimerMs_ > dtMs) {
        phaseTimerMs_ -= dtMs;
      } else {
        phaseTimerMs_ = 0;
        phase_ = PHASE_PLAY;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
      }
    } else if (phase_ == PHASE_PLAY) {
      stepBallPhysics(ctx, dt);
    }

    if (twoPlayer_ && isHost_) {
      syncTimerMs_ += dtMs;
      if (syncTimerMs_ >= SYNC_INTERVAL_MS) {
        syncTimerMs_ = 0;
        sendHostState(ctx);
      }
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    const int16_t W = r.width();
    const int16_t H = r.height();
    r.clear(Color::OFF);

    if (phase_ == PHASE_WAIT_2P) {
      drawWait2P(r, W, H);
      return;
    }

    const int16_t hudH = (H >= 48) ? 10 : 8;
    const int16_t fieldY = hudH + 1;
    const int16_t fieldH = H - fieldY - 1;
    if (fieldH <= 8) return;

    // Top HUD bar
    char buf[16];
    snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(leftScore_));
    r.drawText(W / 4 - 4, 1, buf, 1, Color::ON);

    snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(rightScore_));
    r.drawText((W * 3) / 4 - 4, 1, buf, 1, Color::ON);

    const char* badge = twoPlayer_ ? (isHost_ ? "2P:L" : "2P:R") : "PONG";
    r.drawTextCentered(1, badge, 1, Color::ON);

    r.drawLine(0, hudH, W - 1, hudH, Color::ON);
    r.drawLine(0, H - 1, W - 1, H - 1, Color::ON);

    // Dashed center net
    const int16_t midX = W / 2;
    for (int16_t y = fieldY + 1; y < H - 2; y += 5) {
      r.drawLine(midX, y, midX, (y + 2 < H - 1) ? (y + 2) : (H - 2), Color::ON);
    }

    // Paddles (pet paw-bar style, scaled to screen)
    const int16_t padW = (W >= 96) ? 3 : 2;
    const int16_t padH = static_cast<int16_t>(fieldH * padHalfH_ * 2.0f);
    const int16_t padInset = (W >= 96) ? 4 : 2;

    const int16_t lPy = fieldY + static_cast<int16_t>(leftPadY_ * fieldH) - padH / 2;
    const int16_t rPy = fieldY + static_cast<int16_t>(rightPadY_ * fieldH) - padH / 2;

    drawPetPaddle(r, padInset, lPy, padW, padH, true);
    drawPetPaddle(r, W - padInset - padW, rPy, padW, padH, false);

    // Motion trail (faint dots)
    for (uint8_t i = 0; i < 3; ++i) {
      int16_t tx = static_cast<int16_t>(trailX_[i] * (W - 4)) + 2;
      int16_t ty = fieldY + static_cast<int16_t>(trailY_[i] * fieldH);
      r.drawPixel(tx, ty, Color::ON);
    }

    // Ball (cute circular yarn/pet ball)
    const int16_t bx = static_cast<int16_t>(ballX_ * (W - 4)) + 2;
    const int16_t by = fieldY + static_cast<int16_t>(ballY_ * fieldH);
    const int16_t br = (H >= 48) ? 2 : 1;
    r.fillCircle(bx, by, br, Color::ON);

    // Brief score celebration flash
    if (scoreFlashMs_ > 0 && phase_ != PHASE_OVER) {
      int16_t fx = (lastScoredSide_ == 0) ? (W / 4) : ((W * 3) / 4);
      r.drawText(fx - 8, fieldY + 4, "+1!", 1, Color::ON);
    }

    // Rally indicator in bottom-center during long rallies
    if (rally_ >= 3 && phase_ == PHASE_PLAY) {
      snprintf(buf, sizeof(buf), "x%u", static_cast<unsigned>(rally_));
      r.drawTextCentered(H - 9, buf, 1, Color::ON);
    }

    // End overlay
    if (phase_ == PHASE_OVER) {
      const int16_t boxW = (W * 3) / 4;
      const int16_t boxH = (H >= 56) ? 30 : 24;
      const int16_t boxX = (W - boxW) / 2;
      const int16_t boxY = (H - boxH) / 2;
      r.fillRect(boxX, boxY, boxW, boxH, Color::OFF);
      r.drawRoundRect(boxX, boxY, boxW, boxH, 3, Color::ON);

      const uint8_t myScore = (twoPlayer_ && !isHost_) ? rightScore_ : leftScore_;
      const uint8_t oppScore = (twoPlayer_ && !isHost_) ? leftScore_ : rightScore_;
      const char* headline = peerLost_ ? "PEER LOST" : ((myScore > oppScore) ? "YOU WIN!" : "GAME OVER");
      r.drawTextCentered(boxY + 4, headline, 1, Color::ON);

      snprintf(buf, sizeof(buf), "SCR:%lu +%uC",
               static_cast<unsigned long>(finalScore_),
               static_cast<unsigned>(coinsEarned_));
      r.drawTextCentered(boxY + 15, buf, 1, Color::ON);
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    GameScoreResult res;
    res.score = finalScore_;
    res.coinsEarned = coinsEarned_;
    res.isNewHighScore = isNewHigh_;
    return res;
  }

private:
  // Static state (kept compact, <= 320 bytes)
  float    leftPadY_      = 0.5f;
  float    rightPadY_     = 0.5f;
  float    ballX_         = 0.5f;
  float    ballY_         = 0.5f;
  float    ballVx_        = 0.55f;
  float    ballVy_        = 0.25f;
  float    aiTargetY_     = 0.5f;
  float    aiErrorOffset_ = 0.0f;
  float    trailX_[3]     = {0.5f, 0.5f, 0.5f};
  float    trailY_[3]     = {0.5f, 0.5f, 0.5f};

  uint32_t rngState_      = 1;
  uint32_t myPeerId_      = 1;
  uint32_t prevHighScore_ = 0;
  uint32_t finalScore_    = 0;
  uint32_t elapsedMs_     = 0;

  uint16_t phaseTimerMs_  = 0;
  uint16_t syncTimerMs_   = 0;
  uint16_t peerSilentMs_  = 0;
  uint16_t scoreFlashMs_  = 0;
  uint16_t totalHits_     = 0;
  uint16_t coinsEarned_   = 0;

  uint8_t  phase_         = PHASE_SERVE;
  uint8_t  leftScore_     = 0;
  uint8_t  rightScore_    = 0;
  uint8_t  rally_         = 0;
  uint8_t  bestRally_     = 0;
  uint8_t  txSeq_         = 0;
  uint8_t  lastScoredSide_= 0;
  int8_t   serveDir_      = 1;

  bool     twoPlayer_     = false;
  bool     isHost_        = true;
  bool     peerLinked_    = false;
  bool     peerLost_      = false;
  bool     finished_      = false;
  bool     isNewHigh_     = false;

  static constexpr float padHalfH_ = 0.145f; // Paddle height = 29% of playfield height

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  float randFloat01() {
    return static_cast<float>(nextRand() & 0xFFFFu) / 65535.0f;
  }

  static void clampPaddle(float& py) {
    if (py < padHalfH_) py = padHalfH_;
    if (py > 1.0f - padHalfH_) py = 1.0f - padHalfH_;
  }

  void pushTrail() {
    trailX_[2] = trailX_[1]; trailY_[2] = trailY_[1];
    trailX_[1] = trailX_[0]; trailY_[1] = trailY_[0];
    trailX_[0] = ballX_;     trailY_[0] = ballY_;
  }

  void resetBall(int8_t dirX) {
    ballX_ = 0.5f;
    ballY_ = 0.25f + randFloat01() * 0.50f;
    float speed = 0.56f + static_cast<float>(leftScore_ + rightScore_) * 0.025f;
    if (speed > 0.85f) speed = 0.85f;
    float angle = (randFloat01() - 0.5f) * 1.05f; // +-0.52 rad
    ballVx_ = static_cast<float>(dirX) * speed * cosf(angle);
    ballVy_ = speed * sinf(angle);
    rally_ = 0;
    serveDir_ = dirX;
    for (uint8_t i = 0; i < 3; ++i) {
      trailX_[i] = ballX_;
      trailY_[i] = ballY_;
    }
    pickAiError();
  }

  void pickAiError() {
    // AI error shrinks as player gets closer to winning
    float maxErr = 0.14f - static_cast<float>(leftScore_) * 0.015f;
    if (maxErr < 0.03f) maxErr = 0.03f;
    aiErrorOffset_ = (randFloat01() * 2.0f - 1.0f) * maxErr;
  }

  void updateLocalPaddle(SystemContext& ctx, float& padY, float dt) {
    constexpr float kPadSpeed = 1.25f; // normalized height per second
    bool leftHeld  = ctx.input ? ctx.input->isLeftHeld() : false;
    bool rightHeld = ctx.input ? ctx.input->isRightHeld() : false;

    if (leftHeld && !rightHeld) {
      padY -= kPadSpeed * dt;
    } else if (rightHeld && !leftHeld) {
      padY += kPadSpeed * dt;
    } else if (ctx.motion) {
      ImuSnapshot imu = ctx.motion->getSnapshot();
      if (imu.sensorHealthy) {
        float tilt = imu.rollDeg;
        if (fabsf(tilt) > 7.5f) {
          float norm = (tilt > 0.0f ? (tilt - 7.5f) : (tilt + 7.5f)) / 26.0f;
          if (norm > 1.0f) norm = 1.0f;
          if (norm < -1.0f) norm = -1.0f;
          padY += norm * kPadSpeed * dt;
        }
      }
    }
    clampPaddle(padY);
  }

  void updateAdaptiveAi(float dt) {
    // Adaptive AI speed scales with player score & rally length
    float aiSpeed = 0.62f + static_cast<float>(leftScore_) * 0.065f +
                    static_cast<float>(rally_ < 8 ? rally_ : 8) * 0.025f;
    if (aiSpeed > 1.15f) aiSpeed = 1.15f;

    if (ballVx_ > 0.0f) {
      aiTargetY_ = ballY_ + aiErrorOffset_;
    } else {
      aiTargetY_ = 0.50f;
    }

    float diff = aiTargetY_ - rightPadY_;
    float step = aiSpeed * dt;
    if (fabsf(diff) <= step) {
      rightPadY_ = aiTargetY_;
    } else {
      rightPadY_ += (diff > 0.0f) ? step : -step;
    }
    clampPaddle(rightPadY_);
  }

  void stepBallPhysics(SystemContext& ctx, float dt) {
    ballX_ += ballVx_ * dt;
    ballY_ += ballVy_ * dt;
    pushTrail();

    // Top / Bottom wall bounce
    if (ballY_ <= 0.04f) {
      ballY_ = 0.04f;
      ballVy_ = fabsf(ballVy_);
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
    } else if (ballY_ >= 0.96f) {
      ballY_ = 0.96f;
      ballVy_ = -fabsf(ballVy_);
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
    }

    // Left paddle collision
    constexpr float kLeftFace  = 0.075f;
    constexpr float kRightFace = 0.925f;
    const float hitBand = padHalfH_ + 0.055f;

    if (ballVx_ < 0.0f && ballX_ <= kLeftFace && ballX_ >= 0.02f) {
      float rel = ballY_ - leftPadY_;
      if (fabsf(rel) <= hitBand) {
        ballX_ = kLeftFace;
        float normRel = rel / hitBand;
        float speed = sqrtf(ballVx_ * ballVx_ + ballVy_ * ballVy_) * 1.055f;
        if (speed > 1.25f) speed = 1.25f;
        float angle = normRel * 1.02f;
        ballVx_ = speed * cosf(angle);
        ballVy_ = speed * sinf(angle);
        ++rally_;
        ++totalHits_;
        if (rally_ > bestRally_) bestRally_ = rally_;
        pickAiError();
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
      }
    }

    // Right paddle collision
    if (ballVx_ > 0.0f && ballX_ >= kRightFace && ballX_ <= 0.98f) {
      float rel = ballY_ - rightPadY_;
      if (fabsf(rel) <= hitBand) {
        ballX_ = kRightFace;
        float normRel = rel / hitBand;
        float speed = sqrtf(ballVx_ * ballVx_ + ballVy_ * ballVy_) * 1.055f;
        if (speed > 1.25f) speed = 1.25f;
        float angle = normRel * 1.02f;
        ballVx_ = -speed * cosf(angle);
        ballVy_ = speed * sinf(angle);
        ++rally_;
        if (rally_ > bestRally_) bestRally_ = rally_;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
      }
    }

    // Scoring
    if (ballX_ < 0.0f) {
      ++rightScore_;
      lastScoredSide_ = 1;
      onPointScored(ctx, -1);
    } else if (ballX_ > 1.0f) {
      ++leftScore_;
      lastScoredSide_ = 0;
      onPointScored(ctx, 1);
    }
  }

  void onPointScored(SystemContext& ctx, int8_t nextServeDir) {
    scoreFlashMs_ = 650;
    if (leftScore_ >= PONG_WIN_SCORE || rightScore_ >= PONG_WIN_SCORE) {
      enterGameOver(ctx);
      if (twoPlayer_ && isHost_) {
        sendHostState(ctx);
      }
    } else {
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
      resetBall(nextServeDir);
      phase_ = PHASE_SERVE;
      phaseTimerMs_ = 600;
    }
  }

  void enterGameOver(SystemContext& ctx) {
    phase_ = PHASE_OVER;
    phaseTimerMs_ = 0;
    const uint8_t myScore  = (twoPlayer_ && !isHost_) ? rightScore_ : leftScore_;
    const uint8_t oppScore = (twoPlayer_ && !isHost_) ? leftScore_ : rightScore_;
    const bool won = (myScore > oppScore) && !peerLost_;

    finalScore_ = static_cast<uint32_t>(myScore) * 100u
                + static_cast<uint32_t>(bestRally_) * 15u
                + static_cast<uint32_t>(totalHits_) * 5u
                + (won ? 300u : 0u);
    coinsEarned_ = static_cast<uint16_t>(myScore * 2u + (won ? 10u : 0u) + (bestRally_ / 3u));
    if (coinsEarned_ == 0 && totalHits_ >= 2) coinsEarned_ = 1;
    isNewHigh_ = (finalScore_ > prevHighScore_);

    if (ctx.audio) {
      ctx.audio->play(won ? SoundEffect::GAME_WIN : SoundEffect::GAME_OVER);
    }
  }

  // ===== ESP-NOW 2P Networking =====
  static uint8_t floatToU8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return static_cast<uint8_t>(v * 255.0f + 0.5f);
  }

  static float u8ToFloat(uint8_t b) {
    return static_cast<float>(b) / 255.0f;
  }

  static int8_t velToI8(float v) {
    float scaled = v * 90.0f;
    if (scaled > 127.0f) scaled = 127.0f;
    if (scaled < -127.0f) scaled = -127.0f;
    return static_cast<int8_t>(scaled);
  }

  static float i8ToVel(int8_t b) {
    return static_cast<float>(b) / 90.0f;
  }

  void sendHello(SystemContext& ctx) {
    if (!ctx.espnow || !ctx.espnow->isRunning()) return;
    EspNowGamePacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.gameId = PONG_GAME_ID;
    pkt.seq = txSeq_++;
    pkt.payload[0] = PKT_HELLO;
    pkt.payload[1] = static_cast<uint8_t>(myPeerId_ & 0xFFu);
    pkt.payload[2] = static_cast<uint8_t>((myPeerId_ >> 8) & 0xFFu);
    pkt.payload[3] = static_cast<uint8_t>((myPeerId_ >> 16) & 0xFFu);
    pkt.payload[4] = static_cast<uint8_t>((myPeerId_ >> 24) & 0xFFu);
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendHostState(SystemContext& ctx) {
    if (!ctx.espnow || !ctx.espnow->isRunning()) return;
    EspNowGamePacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.gameId = PONG_GAME_ID;
    pkt.seq = txSeq_++;
    pkt.payload[0] = PKT_HOST_STATE;
    pkt.payload[1] = floatToU8(leftPadY_);
    pkt.payload[2] = floatToU8(ballX_);
    pkt.payload[3] = floatToU8(ballY_);
    pkt.payload[4] = static_cast<uint8_t>(velToI8(ballVx_));
    pkt.payload[5] = static_cast<uint8_t>(velToI8(ballVy_));
    pkt.payload[6] = leftScore_;
    pkt.payload[7] = rightScore_;
    pkt.payload[8] = phase_;
    pkt.payload[9] = rally_;
    pkt.payload[10] = lastScoredSide_;
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendGuestInput(SystemContext& ctx) {
    if (!ctx.espnow || !ctx.espnow->isRunning()) return;
    EspNowGamePacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.gameId = PONG_GAME_ID;
    pkt.seq = txSeq_++;
    pkt.payload[0] = PKT_GUEST_INPUT;
    pkt.payload[1] = floatToU8(rightPadY_);
    ctx.espnow->sendGamePacket(pkt);
  }

  void processEspNowRx(SystemContext& ctx, uint32_t dtMs) {
    if (!ctx.espnow || !ctx.espnow->isRunning()) return;
    bool gotPacket = false;
    EspNowGamePacket pkt;
    for (uint8_t n = 0; n < 8 && ctx.espnow->popGamePacket(pkt); ++n) {
      if (pkt.gameId != PONG_GAME_ID) continue;
      gotPacket = true;
      const uint8_t kind = pkt.payload[0];

      if (kind == PKT_HELLO) {
        uint32_t peerId = static_cast<uint32_t>(pkt.payload[1])
                        | (static_cast<uint32_t>(pkt.payload[2]) << 8)
                        | (static_cast<uint32_t>(pkt.payload[3]) << 16)
                        | (static_cast<uint32_t>(pkt.payload[4]) << 24);
        if (peerId == myPeerId_) {
          myPeerId_ = nextRand() | 1u;
          sendHello(ctx);
          continue;
        }
        if (phase_ == PHASE_WAIT_2P) {
          isHost_ = (myPeerId_ > peerId);
          peerLinked_ = true;
          peerSilentMs_ = 0;
          phase_ = PHASE_SERVE;
          phaseTimerMs_ = 700;
          if (ctx.audio) ctx.audio->play(SoundEffect::UI_CONFIRM);
          if (isHost_) {
            sendHostState(ctx);
          } else {
            sendGuestInput(ctx);
          }
        }
      } else if (kind == PKT_GUEST_INPUT && isHost_) {
        peerLinked_ = true;
        rightPadY_ = u8ToFloat(pkt.payload[1]);
        clampPaddle(rightPadY_);
      } else if (kind == PKT_HOST_STATE && !isHost_) {
        peerLinked_ = true;
        leftPadY_ = u8ToFloat(pkt.payload[1]);
        clampPaddle(leftPadY_);
        ballX_ = u8ToFloat(pkt.payload[2]);
        ballY_ = u8ToFloat(pkt.payload[3]);
        ballVx_ = i8ToVel(static_cast<int8_t>(pkt.payload[4]));
        ballVy_ = i8ToVel(static_cast<int8_t>(pkt.payload[5]));
        uint8_t newL = pkt.payload[6];
        uint8_t newR = pkt.payload[7];
        if (newL != leftScore_ || newR != rightScore_) {
          leftScore_ = newL;
          rightScore_ = newR;
          lastScoredSide_ = pkt.payload[10];
          scoreFlashMs_ = 650;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
        }
        uint8_t newRally = pkt.payload[9];
        if (newRally > rally_) {
          ++totalHits_;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
        }
        rally_ = newRally;
        if (rally_ > bestRally_) bestRally_ = rally_;
        pushTrail();

        uint8_t hostPhase = pkt.payload[8];
        if (hostPhase == PHASE_OVER && phase_ != PHASE_OVER) {
          enterGameOver(ctx);
        } else if (hostPhase == PHASE_PLAY || hostPhase == PHASE_SERVE) {
          phase_ = hostPhase;
        }
      }
    }

    if (gotPacket) {
      peerSilentMs_ = 0;
    } else if (peerLinked_ && phase_ != PHASE_OVER) {
      peerSilentMs_ = (peerSilentMs_ + dtMs < 60000u)
                          ? static_cast<uint16_t>(peerSilentMs_ + dtMs)
                          : 60000u;
      if (peerSilentMs_ >= PEER_TIMEOUT_MS) {
        peerLost_ = true;
        enterGameOver(ctx);
      }
    }
  }

  // ===== Drawing Helpers =====
  void drawPetPaddle(IRenderer& r, int16_t x, int16_t y, int16_t w, int16_t h, bool isLeft) const {
    r.fillRoundRect(x, y, w, h, 1, Color::ON);
    // Cute pet ear nubs on the outer side of paddle
    int16_t earX = isLeft ? (x - 1) : (x + w);
    r.drawPixel(earX, y + 1, Color::ON);
    r.drawPixel(earX, y + h - 2, Color::ON);
  }

  void drawWait2P(IRenderer& r, int16_t W, int16_t H) const {
    r.drawRoundRect(2, 2, W - 4, H - 4, 4, Color::ON);
    r.drawTextCentered(H / 6, "PET PONG 2P", 1, Color::ON);

    uint8_t dots = static_cast<uint8_t>((elapsedMs_ / 350u) % 4u);
    char waitMsg[20];
    snprintf(waitMsg, sizeof(waitMsg), "LINKING%.*s", static_cast<int>(dots), "...");
    r.drawTextCentered(H / 2 - 4, waitMsg, 1, Color::ON);

    r.drawTextCentered(H - 14, "CHORD: SOLO AI", 1, Color::ON);
  }
};

static_assert(sizeof(GamePong) <= 320, "GamePong static state exceeds 320 bytes");

} // namespace

IGame* getGame_Pong() {
  static GamePong instance;
  return &instance;
}
