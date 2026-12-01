#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t  kGameId        = 12;
constexpr uint8_t  kTotalRounds   = 5;
constexpr uint16_t kFalseStartVal = 0xFFFF;
constexpr uint16_t kTimeoutVal    = 2000;
constexpr uint16_t kPenaltyMs     = 999;

// ESP-NOW packet opcodes (payload[0])
constexpr uint8_t kPktHello      = 0x01;
constexpr uint8_t kPktRoundStart = 0x02;
constexpr uint8_t kPktResult     = 0x03;

static inline uint16_t readU16LE(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline void writeU16LE(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static inline uint32_t readU32LE(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void writeU32LE(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
  p[2] = (uint8_t)((v >> 16) & 0xFF);
  p[3] = (uint8_t)((v >> 24) & 0xFF);
}

enum class PetMoodIcon : uint8_t {
  NEUTRAL = 0,
  TENSE,
  GO_HYPED,
  DIZZY,
  HAPPY,
  CROWN
};

static void drawMiniPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, PetMoodIcon mood, Color c = Color::ON) {
  // Cute cat/mochi ears
  r.drawTriangle(cx - rad + 1, cy - rad + 2,
                 cx - rad + 2, cy - rad - 4,
                 cx - rad / 3, cy - rad + 1, c);
  r.drawTriangle(cx + rad - 1, cy - rad + 2,
                 cx + rad - 2, cy - rad - 4,
                 cx + rad / 3, cy - rad + 1, c);
  // Head outline
  r.drawCircle(cx, cy, rad, c);

  if (mood == PetMoodIcon::CROWN) {
    int16_t topY = cy - rad - 2;
    r.drawLine(cx - 5, topY, cx + 5, topY, c);
    r.drawLine(cx - 5, topY, cx - 5, topY - 4, c);
    r.drawLine(cx - 5, topY - 4, cx - 2, topY - 2, c);
    r.drawLine(cx - 2, topY - 2, cx, topY - 5, c);
    r.drawLine(cx, topY - 5, cx + 2, topY - 2, c);
    r.drawLine(cx + 2, topY - 2, cx + 5, topY - 4, c);
    r.drawLine(cx + 5, topY - 4, cx + 5, topY, c);
  }

  const int16_t ex = rad / 3 + 1;
  const int16_t ey = cy - 2;
  switch (mood) {
    case PetMoodIcon::TENSE:
      // Narrow squinting eyes + flat mouth
      r.drawLine(cx - ex - 2, ey, cx - ex + 2, ey, c);
      r.drawLine(cx + ex - 2, ey, cx + ex + 2, ey, c);
      r.drawLine(cx - 3, cy + 4, cx + 3, cy + 4, c);
      break;
    case PetMoodIcon::GO_HYPED:
      // Big surprised eyes + open O mouth
      r.fillCircle(cx - ex, ey, 2, c);
      r.fillCircle(cx + ex, ey, 2, c);
      r.drawCircle(cx, cy + 4, 2, c);
      break;
    case PetMoodIcon::DIZZY:
      // X eyes + wavy frown
      r.drawLine(cx - ex - 2, ey - 2, cx - ex + 2, ey + 2, c);
      r.drawLine(cx - ex + 2, ey - 2, cx - ex - 2, ey + 2, c);
      r.drawLine(cx + ex - 2, ey - 2, cx + ex + 2, ey + 2, c);
      r.drawLine(cx + ex + 2, ey - 2, cx + ex - 2, ey + 2, c);
      r.drawLine(cx - 3, cy + 5, cx, cy + 3, c);
      r.drawLine(cx, cy + 3, cx + 3, cy + 5, c);
      break;
    case PetMoodIcon::HAPPY:
    case PetMoodIcon::CROWN:
      // Happy ^ ^ eyes + smile
      r.drawLine(cx - ex - 2, ey + 1, cx - ex, ey - 2, c);
      r.drawLine(cx - ex, ey - 2, cx - ex + 2, ey + 1, c);
      r.drawLine(cx + ex - 2, ey + 1, cx + ex, ey - 2, c);
      r.drawLine(cx + ex, ey - 2, cx + ex + 2, ey + 1, c);
      r.drawLine(cx - 3, cy + 3, cx, cy + 5, c);
      r.drawLine(cx, cy + 5, cx + 3, cy + 3, c);
      break;
    case PetMoodIcon::NEUTRAL:
    default:
      r.fillCircle(cx - ex, ey, 1, c);
      r.fillCircle(cx + ex, ey, 1, c);
      r.drawLine(cx - 2, cy + 4, cx + 2, cy + 4, c);
      break;
  }
}

class ReactionTimeGame final : public IGame {
public:
  uint8_t gameId() const override { return kGameId; }
  const char* name() const override { return "Reaction Duel"; }
  uint8_t controlSchemes() const override {
    return CTRL_TOUCH_2BTN | CTRL_SHAKE_SWING | CTRL_ESPNOW_2P;
  }
  const char* controlHint() const override { return "Tap/Shake on GO! 2P OK"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    memset(&myTimes_, 0, sizeof(myTimes_));
    memset(&peerTimes_, 0, sizeof(peerTimes_));
    memset(&peerReceived_, 0, sizeof(peerReceived_));

    rngState_ = esp_random() ^ millis() ^ 0xA511E9B3UL;
    if (rngState_ == 0) rngState_ = 0x13572468UL;

    prevBest_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g12", 0) : 0;
    round_ = 0;
    falseStarts_ = 0;
    myWins_ = 0;
    peerWins_ = 0;
    seq_ = 1;
    phaseElapsedMs_ = 0;
    netTxAccumMs_ = 0;
    waitTargetMs_ = 1800;
    pendingNextRound_ = 0xFF;
    pendingNextWaitMs_ = 0;
    goStartMs_ = 0;
    finished_ = false;
    result_ = {0, 0, false};
    rawTouchPrev_ = isAnyTouchHeld(ctx);
    touchReleasedSinceArmed_ = !rawTouchPrev_;
    localId_ = nextRand() | 1UL;
    peerId_ = 0;
    isHost_ = false;
    twoPlayerActive_ = false;

    if (twoPlayerMode && ctx.espnow) {
      if (!ctx.espnow->isRunning()) {
        ctx.espnow->start();
      }
      if (ctx.espnow->isRunning()) {
        // Drain any stale packets
        EspNowGamePacket junk;
        while (ctx.espnow->popGamePacket(junk)) {}
        twoPlayerActive_ = true;
        phase_ = Phase::WAIT_PEER;
        sendHello(ctx);
        return;
      }
    }

    phase_ = Phase::INTRO;
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_) return;

    if (ev.type == EventType::INPUT_GESTURE) {
      const InputGesture g = ev.data.input.gesture;
      const bool isTap = (g == InputGesture::TAP_L || g == InputGesture::TAP_R ||
                          g == InputGesture::DOUBLE_TAP_L || g == InputGesture::DOUBLE_TAP_R ||
                          g == InputGesture::CHORD_BOTH);

      if (phase_ == Phase::WAIT_PEER) {
        if (g == InputGesture::TAP_L || g == InputGesture::LONG_PRESS_L) {
          // Allow user to drop into Solo mode immediately
          twoPlayerActive_ = false;
          phase_ = Phase::INTRO;
          phaseElapsedMs_ = 0;
          playFx(ctx, SoundEffect::UI_CLICK);
        }
        return;
      }

      if (phase_ == Phase::INTRO && isTap && phaseElapsedMs_ >= 250) {
        beginRound(ctx);
        return;
      }

      if (phase_ == Phase::ARMED && isTap && phaseElapsedMs_ >= 180) {
        triggerFalseStart(ctx);
        return;
      }

      if (phase_ == Phase::GO_SIGNAL && isTap) {
        triggerReaction(ctx, millis());
        return;
      }

      if (phase_ == Phase::ROUND_RESULT && isTap && !twoPlayerActive_ && phaseElapsedMs_ >= 550) {
        advanceAfterRound(ctx);
        return;
      }

      if (phase_ == Phase::SUMMARY && isTap && phaseElapsedMs_ >= 650) {
        finished_ = true;
        playFx(ctx, SoundEffect::UI_CONFIRM);
        return;
      }
    } else if (ev.type == EventType::MOTION_GESTURE) {
      const MotionGesture mg = ev.data.motion.gesture;
      const bool isShake = (mg == MotionGesture::SHAKE_LIGHT ||
                            mg == MotionGesture::SHAKE_HARD ||
                            mg == MotionGesture::JUMP ||
                            mg == MotionGesture::BODY_TAP_SINGLE ||
                            mg == MotionGesture::BODY_TAP_DOUBLE);
      if (!isShake) return;

      if (phase_ == Phase::ARMED && phaseElapsedMs_ >= 220) {
        triggerFalseStart(ctx);
      } else if (phase_ == Phase::GO_SIGNAL) {
        triggerReaction(ctx, millis());
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 200) dtMs = 200;

    phaseElapsedMs_ += dtMs;
    netTxAccumMs_ += dtMs;

    if (twoPlayerActive_) {
      pollEspNow(ctx);
    }

    // Sub-frame-latency raw capacitive edge detection during ARMED & GO_SIGNAL
    const bool rawNow = isAnyTouchHeld(ctx);
    const bool rawRising = rawNow && !rawTouchPrev_;
    if (!rawNow) {
      touchReleasedSinceArmed_ = true;
    }

    if (phase_ == Phase::ARMED && rawRising && touchReleasedSinceArmed_ && phaseElapsedMs_ >= 200) {
      rawTouchPrev_ = rawNow;
      triggerFalseStart(ctx);
      return;
    }

    if (phase_ == Phase::GO_SIGNAL && rawRising) {
      rawTouchPrev_ = rawNow;
      triggerReaction(ctx, millis());
      return;
    }
    rawTouchPrev_ = rawNow;

    switch (phase_) {
      case Phase::WAIT_PEER:
        if (netTxAccumMs_ >= 350) {
          netTxAccumMs_ = 0;
          sendHello(ctx);
        }
        break;

      case Phase::INTRO:
        if (phaseElapsedMs_ >= 950) {
          beginRound(ctx);
        }
        break;

      case Phase::WAIT_ROUND_SYNC:
        if (phaseElapsedMs_ >= 4200) {
          // Peer didn't send next round start; proceed locally to avoid soft-lock
          waitTargetMs_ = randomWaitMs();
          enterArmed(ctx);
        }
        break;

      case Phase::ARMED:
        if (twoPlayerActive_ && isHost_ && netTxAccumMs_ >= 300 && phaseElapsedMs_ < 1200) {
          netTxAccumMs_ = 0;
          sendRoundStart(ctx, round_, waitTargetMs_);
        }
        if (phaseElapsedMs_ >= waitTargetMs_) {
          phase_ = Phase::GO_SIGNAL;
          phaseElapsedMs_ = 0;
          goStartMs_ = millis();
          playFx(ctx, SoundEffect::PET_SURPRISE);
        }
        break;

      case Phase::GO_SIGNAL: {
        const uint32_t elapsed = (uint32_t)(millis() - goStartMs_);
        if (elapsed >= kTimeoutVal) {
          myTimes_[round_] = kTimeoutVal;
          playFx(ctx, SoundEffect::GAME_OVER);
          enterRoundResult(ctx);
        }
        break;
      }

      case Phase::ROUND_RESULT:
        if (twoPlayerActive_) {
          if (netTxAccumMs_ >= 300) {
            netTxAccumMs_ = 0;
            sendRoundResult(ctx, round_, myTimes_[round_]);
          }
          const bool gotPeer = peerReceived_[round_];
          if ((gotPeer && phaseElapsedMs_ >= 1500) || phaseElapsedMs_ >= 5500) {
            if (!gotPeer) {
              peerTimes_[round_] = kTimeoutVal;
              peerReceived_[round_] = true;
            }
            tally2PRound();
            advanceAfterRound(ctx);
          }
        } else {
          if (phaseElapsedMs_ >= 1550) {
            advanceAfterRound(ctx);
          }
        }
        break;

      case Phase::SUMMARY:
        if (phaseElapsedMs_ >= 4000) {
          finished_ = true;
        }
        break;
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    r.clear(Color::OFF);
    const int16_t w = r.width();
    const int16_t h = r.height();

    // Top HUD bar (rounds progress + mode tag)
    drawHud(r, w, h);

    const int16_t bodyTop = 12;
    const int16_t bodyH = h - bodyTop;
    const int16_t midY = bodyTop + bodyH / 2;

    switch (phase_) {
      case Phase::WAIT_PEER: {
        drawMiniPet(r, w / 2, bodyTop + 17, 10, PetMoodIcon::NEUTRAL);
        // Animated radar arcs
        const uint8_t ring = (uint8_t)((phaseElapsedMs_ / 250) % 3);
        for (uint8_t i = 0; i <= ring; ++i) {
          r.drawCircle(w / 2, bodyTop + 17, (int16_t)(13 + i * 3), Color::ON);
        }
        r.drawTextCentered(h - 20, "2P WAIT PEER..", 1);
        r.drawTextCentered(h - 10, "L: Play Solo", 1);
        break;
      }

      case Phase::INTRO: {
        drawMiniPet(r, w / 2, bodyTop + 16, 10, PetMoodIcon::HAPPY);
        r.drawTextCentered(h - 22, twoPlayerActive_ ? "2P REFLEX DUEL!" : "REACTION DUEL!", 1);
        r.drawTextCentered(h - 11, "Tap/Shake on GO", 1);
        break;
      }

      case Phase::WAIT_ROUND_SYNC: {
        drawMiniPet(r, w / 2, midY - 4, 10, PetMoodIcon::TENSE);
        r.drawTextCentered(h - 12, "SYNCING PEER...", 1);
        break;
      }

      case Phase::ARMED: {
        drawMiniPet(r, w / 2, bodyTop + 16, 10, PetMoodIcon::TENSE);
        r.drawTextCentered(h - 21, "WAIT FOR GO...", 1);
        // Subtle breathing dots
        const uint8_t dots = (uint8_t)((phaseElapsedMs_ / 260) % 4);
        const int16_t baseX = w / 2 - 12;
        for (uint8_t i = 0; i < 3; ++i) {
          if (i < dots) r.fillCircle(baseX + i * 12, h - 7, 2, Color::ON);
          else          r.drawCircle(baseX + i * 12, h - 7, 2, Color::ON);
        }
        break;
      }

      case Phase::GO_SIGNAL: {
        // High-contrast inverted flash banner so reaction trigger is unmistakable
        r.fillRect(0, bodyTop, w, bodyH, Color::ON);
        drawMiniPet(r, 22, midY, 10, PetMoodIcon::GO_HYPED, Color::OFF);
        r.drawText(w / 2 - 14, midY - 8, "GO!", 2, Color::OFF);
        // Starburst rays on right
        const int16_t sx = w - 20;
        r.drawLine(sx - 8, midY, sx + 8, midY, Color::OFF);
        r.drawLine(sx, midY - 8, sx, midY + 8, Color::OFF);
        r.drawLine(sx - 6, midY - 6, sx + 6, midY + 6, Color::OFF);
        r.drawLine(sx - 6, midY + 6, sx + 6, midY - 6, Color::OFF);
        break;
      }

      case Phase::ROUND_RESULT: {
        const uint16_t t = myTimes_[round_];
        char line1[24];
        char line2[24];
        PetMoodIcon mood = PetMoodIcon::HAPPY;

        if (t == kFalseStartVal) {
          snprintf(line1, sizeof(line1), "TOO EARLY!");
          snprintf(line2, sizeof(line2), "PENALTY +%ums", (unsigned)kPenaltyMs);
          mood = PetMoodIcon::DIZZY;
        } else if (t >= kTimeoutVal) {
          snprintf(line1, sizeof(line1), "TOO SLOW!");
          snprintf(line2, sizeof(line2), "%u ms", (unsigned)t);
          mood = PetMoodIcon::DIZZY;
        } else {
          snprintf(line1, sizeof(line1), "%u ms", (unsigned)t);
          if (t < 190)      snprintf(line2, sizeof(line2), "LIGHTNING!");
          else if (t < 270) snprintf(line2, sizeof(line2), "SUPER FAST!");
          else if (t < 380) snprintf(line2, sizeof(line2), "NICE REFLEX");
          else              snprintf(line2, sizeof(line2), "KEEP TRYING");
          mood = (t < 270) ? PetMoodIcon::CROWN : PetMoodIcon::HAPPY;
        }

        drawMiniPet(r, 20, midY, 10, mood);
        r.drawText(38, bodyTop + 6, line1, (t != kFalseStartVal && t < kTimeoutVal) ? 2 : 1);

        if (twoPlayerActive_) {
          if (peerReceived_[round_]) {
            const uint16_t pt = peerTimes_[round_];
            const uint16_t meEff = effectiveMs(t);
            const uint16_t peerEff = effectiveMs(pt);
            const char* tag = (meEff < peerEff) ? "WIN!" : ((meEff > peerEff) ? "LOSE" : "TIE");
            if (pt == kFalseStartVal) {
              snprintf(line2, sizeof(line2), "FOE:EARLY %s", tag);
            } else {
              snprintf(line2, sizeof(line2), "FOE:%u %s", (unsigned)pt, tag);
            }
          } else {
            snprintf(line2, sizeof(line2), "FOE: waiting...");
          }
          r.drawText(38, bodyTop + 26, line2, 1);
        } else {
          r.drawText(38, bodyTop + 26, line2, 1);
        }
        break;
      }

      case Phase::SUMMARY: {
        const uint16_t avg = computeAvgMs();
        char buf1[24];
        char buf2[24];
        char buf3[24];

        PetMoodIcon mood = PetMoodIcon::HAPPY;
        if (twoPlayerActive_) {
          if (myWins_ > peerWins_) {
            snprintf(buf1, sizeof(buf1), "YOU WIN %u-%u!", (unsigned)myWins_, (unsigned)peerWins_);
            mood = PetMoodIcon::CROWN;
          } else if (myWins_ < peerWins_) {
            snprintf(buf1, sizeof(buf1), "FOE WINS %u-%u", (unsigned)peerWins_, (unsigned)myWins_);
            mood = PetMoodIcon::DIZZY;
          } else {
            snprintf(buf1, sizeof(buf1), "TIE DUEL %u-%u", (unsigned)myWins_, (unsigned)peerWins_);
            mood = PetMoodIcon::HAPPY;
          }
        } else {
          snprintf(buf1, sizeof(buf1), "%s", result_.isNewHighScore ? "NEW BEST!" : "FINISHED!");
          mood = result_.isNewHighScore ? PetMoodIcon::CROWN : PetMoodIcon::HAPPY;
        }

        snprintf(buf2, sizeof(buf2), "AVG:%ums", (unsigned)avg);
        snprintf(buf3, sizeof(buf3), "PTS:%lu +%uC",
                 (unsigned long)result_.score, (unsigned)result_.coinsEarned);

        drawMiniPet(r, 18, midY + 2, 10, mood);
        r.drawText(34, bodyTop + 3, buf1, 1);
        r.drawText(34, bodyTop + 17, buf2, 1);
        r.drawText(34, bodyTop + 31, buf3, 1);
        break;
      }
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }
  GameScoreResult result() const override { return result_; }

private:
  enum class Phase : uint8_t {
    WAIT_PEER = 0,
    INTRO,
    WAIT_ROUND_SYNC,
    ARMED,
    GO_SIGNAL,
    ROUND_RESULT,
    SUMMARY
  };

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  uint16_t randomWaitMs() {
    return (uint16_t)(1350 + (nextRand() % 2250));
  }

  static bool isAnyTouchHeld(SystemContext& ctx) {
    return ctx.input && (ctx.input->isLeftHeld() || ctx.input->isRightHeld());
  }

  static void playFx(SystemContext& ctx, SoundEffect fx) {
    if (ctx.audio) ctx.audio->play(fx);
  }

  static uint16_t effectiveMs(uint16_t raw) {
    return (raw == kFalseStartVal) ? (uint16_t)(kTimeoutVal + kPenaltyMs) : raw;
  }

  void drawHud(IRenderer& r, int16_t w, int16_t h) const {
    (void)h;
    char leftBuf[16];
    if (phase_ == Phase::SUMMARY) {
      snprintf(leftBuf, sizeof(leftBuf), "%s", twoPlayerActive_ ? "2P DUEL" : "RESULT");
    } else {
      const uint8_t dispR = (round_ < kTotalRounds) ? (uint8_t)(round_ + 1) : kTotalRounds;
      if (twoPlayerActive_) {
        snprintf(leftBuf, sizeof(leftBuf), "2P R%u/%u", (unsigned)dispR, (unsigned)kTotalRounds);
      } else {
        snprintf(leftBuf, sizeof(leftBuf), "R%u/%u", (unsigned)dispR, (unsigned)kTotalRounds);
      }
    }
    r.drawText(2, 1, leftBuf, 1);

    // 5 round indicator dots on top-right
    const int16_t startX = w - (kTotalRounds * 9) - 2;
    for (uint8_t i = 0; i < kTotalRounds; ++i) {
      const int16_t cx = startX + i * 9 + 3;
      if (i < round_ || (i == round_ && phase_ == Phase::ROUND_RESULT) || phase_ == Phase::SUMMARY) {
        if (myTimes_[i] == kFalseStartVal) {
          r.drawLine(cx - 2, 2, cx + 2, 6, Color::ON);
          r.drawLine(cx + 2, 2, cx - 2, 6, Color::ON);
        } else {
          r.fillCircle(cx, 4, 2, Color::ON);
        }
      } else if (i == round_) {
        r.drawCircle(cx, 4, 3, Color::ON);
      } else {
        r.drawCircle(cx, 4, 2, Color::ON);
      }
    }
    r.drawLine(0, 10, w - 1, 10, Color::ON);
  }

  void beginRound(SystemContext& ctx) {
    if (twoPlayerActive_) {
      if (isHost_) {
        waitTargetMs_ = randomWaitMs();
        sendRoundStart(ctx, round_, waitTargetMs_);
        enterArmed(ctx);
      } else if (pendingNextRound_ == round_) {
        waitTargetMs_ = pendingNextWaitMs_;
        pendingNextRound_ = 0xFF;
        enterArmed(ctx);
      } else {
        phase_ = Phase::WAIT_ROUND_SYNC;
        phaseElapsedMs_ = 0;
      }
    } else {
      waitTargetMs_ = randomWaitMs();
      enterArmed(ctx);
    }
  }

  void enterArmed(SystemContext& ctx) {
    phase_ = Phase::ARMED;
    phaseElapsedMs_ = 0;
    netTxAccumMs_ = 0;
    rawTouchPrev_ = isAnyTouchHeld(ctx);
    touchReleasedSinceArmed_ = !rawTouchPrev_;
  }

  void triggerFalseStart(SystemContext& ctx) {
    myTimes_[round_] = kFalseStartVal;
    falseStarts_++;
    playFx(ctx, SoundEffect::GAME_HIT);
    enterRoundResult(ctx);
  }

  void triggerReaction(SystemContext& ctx, uint32_t nowMs) {
    uint32_t dt = (uint32_t)(nowMs - goStartMs_);
    if (dt < 1) dt = 1;
    if (dt > kTimeoutVal) dt = kTimeoutVal;
    myTimes_[round_] = (uint16_t)dt;
    playFx(ctx, (dt < 300) ? SoundEffect::GAME_SCORE : SoundEffect::UI_CONFIRM);
    enterRoundResult(ctx);
  }

  void enterRoundResult(SystemContext& ctx) {
    phase_ = Phase::ROUND_RESULT;
    phaseElapsedMs_ = 0;
    netTxAccumMs_ = 0;
    if (twoPlayerActive_) {
      sendRoundResult(ctx, round_, myTimes_[round_]);
    }
  }

  void tally2PRound() {
    const uint16_t meEff = effectiveMs(myTimes_[round_]);
    const uint16_t peerEff = effectiveMs(peerTimes_[round_]);
    if (meEff < peerEff)      myWins_++;
    else if (meEff > peerEff) peerWins_++;
  }

  void advanceAfterRound(SystemContext& ctx) {
    if (round_ + 1 < kTotalRounds) {
      round_++;
      beginRound(ctx);
    } else {
      finalizeMatch(ctx);
    }
  }

  uint16_t computeAvgMs() const {
    uint32_t sum = 0;
    for (uint8_t i = 0; i < kTotalRounds; ++i) {
      sum += (myTimes_[i] == kFalseStartVal) ? kPenaltyMs : myTimes_[i];
    }
    return (uint16_t)(sum / kTotalRounds);
  }

  void finalizeMatch(SystemContext& ctx) {
    uint32_t score = 0;
    for (uint8_t i = 0; i < kTotalRounds; ++i) {
      const uint16_t t = myTimes_[i];
      if (t != kFalseStartVal && t < 1000) {
        score += (uint32_t)(1000 - t);
      }
    }
    const uint32_t penalty = (uint32_t)falseStarts_ * 120UL;
    score = (score > penalty) ? (score - penalty) : 0;

    uint16_t bonusCoins = 0;
    if (twoPlayerActive_ && myWins_ > peerWins_) {
      score += 500;
      bonusCoins = 15;
    }

    uint16_t coins = (uint16_t)(5 + (score / 150) + bonusCoins);
    if (coins > 60) coins = 60;

    result_.score = score;
    result_.coinsEarned = coins;
    result_.isNewHighScore = (score > prevBest_ && score > 0);

    playFx(ctx, (twoPlayerActive_ && myWins_ < peerWins_) ? SoundEffect::GAME_OVER : SoundEffect::GAME_WIN);
    phase_ = Phase::SUMMARY;
    phaseElapsedMs_ = 0;
  }

  void sendHello(SystemContext& ctx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktHello;
    writeU32LE(&pkt.payload[1], localId_);
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendRoundStart(SystemContext& ctx, uint8_t rIdx, uint16_t waitMs) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktRoundStart;
    pkt.payload[1] = rIdx;
    writeU16LE(&pkt.payload[2], waitMs);
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendRoundResult(SystemContext& ctx, uint8_t rIdx, uint16_t ms) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktResult;
    pkt.payload[1] = rIdx;
    writeU16LE(&pkt.payload[2], ms);
    ctx.espnow->sendGamePacket(pkt);
  }

  void pollEspNow(SystemContext& ctx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    while (ctx.espnow->popGamePacket(pkt)) {
      if (pkt.gameId != kGameId) continue;
      const uint8_t op = pkt.payload[0];

      if (op == kPktHello) {
        const uint32_t pid = readU32LE(&pkt.payload[1]);
        if (pid == 0) continue;
        if (pid == localId_) {
          localId_ = nextRand() | 1UL;
          sendHello(ctx);
          continue;
        }
        if (phase_ == Phase::WAIT_PEER) {
          peerId_ = pid;
          isHost_ = (localId_ > peerId_);
          sendHello(ctx); // Ensure peer hears us too
          playFx(ctx, SoundEffect::UI_CONFIRM);
          if (isHost_) {
            phase_ = Phase::INTRO;
            phaseElapsedMs_ = 0;
          } else {
            phase_ = Phase::WAIT_ROUND_SYNC;
            phaseElapsedMs_ = 0;
          }
        }
      } else if (op == kPktRoundStart) {
        const uint8_t rIdx = pkt.payload[1];
        const uint16_t rawWait = readU16LE(&pkt.payload[2]);
        const uint16_t validWait = (rawWait >= 1000 && rawWait <= 4500) ? rawWait : 2000;
        if (rIdx == round_ &&
            (phase_ == Phase::WAIT_PEER || phase_ == Phase::INTRO || phase_ == Phase::WAIT_ROUND_SYNC)) {
          isHost_ = false;
          waitTargetMs_ = validWait;
          enterArmed(ctx);
        } else if (!isHost_ && rIdx == (uint8_t)(round_ + 1) && rIdx < kTotalRounds) {
          pendingNextRound_ = rIdx;
          pendingNextWaitMs_ = validWait;
        }
      } else if (op == kPktResult) {
        const uint8_t rIdx = pkt.payload[1];
        const uint16_t ms = readU16LE(&pkt.payload[2]);
        if (rIdx < kTotalRounds) {
          peerTimes_[rIdx] = ms;
          peerReceived_[rIdx] = true;
        }
      }
    }
  }

  uint32_t rngState_ = 1;
  uint32_t prevBest_ = 0;
  uint32_t phaseElapsedMs_ = 0;
  uint32_t netTxAccumMs_ = 0;
  uint32_t goStartMs_ = 0;
  uint32_t localId_ = 1;
  uint32_t peerId_ = 0;

  GameScoreResult result_{0, 0, false};

  uint16_t myTimes_[kTotalRounds]{};
  uint16_t peerTimes_[kTotalRounds]{};
  uint16_t waitTargetMs_ = 1800;
  uint16_t pendingNextWaitMs_ = 0;

  bool peerReceived_[kTotalRounds]{};
  Phase phase_ = Phase::INTRO;
  uint8_t round_ = 0;
  uint8_t pendingNextRound_ = 0xFF;
  uint8_t falseStarts_ = 0;
  uint8_t myWins_ = 0;
  uint8_t peerWins_ = 0;
  uint8_t seq_ = 1;
  bool twoPlayerActive_ = false;
  bool isHost_ = false;
  bool rawTouchPrev_ = false;
  bool touchReleasedSinceArmed_ = true;
  bool finished_ = false;
};

static_assert(sizeof(ReactionTimeGame) <= 320, "ReactionTimeGame exceeds 320B state budget");

static ReactionTimeGame s_gameReactionTime;

}  // namespace

IGame* getGame_ReactionTime() {
  return &s_gameReactionTime;
}
