#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kGameId     = 13;
constexpr uint8_t kMaxSeqLen  = 48;

enum Cue : uint8_t {
  CUE_LEFT  = 0,
  CUE_RIGHT = 1,
  CUE_SHAKE = 2,
  CUE_NONE  = 0xFF
};

static inline void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) ctx.audio->play(fx);
}

enum class PetPose : uint8_t {
  IDLE = 0,
  LOOK_LEFT,
  LOOK_RIGHT,
  SHAKE_EXCITED,
  CHORD_PAWS,
  HAPPY,
  SAD
};

static void drawSimonPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, PetPose pose, uint32_t animMs) {
  int16_t ox = 0;
  int16_t oy = 0;
  if (pose == PetPose::LOOK_LEFT) {
    ox = -4;
  } else if (pose == PetPose::LOOK_RIGHT) {
    ox = 4;
  } else if (pose == PetPose::SHAKE_EXCITED) {
    ox = ((animMs / 65) & 1) ? 3 : -3;
    oy = ((animMs / 130) & 1) ? -1 : 1;
  }

  const int16_t x = cx + ox;
  const int16_t y = cy + oy;

  // Cat/Mochi ears (perk up on active side)
  const int16_t lEarTipY = y - rad - ((pose == PetPose::LOOK_LEFT) ? 7 : 4);
  const int16_t rEarTipY = y - rad - ((pose == PetPose::LOOK_RIGHT) ? 7 : 4);
  r.drawTriangle(x - rad + 1, y - rad + 3, x - rad + 2, lEarTipY, x - rad / 3, y - rad + 1, Color::ON);
  r.drawTriangle(x + rad - 1, y - rad + 3, x + rad - 2, rEarTipY, x + rad / 3, y - rad + 1, Color::ON);

  // Head
  r.drawCircle(x, y, rad, Color::ON);

  const int16_t ex = rad / 3 + 1;
  const int16_t ey = y - 2;

  switch (pose) {
    case PetPose::LOOK_LEFT:
      // Eyes shifted left + cute wink/open mouth
      r.fillCircle(x - ex - 2, ey, 2, Color::ON);
      r.fillCircle(x + ex - 2, ey, 2, Color::ON);
      r.drawCircle(x - 2, y + 4, 2, Color::ON);
      break;

    case PetPose::LOOK_RIGHT:
      // Eyes shifted right + open mouth
      r.fillCircle(x - ex + 2, ey, 2, Color::ON);
      r.fillCircle(x + ex + 2, ey, 2, Color::ON);
      r.drawCircle(x + 2, y + 4, 2, Color::ON);
      break;

    case PetPose::SHAKE_EXCITED:
      // Star/sparkle eyes + motion arcs outside head
      r.drawLine(x - ex - 2, ey, x - ex + 2, ey, Color::ON);
      r.drawLine(x - ex, ey - 2, x - ex, ey + 2, Color::ON);
      r.drawLine(x + ex - 2, ey, x + ex + 2, ey, Color::ON);
      r.drawLine(x + ex, ey - 2, x + ex, ey + 2, Color::ON);
      r.drawCircle(x, y + 4, 2, Color::ON);
      // Motion lines on both sides
      r.drawLine(x - rad - 5, y - 4, x - rad - 3, y + 4, Color::ON);
      r.drawLine(x - rad - 8, y - 2, x - rad - 6, y + 2, Color::ON);
      r.drawLine(x + rad + 3, y - 4, x + rad + 5, y + 4, Color::ON);
      r.drawLine(x + rad + 6, y - 2, x + rad + 8, y + 2, Color::ON);
      break;

    case PetPose::CHORD_PAWS:
      // Happy wide eyes + both paws raised beside cheeks
      r.fillCircle(x - ex, ey, 2, Color::ON);
      r.fillCircle(x + ex, ey, 2, Color::ON);
      r.drawLine(x - 3, y + 3, x, y + 5, Color::ON);
      r.drawLine(x, y + 5, x + 3, y + 3, Color::ON);
      r.fillCircle(x - rad - 4, y + 1, 3, Color::ON);
      r.fillCircle(x + rad + 4, y + 1, 3, Color::ON);
      break;

    case PetPose::HAPPY:
      r.drawLine(x - ex - 2, ey + 1, x - ex, ey - 2, Color::ON);
      r.drawLine(x - ex, ey - 2, x - ex + 2, ey + 1, Color::ON);
      r.drawLine(x + ex - 2, ey + 1, x + ex, ey - 2, Color::ON);
      r.drawLine(x + ex, ey - 2, x + ex + 2, ey + 1, Color::ON);
      r.drawLine(x - 4, y + 3, x, y + 6, Color::ON);
      r.drawLine(x, y + 6, x + 4, y + 3, Color::ON);
      // Sparkles
      r.drawPixel(x - rad - 5, y - 6, Color::ON);
      r.drawPixel(x + rad + 5, y - 6, Color::ON);
      break;

    case PetPose::SAD:
      r.drawLine(x - ex - 2, ey - 2, x - ex + 2, ey + 2, Color::ON);
      r.drawLine(x - ex + 2, ey - 2, x - ex - 2, ey + 2, Color::ON);
      r.drawLine(x + ex - 2, ey - 2, x + ex + 2, ey + 2, Color::ON);
      r.drawLine(x + ex + 2, ey - 2, x + ex - 2, ey + 2, Color::ON);
      r.drawLine(x - 3, y + 5, x, y + 3, Color::ON);
      r.drawLine(x, y + 3, x + 3, y + 5, Color::ON);
      break;

    case PetPose::IDLE:
    default:
      r.fillCircle(x - ex, ey, 1, Color::ON);
      r.fillCircle(x + ex, ey, 1, Color::ON);
      r.drawLine(x - 2, y + 4, x + 2, y + 4, Color::ON);
      break;
  }
}

class SimonSaysGame final : public IGame {
public:
  uint8_t gameId() const override { return kGameId; }
  const char* name() const override { return "Simon Pet"; }
  uint8_t controlSchemes() const override { return CTRL_TOUCH_2BTN | CTRL_SHAKE_SWING; }
  const char* controlHint() const override { return "Repeat L / R / Shake"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    (void)twoPlayerMode;
    memset(seq_, 0, sizeof(seq_));
    rngState_ = esp_random() ^ millis() ^ 0x51F09C23UL;
    if (rngState_ == 0) rngState_ = 0x2468ACE1UL;

    prevBest_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g13", 0) : 0;
    imuHealthy_ = (ctx.motion != nullptr) && ctx.motion->getSnapshot().sensorHealthy;

    seqLen_ = 1;
    seq_[0] = randomCue();
    showIdx_ = 0;
    inputIdx_ = 0;
    roundsCleared_ = 0;
    stepsMatched_ = 0;
    activeCue_ = CUE_NONE;
    expectedCue_ = CUE_NONE;
    timedOut_ = false;
    phaseElapsedMs_ = 0;
    finished_ = false;
    result_ = {0, 0, false};
    phase_ = Phase::INTRO;
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_) return;

    if (ev.type == EventType::INPUT_GESTURE) {
      const InputGesture g = ev.data.input.gesture;

      if (phase_ == Phase::SUMMARY) {
        if ((g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH) &&
            phaseElapsedMs_ >= 650) {
          finished_ = true;
          playFx(ctx, SoundEffect::UI_CONFIRM);
        }
        return;
      }

      if (phase_ != Phase::WAIT_INPUT) return;

      if (g == InputGesture::TAP_L || g == InputGesture::DOUBLE_TAP_L) {
        handlePlayerCue(ctx, CUE_LEFT);
      } else if (g == InputGesture::TAP_R || g == InputGesture::DOUBLE_TAP_R) {
        handlePlayerCue(ctx, CUE_RIGHT);
      } else if (g == InputGesture::CHORD_BOTH) {
        // Primary cue 2 when IMU unhealthy; also accessible backup when healthy
        handlePlayerCue(ctx, CUE_SHAKE);
      }
    } else if (ev.type == EventType::MOTION_GESTURE) {
      if (phase_ != Phase::WAIT_INPUT) return;
      const MotionGesture mg = ev.data.motion.gesture;
      if (mg == MotionGesture::SHAKE_LIGHT || mg == MotionGesture::SHAKE_HARD ||
          mg == MotionGesture::JUMP || mg == MotionGesture::BODY_TAP_DOUBLE) {
        handlePlayerCue(ctx, CUE_SHAKE);
      }
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 200) dtMs = 200;
    phaseElapsedMs_ += dtMs;

    switch (phase_) {
      case Phase::INTRO:
        if (phaseElapsedMs_ >= 850) {
          startShowSequence(ctx);
        }
        break;

      case Phase::SHOW_STEP: {
        const uint16_t stepDur = currentStepMs();
        if (phaseElapsedMs_ >= stepDur) {
          activeCue_ = CUE_NONE;
          phase_ = Phase::SHOW_GAP;
          phaseElapsedMs_ = 0;
        }
        break;
      }

      case Phase::SHOW_GAP: {
        const uint16_t gapDur = currentGapMs();
        if (phaseElapsedMs_ >= gapDur) {
          showIdx_++;
          if (showIdx_ < seqLen_) {
            showCurrentCue(ctx);
          } else {
            phase_ = Phase::WAIT_INPUT;
            inputIdx_ = 0;
            activeCue_ = CUE_NONE;
            phaseElapsedMs_ = 0;
          }
        }
        break;
      }

      case Phase::WAIT_INPUT:
        if (phaseElapsedMs_ >= kInputTimeoutMs) {
          timedOut_ = true;
          expectedCue_ = seq_[inputIdx_];
          phase_ = Phase::WRONG;
          phaseElapsedMs_ = 0;
          playFx(ctx, SoundEffect::GAME_OVER);
        }
        break;

      case Phase::FEEDBACK_OK:
        if (phaseElapsedMs_ >= 240) {
          activeCue_ = CUE_NONE;
          if (inputIdx_ >= seqLen_) {
            roundsCleared_++;
            playFx(ctx, SoundEffect::GAME_SCORE);
            if (seqLen_ >= kMaxSeqLen) {
              finalizeGame(ctx, true);
            } else {
              phase_ = Phase::ROUND_CLEAR;
              phaseElapsedMs_ = 0;
            }
          } else {
            phase_ = Phase::WAIT_INPUT;
            phaseElapsedMs_ = 0;
          }
        }
        break;

      case Phase::ROUND_CLEAR:
        if (phaseElapsedMs_ >= 700) {
          seq_[seqLen_++] = randomCue();
          startShowSequence(ctx);
        }
        break;

      case Phase::WRONG:
        if (phaseElapsedMs_ >= 1350) {
          finalizeGame(ctx, false);
        }
        break;

      case Phase::SUMMARY:
        if (phaseElapsedMs_ >= 3800) {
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

    // Top HUD
    char hudL[16];
    char hudR[16];
    snprintf(hudL, sizeof(hudL), "LVL %u", (unsigned)seqLen_);
    snprintf(hudR, sizeof(hudR), "OK:%u", (unsigned)roundsCleared_);
    r.drawText(2, 1, hudL, 1);
    r.drawText(w - 34, 1, hudR, 1);
    r.drawLine(0, 10, w - 1, 10, Color::ON);

    const int16_t bodyTop = 12;
    const int16_t cx = w / 2;
    const int16_t petY = bodyTop + (h - bodyTop) / 2 - 4;
    const int16_t petRad = 11;

    if (phase_ == Phase::SUMMARY) {
      const bool champ = (seqLen_ >= kMaxSeqLen && !timedOut_);
      drawSimonPet(r, 20, petY + 4, 10, (roundsCleared_ >= 3 || champ) ? PetPose::HAPPY : PetPose::IDLE, phaseElapsedMs_);
      char b1[22], b2[22], b3[22];
      snprintf(b1, sizeof(b1), "%s",
               result_.isNewHighScore ? "NEW BEST!" : (champ ? "MEMORY KING!" : "GAME OVER"));
      snprintf(b2, sizeof(b2), "ROUNDS: %u", (unsigned)roundsCleared_);
      snprintf(b3, sizeof(b3), "PTS:%lu +%uC", (unsigned long)result_.score, (unsigned)result_.coinsEarned);
      r.drawText(36, bodyTop + 4, b1, 1);
      r.drawText(36, bodyTop + 18, b2, 1);
      r.drawText(36, bodyTop + 32, b3, 1);
      return;
    }

    // Determine pet pose & active cue indicator
    PetPose pose = PetPose::IDLE;
    if (phase_ == Phase::SHOW_STEP || phase_ == Phase::FEEDBACK_OK) {
      pose = cueToPose(activeCue_);
    } else if (phase_ == Phase::ROUND_CLEAR) {
      pose = PetPose::HAPPY;
    } else if (phase_ == Phase::WRONG) {
      pose = PetPose::SAD;
    }

    drawSimonPet(r, cx, petY, petRad, pose, phaseElapsedMs_);

    // Draw side cue badges (Left, Center/Bottom Shake or L+R, Right)
    const bool litL = (activeCue_ == CUE_LEFT);
    const bool litR = (activeCue_ == CUE_RIGHT);
    const bool litS = (activeCue_ == CUE_SHAKE);

    const int16_t badgeW = 24;
    const int16_t badgeH = 14;
    const int16_t badgeY = petY - badgeH / 2;

    // Left badge
    if (litL) {
      r.fillRoundRect(3, badgeY, badgeW, badgeH, 3, Color::ON);
      r.drawText(7, badgeY + 3, "<L", 1, Color::OFF);
    } else {
      r.drawRoundRect(3, badgeY, badgeW, badgeH, 3, Color::ON);
      r.drawText(7, badgeY + 3, "<L", 1, Color::ON);
    }

    // Right badge
    const int16_t rBadgeX = w - badgeW - 3;
    if (litR) {
      r.fillRoundRect(rBadgeX, badgeY, badgeW, badgeH, 3, Color::ON);
      r.drawText(rBadgeX + 6, badgeY + 3, "R>", 1, Color::OFF);
    } else {
      r.drawRoundRect(rBadgeX, badgeY, badgeW, badgeH, 3, Color::ON);
      r.drawText(rBadgeX + 6, badgeY + 3, "R>", 1, Color::ON);
    }

    // Bottom status / 3rd cue pill
    const char* thirdLbl = imuHealthy_ ? "SHAKE" : "L+R";
    if (litS) {
      const int16_t pw = imuHealthy_ ? 44 : 32;
      r.fillRoundRect(cx - pw / 2, h - 13, pw, 12, 3, Color::ON);
      r.drawTextCentered(h - 11, thirdLbl, 1, Color::OFF);
    } else if (phase_ == Phase::INTRO) {
      r.drawTextCentered(h - 11, imuHealthy_ ? "WATCH: L R SHK" : "WATCH: L R L+R", 1);
    } else if (phase_ == Phase::SHOW_STEP || phase_ == Phase::SHOW_GAP) {
      char msg[20];
      snprintf(msg, sizeof(msg), "WATCH %u/%u", (unsigned)(showIdx_ + 1), (unsigned)seqLen_);
      r.drawTextCentered(h - 11, msg, 1);
    } else if (phase_ == Phase::WAIT_INPUT || phase_ == Phase::FEEDBACK_OK) {
      char msg[22];
      snprintf(msg, sizeof(msg), "TURN %u/%u (%s)", (unsigned)(inputIdx_ + 1), (unsigned)seqLen_,
               imuHealthy_ ? "SHK" : "L+R");
      r.drawTextCentered(h - 13, msg, 1);
      // Slim countdown bar at very bottom
      if (phase_ == Phase::WAIT_INPUT) {
        const uint32_t rem = (phaseElapsedMs_ < kInputTimeoutMs) ? (kInputTimeoutMs - phaseElapsedMs_) : 0;
        const int16_t barW = (int16_t)((rem * (uint32_t)(w - 8)) / kInputTimeoutMs);
        r.fillRect(4, h - 3, barW, 2, Color::ON);
      }
    } else if (phase_ == Phase::ROUND_CLEAR) {
      r.drawTextCentered(h - 11, "NICE! NEXT...", 1);
    } else if (phase_ == Phase::WRONG) {
      char msg[22];
      if (timedOut_) {
        snprintf(msg, sizeof(msg), "TIME UP!");
      } else {
        snprintf(msg, sizeof(msg), "WANTED: %s", cueName(expectedCue_));
      }
      r.drawTextCentered(h - 11, msg, 1);
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }
  GameScoreResult result() const override { return result_; }

private:
  enum class Phase : uint8_t {
    INTRO = 0,
    SHOW_STEP,
    SHOW_GAP,
    WAIT_INPUT,
    FEEDBACK_OK,
    ROUND_CLEAR,
    WRONG,
    SUMMARY
  };

  static constexpr uint32_t kInputTimeoutMs = 4500;

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  uint8_t randomCue() {
    return (uint8_t)(nextRand() % 3U);
  }

  uint16_t currentStepMs() const {
    const uint16_t shrink = (uint16_t)(roundsCleared_ * 22U);
    return (shrink < 360U) ? (uint16_t)(660U - shrink) : 300U;
  }

  uint16_t currentGapMs() const {
    const uint16_t shrink = (uint16_t)(roundsCleared_ * 8U);
    return (shrink < 120U) ? (uint16_t)(240U - shrink) : 120U;
  }

  PetPose cueToPose(uint8_t cue) const {
    switch (cue) {
      case CUE_LEFT:  return PetPose::LOOK_LEFT;
      case CUE_RIGHT: return PetPose::LOOK_RIGHT;
      case CUE_SHAKE: return imuHealthy_ ? PetPose::SHAKE_EXCITED : PetPose::CHORD_PAWS;
      default:        return PetPose::IDLE;
    }
  }

  const char* cueName(uint8_t cue) const {
    switch (cue) {
      case CUE_LEFT:  return "LEFT";
      case CUE_RIGHT: return "RIGHT";
      case CUE_SHAKE: return imuHealthy_ ? "SHAKE" : "L+R";
      default:        return "?";
    }
  }

  static SoundEffect cueFx(uint8_t cue) {
    switch (cue) {
      case CUE_LEFT:  return SoundEffect::UI_CLICK;
      case CUE_RIGHT: return SoundEffect::UI_CONFIRM;
      default:        return SoundEffect::GAME_JUMP;
    }
  }

  void startShowSequence(SystemContext& ctx) {
    showIdx_ = 0;
    showCurrentCue(ctx);
  }

  void showCurrentCue(SystemContext& ctx) {
    activeCue_ = seq_[showIdx_];
    phase_ = Phase::SHOW_STEP;
    phaseElapsedMs_ = 0;
    playFx(ctx, cueFx(activeCue_));
  }

  void handlePlayerCue(SystemContext& ctx, uint8_t cue) {
    if (cue == seq_[inputIdx_]) {
      activeCue_ = cue;
      inputIdx_++;
      stepsMatched_++;
      phase_ = Phase::FEEDBACK_OK;
      phaseElapsedMs_ = 0;
      playFx(ctx, cueFx(cue));
    } else {
      timedOut_ = false;
      expectedCue_ = seq_[inputIdx_];
      activeCue_ = CUE_NONE;
      phase_ = Phase::WRONG;
      phaseElapsedMs_ = 0;
      playFx(ctx, SoundEffect::GAME_OVER);
    }
  }

  void finalizeGame(SystemContext& ctx, bool perfectVictory) {
    uint32_t score = (uint32_t)roundsCleared_ * 100UL + (uint32_t)stepsMatched_ * 25UL;
    if (perfectVictory) score += 1000UL;

    uint16_t coins = (roundsCleared_ == 0) ? (uint16_t)(stepsMatched_ > 0 ? 2 : 1)
                                           : (uint16_t)(3 + roundsCleared_ * 4);
    if (perfectVictory) coins += 20;
    if (coins > 60) coins = 60;

    result_.score = score;
    result_.coinsEarned = coins;
    result_.isNewHighScore = (score > prevBest_ && score > 0);

    playFx(ctx, (roundsCleared_ >= 3 || perfectVictory) ? SoundEffect::GAME_WIN : SoundEffect::GAME_OVER);
    phase_ = Phase::SUMMARY;
    phaseElapsedMs_ = 0;
  }

  uint32_t rngState_ = 1;
  uint32_t prevBest_ = 0;
  uint32_t phaseElapsedMs_ = 0;

  GameScoreResult result_{0, 0, false};

  uint8_t seq_[kMaxSeqLen]{};
  uint16_t stepsMatched_ = 0;
  Phase phase_ = Phase::INTRO;
  uint8_t seqLen_ = 1;
  uint8_t showIdx_ = 0;
  uint8_t inputIdx_ = 0;
  uint8_t roundsCleared_ = 0;
  uint8_t activeCue_ = CUE_NONE;
  uint8_t expectedCue_ = CUE_NONE;
  bool imuHealthy_ = true;
  bool timedOut_ = false;
  bool finished_ = false;
};

static_assert(sizeof(SimonSaysGame) <= 320, "SimonSaysGame exceeds 320B state budget");

static SimonSaysGame s_gameSimonSays;

}  // namespace

IGame* getGame_SimonSays() {
  return &s_gameSimonSays;
}
