#include "motion_widgets.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr float kPi = 3.14159265f;
constexpr uint32_t kDiceRollDurationMs = 700;
constexpr uint32_t kCoinFlipDurationMs = 800;
constexpr uint32_t kEightBallDurationMs = 650;
constexpr uint32_t kAlarmArmDelayMs = 3000;

void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) {
    ctx.audio->play(fx);
  }
}

float clampf(float v, float lo, float hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}
}  // namespace

const char* MotionWidgetsScene::kEightBallLine1[MotionWidgetsScene::kEightBallCount] = {
  "It is",
  "Yes",
  "Most",
  "Outlook",
  "Signs",
  "Ask again",
  "Cannot",
  "Reply",
  "Focus and",
  "Don't",
  "My reply",
  "Very"
};

const char* MotionWidgetsScene::kEightBallLine2[MotionWidgetsScene::kEightBallCount] = {
  "certain!",
  "definitely",
  "likely",
  "good!",
  "point yes",
  "later",
  "predict",
  "hazy...",
  "ask again",
  "count on it",
  "is no",
  "doubtful"
};

MotionWidgetsScene::MotionWidgetsScene()
  : tool_(Tool::SPIRIT_LEVEL),
    animMs_(0),
    rngState_(0xA511E9B3UL),
    tareRollDeg_(0.0f),
    tarePitchDeg_(0.0f),
    twoDiceMode_(false),
    die1_(6),
    die2_(6),
    diceAnimMs_(0),
    coinIsHeads_(true),
    coinHasFlipped_(false),
    coinAnimMs_(0),
    headsCount_(0),
    tailsCount_(0),
    eightBallIdx_(-1),
    eightBallAnimMs_(0),
    standUpEnabled_(true),
    stillAccumMs_(0),
    movingAccumMs_(0),
    standUpAlert_(false),
    alarmState_(AlarmState::DISARMED),
    alarmArmMs_(0),
    armBaseAx_(0.0f),
    armBaseAy_(0.0f),
    armBaseAz_(1.0f),
    alarmBeepAccumMs_(0) {}

uint32_t MotionWidgetsScene::nextRand() {
  uint32_t x = rngState_;
  if (x == 0) x = 0x6D2B79F5UL;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState_ = x;
  return x;
}

void MotionWidgetsScene::stirEntropy(uint32_t val) {
  rngState_ ^= (val * 2654435761UL) + 0x9E3779B9UL;
  if (rngState_ == 0) rngState_ = 0xCAFEBABEUL;
}

void MotionWidgetsScene::onEnter(SystemContext& ctx) {
  if (ctx.motion) {
    ImuSnapshot s = ctx.motion->getSnapshot();
    uint32_t bits = 0;
    memcpy(&bits, &s.axG, sizeof(bits));
    stirEntropy(bits);
    memcpy(&bits, &s.ayG, sizeof(bits));
    stirEntropy(bits ^ static_cast<uint32_t>(s.stepCount));
  }
}

void MotionWidgetsScene::onExit(SystemContext& ctx) {
  (void)ctx;
  if (alarmState_ == AlarmState::TRIGGERED) {
    alarmState_ = AlarmState::DISARMED;
  }
}

void MotionWidgetsScene::startDiceRoll(SystemContext& ctx) {
  diceAnimMs_ = kDiceRollDurationMs;
  die1_ = static_cast<uint8_t>((nextRand() % 6UL) + 1UL);
  die2_ = static_cast<uint8_t>((nextRand() % 6UL) + 1UL);
  playFx(ctx, SoundEffect::GAME_JUMP);
}

void MotionWidgetsScene::startCoinFlip(SystemContext& ctx) {
  coinAnimMs_ = kCoinFlipDurationMs;
  coinHasFlipped_ = true;
  coinIsHeads_ = (nextRand() & 1UL) == 0;
  playFx(ctx, SoundEffect::GAME_JUMP);
}

void MotionWidgetsScene::startEightBall(SystemContext& ctx) {
  eightBallAnimMs_ = kEightBallDurationMs;
  eightBallIdx_ = static_cast<int8_t>(nextRand() % kEightBallCount);
  playFx(ctx, SoundEffect::PET_SURPRISE);
}

void MotionWidgetsScene::onEvent(SystemContext& ctx, const Event& ev) {
  stirEntropy(ev.timestampMs ^ animMs_);

  if (ev.type == EventType::MOTION_GESTURE) {
    const MotionGesture mg = ev.data.motion.gesture;

    // Motion Alarm trigger check (even if user is on Motion Alarm tool)
    if (alarmState_ == AlarmState::ARMED) {
      if (mg == MotionGesture::PICKUP ||
          mg == MotionGesture::SHAKE_LIGHT ||
          mg == MotionGesture::SHAKE_HARD ||
          mg == MotionGesture::FLIP_UPSIDE_DOWN ||
          mg == MotionGesture::FREE_FALL ||
          mg == MotionGesture::BODY_TAP_DOUBLE ||
          mg == MotionGesture::SPIN ||
          mg == MotionGesture::JUMP) {
        alarmState_ = AlarmState::TRIGGERED;
        alarmBeepAccumMs_ = 0;
        tool_ = Tool::MOTION_ALARM;
        playFx(ctx, SoundEffect::ALERT_CALL);
        return;
      }
    }

    // Stand-Up reminder resets on active movement gestures
    if (mg == MotionGesture::STEP_INCREMENT ||
        mg == MotionGesture::PICKUP ||
        mg == MotionGesture::SHAKE_HARD ||
        mg == MotionGesture::JUMP) {
      stillAccumMs_ = 0;
      standUpAlert_ = false;
    }

    // Shake-triggered tools
    const bool isShake = (mg == MotionGesture::SHAKE_LIGHT || mg == MotionGesture::SHAKE_HARD);
    if (isShake) {
      if (tool_ == Tool::SHAKE_DICE && diceAnimMs_ == 0) {
        startDiceRoll(ctx);
      } else if (tool_ == Tool::COIN_FLIP && coinAnimMs_ == 0) {
        startCoinFlip(ctx);
      } else if (tool_ == Tool::MAGIC_8BALL && eightBallAnimMs_ == 0) {
        startEightBall(ctx);
      }
    }
    return;
  }

  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  // Global navigation
  if (g == InputGesture::LONG_PRESS_L) {
    playFx(ctx, SoundEffect::UI_BACK);
    if (ctx.scenes) ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
    return;
  }
  if (g == InputGesture::SWIPE_R_TO_L) {
    playFx(ctx, SoundEffect::UI_BACK);
    if (ctx.scenes) ctx.scenes->switchTo(SceneId::PET_HOME);
    return;
  }

  // Tool switching on TAP_R
  if (g == InputGesture::TAP_R) {
    uint8_t next = (static_cast<uint8_t>(tool_) + 1) % static_cast<uint8_t>(Tool::COUNT);
    tool_ = static_cast<Tool>(next);
    playFx(ctx, SoundEffect::UI_CLICK);
    return;
  }

  // Per-tool interactions
  switch (tool_) {
    case Tool::SPIRIT_LEVEL:
      if (g == InputGesture::TAP_L && ctx.motion) {
        ImuSnapshot s = ctx.motion->getSnapshot();
        tareRollDeg_ = s.rollDeg;
        tarePitchDeg_ = s.pitchDeg;
        playFx(ctx, SoundEffect::UI_CONFIRM);
        if (ctx.scenes) ctx.scenes->showToast("Level zeroed", 1100);
      } else if (g == InputGesture::CHORD_BOTH) {
        tareRollDeg_ = 0.0f;
        tarePitchDeg_ = 0.0f;
        playFx(ctx, SoundEffect::UI_BACK);
        if (ctx.scenes) ctx.scenes->showToast("Tare cleared", 1100);
      }
      break;

    case Tool::SHAKE_DICE:
      if (g == InputGesture::TAP_L) {
        startDiceRoll(ctx);
      } else if (g == InputGesture::CHORD_BOTH) {
        twoDiceMode_ = !twoDiceMode_;
        playFx(ctx, SoundEffect::UI_CLICK);
        if (ctx.scenes) ctx.scenes->showToast(twoDiceMode_ ? "Mode: 2d6" : "Mode: 1d6", 1100);
      }
      break;

    case Tool::COIN_FLIP:
      if (g == InputGesture::TAP_L) {
        startCoinFlip(ctx);
      } else if (g == InputGesture::CHORD_BOTH) {
        headsCount_ = 0;
        tailsCount_ = 0;
        coinHasFlipped_ = false;
        playFx(ctx, SoundEffect::UI_BACK);
      }
      break;

    case Tool::MAGIC_8BALL:
      if (g == InputGesture::TAP_L) {
        startEightBall(ctx);
      } else if (g == InputGesture::CHORD_BOTH) {
        eightBallIdx_ = -1;
        eightBallAnimMs_ = 0;
        playFx(ctx, SoundEffect::UI_BACK);
      }
      break;

    case Tool::STANDUP:
      if (g == InputGesture::TAP_L) {
        stillAccumMs_ = 0;
        movingAccumMs_ = 0;
        standUpAlert_ = false;
        playFx(ctx, SoundEffect::UI_CONFIRM);
        if (ctx.scenes) ctx.scenes->showToast("Timer reset", 1100);
      } else if (g == InputGesture::CHORD_BOTH) {
        standUpEnabled_ = !standUpEnabled_;
        if (!standUpEnabled_) standUpAlert_ = false;
        playFx(ctx, SoundEffect::UI_CLICK);
        if (ctx.scenes) ctx.scenes->showToast(standUpEnabled_ ? "Reminder ON" : "Reminder OFF", 1200);
      }
      break;

    case Tool::MOTION_ALARM:
      if (g == InputGesture::TAP_L || g == InputGesture::CHORD_BOTH) {
        if (alarmState_ == AlarmState::DISARMED) {
          alarmState_ = AlarmState::ARMING;
          alarmArmMs_ = kAlarmArmDelayMs;
          playFx(ctx, SoundEffect::UI_CONFIRM);
          if (ctx.scenes) ctx.scenes->showToast("Set down in 3s...", 1500);
        } else {
          alarmState_ = AlarmState::DISARMED;
          playFx(ctx, SoundEffect::UI_BACK);
          if (ctx.scenes) ctx.scenes->showToast("Guard disarmed", 1200);
        }
      }
      break;

    default:
      break;
  }
}

void MotionWidgetsScene::update(SystemContext& ctx, uint32_t dtMs) {
  animMs_ += dtMs;

  // Dice animation countdown
  if (diceAnimMs_ > 0) {
    if (dtMs >= diceAnimMs_) {
      diceAnimMs_ = 0;
      playFx(ctx, SoundEffect::GAME_SCORE);
    } else {
      diceAnimMs_ -= dtMs;
    }
  }

  // Coin flip animation countdown
  if (coinAnimMs_ > 0) {
    if (dtMs >= coinAnimMs_) {
      coinAnimMs_ = 0;
      if (coinIsHeads_) {
        headsCount_++;
      } else {
        tailsCount_++;
      }
      playFx(ctx, SoundEffect::GAME_SCORE);
    } else {
      coinAnimMs_ -= dtMs;
    }
  }

  // Magic 8-Ball reveal countdown
  if (eightBallAnimMs_ > 0) {
    if (dtMs >= eightBallAnimMs_) {
      eightBallAnimMs_ = 0;
      playFx(ctx, SoundEffect::UI_CONFIRM);
    } else {
      eightBallAnimMs_ -= dtMs;
    }
  }

  ImuSnapshot snap{};
  if (ctx.motion) {
    snap = ctx.motion->getSnapshot();
    // Mix low-order sensor noise into RNG
    uint32_t axBits = 0;
    memcpy(&axBits, &snap.axG, sizeof(axBits));
    if ((animMs_ & 0xFFUL) < dtMs) {
      stirEntropy(axBits ^ animMs_);
    }
  }

  // Stand-Up Reminder stillness tracking
  if (standUpEnabled_ && snap.sensorHealthy) {
    if (snap.isStill) {
      movingAccumMs_ = 0;
      if (stillAccumMs_ < kStandUpLimitMs) {
        stillAccumMs_ += dtMs;
        if (stillAccumMs_ >= kStandUpLimitMs) {
          stillAccumMs_ = kStandUpLimitMs;
          standUpAlert_ = true;
          playFx(ctx, SoundEffect::ALERT_NORMAL);
          if (ctx.scenes) ctx.scenes->showToast("Time to stand up!", 2000);
        }
      }
    } else {
      movingAccumMs_ += dtMs;
      if (movingAccumMs_ >= 3000UL) {
        stillAccumMs_ = 0;
        standUpAlert_ = false;
      }
    }
  }

  // Motion Alarm state machine
  if (alarmState_ == AlarmState::ARMING) {
    if (dtMs >= alarmArmMs_) {
      alarmArmMs_ = 0;
      alarmState_ = AlarmState::ARMED;
      armBaseAx_ = snap.axG;
      armBaseAy_ = snap.ayG;
      armBaseAz_ = snap.azG;
      playFx(ctx, SoundEffect::UI_CONFIRM);
    } else {
      alarmArmMs_ -= dtMs;
    }
  } else if (alarmState_ == AlarmState::ARMED && snap.sensorHealthy) {
    const float delta = fabsf(snap.axG - armBaseAx_) +
                        fabsf(snap.ayG - armBaseAy_) +
                        fabsf(snap.azG - armBaseAz_);
    if (delta > 0.38f) {
      alarmState_ = AlarmState::TRIGGERED;
      alarmBeepAccumMs_ = 0;
      tool_ = Tool::MOTION_ALARM;
      playFx(ctx, SoundEffect::ALERT_CALL);
    }
  } else if (alarmState_ == AlarmState::TRIGGERED) {
    alarmBeepAccumMs_ += dtMs;
    if (alarmBeepAccumMs_ >= 900UL) {
      alarmBeepAccumMs_ = 0;
      playFx(ctx, SoundEffect::ALERT_CALL);
    }
  }
}

void MotionWidgetsScene::drawHeader(IRenderer& r, int16_t hdrH) const {
  const int16_t w = r.width();
  static const char* kTitles[static_cast<uint8_t>(Tool::COUNT)] = {
    "LEVEL", "DICE", "COIN FLIP", "8-BALL", "STAND-UP", "DESK GUARD"
  };
  r.drawText(2, 1, kTitles[static_cast<uint8_t>(tool_)], 1, Color::ON);

  char pgBuf[8];
  snprintf(pgBuf, sizeof(pgBuf), "%u/%u",
           static_cast<unsigned>(tool_) + 1, static_cast<unsigned>(Tool::COUNT));
  const int16_t pw = static_cast<int16_t>(strlen(pgBuf) * 6);
  r.drawText(w - pw - 2, 1, pgBuf, 1, Color::ON);
  r.drawLine(0, hdrH, w - 1, hdrH, Color::ON);
}

void MotionWidgetsScene::drawSpiritLevel(SystemContext& ctx, IRenderer& r,
                                         int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  ImuSnapshot snap{};
  if (ctx.motion) snap = ctx.motion->getSnapshot();

  if (!snap.sensorHealthy) {
    r.drawTextCentered(topY + bodyH / 2 - 4, "IMU OFFLINE", 1, Color::ON);
    return;
  }

  const float roll = snap.rollDeg - tareRollDeg_;
  const float pitch = snap.pitchDeg - tarePitchDeg_;
  const bool isLevel = (fabsf(roll) < 2.0f) && (fabsf(pitch) < 2.0f);

  int16_t rad = (bodyH / 2) - 3;
  if (rad > 19) rad = 19;
  if (rad < 10) rad = 10;

  const int16_t cx = rad + 10;
  const int16_t cy = topY + bodyH / 2;

  // Outer level ring + center target circle + crosshairs
  r.drawCircle(cx, cy, rad, Color::ON);
  r.drawCircle(cx, cy, 4, Color::ON);
  r.drawLine(cx - rad, cy, cx - 5, cy, Color::ON);
  r.drawLine(cx + 5, cy, cx + rad, cy, Color::ON);
  r.drawLine(cx, cy - rad, cx, cy - 5, Color::ON);
  r.drawLine(cx, cy + 5, cx, cy + rad, Color::ON);

  // Bubble displacement scaled +/-45 deg -> rad - 4
  const float normX = clampf(roll / 45.0f, -1.0f, 1.0f);
  const float normY = clampf(pitch / 45.0f, -1.0f, 1.0f);
  float dist = sqrtf(normX * normX + normY * normY);
  float bxF = normX;
  float byF = normY;
  if (dist > 1.0f) {
    bxF /= dist;
    byF /= dist;
  }
  const int16_t maxTravel = rad - 4;
  const int16_t bx = cx + static_cast<int16_t>(bxF * maxTravel);
  const int16_t by = cy + static_cast<int16_t>(byF * maxTravel);
  r.fillCircle(bx, by, 3, Color::ON);

  // Right side numeric degrees
  const int16_t rx = cx + rad + 8;
  if (rx + 42 <= w) {
    char rBuf[16], pBuf[16];
    snprintf(rBuf, sizeof(rBuf), "R:%+5.1f", static_cast<double>(roll));
    snprintf(pBuf, sizeof(pBuf), "P:%+5.1f", static_cast<double>(pitch));
    r.drawText(rx, topY + 5, rBuf, 1, Color::ON);
    r.drawText(rx, topY + 17, pBuf, 1, Color::ON);

    if (isLevel) {
      r.fillRect(rx, topY + 29, 36, 10, Color::ON);
      r.drawText(rx + 3, topY + 30, "LEVEL", 1, Color::OFF);
    } else {
      r.drawText(rx, topY + 30, "L:Zero", 1, Color::ON);
    }
  }
}

void MotionWidgetsScene::drawDieFace(IRenderer& r, int16_t x, int16_t y, int16_t sz, uint8_t pips) const {
  r.drawRoundRect(x, y, sz, sz, 3, Color::ON);
  const int16_t c = sz / 2;
  const int16_t q1 = sz / 4;
  const int16_t q3 = sz - q1;
  const int16_t pr = (sz >= 22) ? 2 : 1;

  const bool center = (pips == 1 || pips == 3 || pips == 5);
  const bool tlBr   = (pips >= 2);
  const bool trBl   = (pips >= 4);
  const bool midLR  = (pips == 6);

  if (center) r.fillCircle(x + c, y + c, pr, Color::ON);
  if (tlBr) {
    r.fillCircle(x + q1, y + q1, pr, Color::ON);
    r.fillCircle(x + q3, y + q3, pr, Color::ON);
  }
  if (trBl) {
    r.fillCircle(x + q3, y + q1, pr, Color::ON);
    r.fillCircle(x + q1, y + q3, pr, Color::ON);
  }
  if (midLR) {
    r.fillCircle(x + q1, y + c, pr, Color::ON);
    r.fillCircle(x + q3, y + c, pr, Color::ON);
  }
}

void MotionWidgetsScene::drawShakeDice(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  int16_t sz = bodyH - 18;
  if (sz > 26) sz = 26;
  if (sz < 16) sz = 16;

  uint8_t show1 = die1_;
  uint8_t show2 = die2_;
  int16_t jitterX = 0;
  int16_t jitterY = 0;

  if (diceAnimMs_ > 0) {
    const uint32_t step = animMs_ / 70UL;
    show1 = static_cast<uint8_t>((step + die1_) % 6UL + 1UL);
    show2 = static_cast<uint8_t>((step * 3UL + die2_) % 6UL + 1UL);
    jitterX = static_cast<int16_t>((step % 3) - 1) * 2;
    jitterY = static_cast<int16_t>(((step / 2) % 3) - 1) * 2;
  }

  const int16_t dy = topY + 3 + jitterY;
  if (twoDiceMode_) {
    const int16_t gap = 8;
    const int16_t startX = (w - (sz * 2 + gap)) / 2;
    drawDieFace(r, startX + jitterX, dy, sz, show1);
    drawDieFace(r, startX + sz + gap - jitterX, dy - jitterY, sz, show2);
  } else {
    const int16_t startX = (w - sz) / 2;
    drawDieFace(r, startX + jitterX, dy, sz, show1);
  }

  char resBuf[28];
  if (diceAnimMs_ > 0) {
    snprintf(resBuf, sizeof(resBuf), "Rolling...");
  } else if (twoDiceMode_) {
    snprintf(resBuf, sizeof(resBuf), "2d6: %u+%u = %u",
             static_cast<unsigned>(die1_),
             static_cast<unsigned>(die2_),
             static_cast<unsigned>(die1_ + die2_));
  } else {
    snprintf(resBuf, sizeof(resBuf), "1d6 Rolled: %u", static_cast<unsigned>(die1_));
  }
  r.drawTextCentered(topY + bodyH - 10, resBuf, 1, Color::ON);
}

void MotionWidgetsScene::drawCoinFlip(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  int16_t rad = (bodyH / 2) - 8;
  if (rad > 14) rad = 14;
  if (rad < 9) rad = 9;

  const int16_t cx = w / 3;
  int16_t cy = topY + bodyH / 2;

  if (coinAnimMs_ > 0) {
    const float t = 1.0f - (static_cast<float>(coinAnimMs_) / static_cast<float>(kCoinFlipDurationMs));
    // Parabolic toss arc
    const float arc = 4.0f * t * (1.0f - t);
    cy -= static_cast<int16_t>(arc * 8.0f);
    // Horizontal squash simulating 3D coin spin
    const float spinW = fabsf(cosf(t * 5.0f * kPi));
    int16_t rx = static_cast<int16_t>(rad * spinW);
    if (rx < 2) rx = 2;
    r.drawRoundRect(cx - rx, cy - rad, rx * 2, rad * 2, rx, Color::ON);
    if (rx > 5) {
      r.drawText(cx - 3, cy - 3, (static_cast<int>(t * 10.0f) % 2 == 0) ? "H" : "T", 1, Color::ON);
    }
    r.drawText(w / 2 + 2, topY + bodyH / 2 - 4, "Flipping...", 1, Color::ON);
  } else {
    r.drawCircle(cx, cy, rad, Color::ON);
    r.drawCircle(cx, cy, rad - 2, Color::ON);
    if (coinHasFlipped_) {
      r.drawText(cx - 5, cy - 7, coinIsHeads_ ? "H" : "T", 2, Color::ON);
      const uint8_t lblScale = ((w - (w / 2 + 2)) >= 60) ? 2 : 1;
      r.drawText(w / 2 + 2, topY + 7, coinIsHeads_ ? "HEADS" : "TAILS", lblScale, Color::ON);
    } else {
      r.drawText(cx - 5, cy - 7, "?", 2, Color::ON);
      r.drawText(w / 2 + 2, topY + 10, "Shake or", 1, Color::ON);
      r.drawText(w / 2 + 2, topY + 20, "Tap L!", 1, Color::ON);
    }
  }

  char cntBuf[20];
  snprintf(cntBuf, sizeof(cntBuf), "H:%u  T:%u",
           static_cast<unsigned>(headsCount_), static_cast<unsigned>(tailsCount_));
  r.drawText(w / 2 + 2, topY + bodyH - 11, cntBuf, 1, Color::ON);
}

void MotionWidgetsScene::drawMagic8Ball(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  const int16_t cx = w / 2;
  const int16_t cy = topY + bodyH / 2;

  if (eightBallAnimMs_ > 0) {
    const int16_t jx = static_cast<int16_t>(((animMs_ / 50) % 5) - 2) * 2;
    const int16_t jy = static_cast<int16_t>(((animMs_ / 70) % 3) - 1) * 2;
    int16_t rad = (bodyH / 2) - 4;
    if (rad > 17) rad = 17;
    r.fillCircle(cx + jx, cy + jy, rad, Color::ON);
    r.fillCircle(cx + jx, cy + jy, rad / 2, Color::OFF);
    r.drawText(cx + jx - 3, cy + jy - 3, "8", 1, Color::ON);
    return;
  }

  if (eightBallIdx_ < 0 || eightBallIdx_ >= kEightBallCount) {
    int16_t rad = (bodyH / 2) - 5;
    if (rad > 16) rad = 16;
    const int16_t ballCx = rad + 10;
    r.fillCircle(ballCx, cy, rad, Color::ON);
    r.fillCircle(ballCx, cy, rad / 2 + 1, Color::OFF);
    r.drawText(ballCx - 3, cy - 3, "8", 1, Color::ON);

    const int16_t rx = ballCx + rad + 8;
    r.drawText(rx, topY + 9, "Ask a Q,", 1, Color::ON);
    r.drawText(rx, topY + 20, "then Shake", 1, Color::ON);
    r.drawText(rx, topY + 31, "or Tap L!", 1, Color::ON);
    return;
  }

  // Revealed answer inside classic framed window
  const int16_t boxW = w - 16;
  const int16_t boxH = bodyH - 8;
  r.drawRoundRect(8, topY + 4, boxW, boxH, 4, Color::ON);
  r.drawTriangle(12, topY + 8, 18, topY + 8, 15, topY + 13, Color::ON);
  r.drawTriangle(w - 18, topY + 8, w - 12, topY + 8, w - 15, topY + 13, Color::ON);

  r.drawTextCentered(cy - 9, kEightBallLine1[eightBallIdx_], 1, Color::ON);
  r.drawTextCentered(cy + 2, kEightBallLine2[eightBallIdx_], 1, Color::ON);
}

void MotionWidgetsScene::drawStandUp(SystemContext& ctx, IRenderer& r,
                                     int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();

  if (standUpAlert_) {
    const bool flash = ((animMs_ / 350) % 2) == 0;
    const uint8_t alertScale = ((w - 16) >= 108) ? 2 : 1;
    const int16_t alertY = topY + bodyH / 2 - (alertScale == 2 ? 8 : 4);
    if (flash) {
      r.fillRoundRect(6, topY + 4, w - 12, bodyH - 8, 3, Color::ON);
      r.drawTextCentered(alertY, "STAND UP!", alertScale, Color::OFF);
    } else {
      r.drawRoundRect(6, topY + 4, w - 12, bodyH - 8, 3, Color::ON);
      r.drawTextCentered(alertY, "STAND UP!", alertScale, Color::ON);
    }
    return;
  }

  ImuSnapshot snap{};
  if (ctx.motion) snap = ctx.motion->getSnapshot();

  const uint32_t stillSec = stillAccumMs_ / 1000UL;
  char tBuf[20];
  snprintf(tBuf, sizeof(tBuf), "%02lu:%02lu / 45m",
           static_cast<unsigned long>(stillSec / 60UL),
           static_cast<unsigned long>(stillSec % 60UL));
  r.drawTextCentered(topY + 4, tBuf, 1, Color::ON);

  const char* stateStr = !standUpEnabled_ ? "PAUSED"
                       : !snap.sensorHealthy ? "IMU OFFLINE"
                       : snap.isStill ? "STILL" : "MOVING";
  r.drawTextCentered(topY + 16, stateStr, 1, Color::ON);

  // Progress bar to 45 minutes
  const int16_t barX = 6;
  const int16_t barW = w - 12;
  const int16_t barY = topY + 29;
  r.drawRect(barX, barY, barW, 8, Color::ON);
  const int16_t fillW = static_cast<int16_t>((static_cast<uint64_t>(barW - 2) * stillAccumMs_) / kStandUpLimitMs);
  if (fillW > 0) {
    r.fillRect(barX + 1, barY + 1, fillW, 6, Color::ON);
  }
}

void MotionWidgetsScene::drawMotionAlarm(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();

  if (alarmState_ == AlarmState::TRIGGERED) {
    const bool flash = ((animMs_ / 220) % 2) == 0;
    if (flash) {
      r.fillRect(2, topY + 2, w - 4, bodyH - 4, Color::ON);
      r.drawTextCentered(topY + bodyH / 2 - 11, "!! ALERT !!", 1, Color::OFF);
      r.drawTextCentered(topY + bodyH / 2 + 1, "MOTION DETECT", 1, Color::OFF);
    } else {
      r.drawRect(2, topY + 2, w - 4, bodyH - 4, Color::ON);
      r.drawTextCentered(topY + bodyH / 2 - 11, "!! ALERT !!", 1, Color::ON);
      r.drawTextCentered(topY + bodyH / 2 + 1, "MOTION DETECT", 1, Color::ON);
    }
    return;
  }

  // Shield icon on left
  const int16_t sx = 16;
  const int16_t sy = topY + bodyH / 2;
  r.drawRect(sx - 7, sy - 9, 15, 11, Color::ON);
  r.drawTriangle(sx - 7, sy + 2, sx + 7, sy + 2, sx, sy + 10, Color::ON);
  if (alarmState_ == AlarmState::ARMED) {
    r.fillRect(sx - 4, sy - 6, 9, 6, Color::ON);
  }

  const int16_t rx = 32;
  if (alarmState_ == AlarmState::DISARMED) {
    r.drawText(rx, topY + 6, "DISARMED", 1, Color::ON);
    r.drawText(rx, topY + 18, "Tap L to arm", 1, Color::ON);
    r.drawText(rx, topY + 29, "desk guard", 1, Color::ON);
  } else if (alarmState_ == AlarmState::ARMING) {
    char aBuf[20];
    snprintf(aBuf, sizeof(aBuf), "ARMING %lus",
             static_cast<unsigned long>((alarmArmMs_ + 999UL) / 1000UL));
    r.drawText(rx, topY + 10, aBuf, 1, Color::ON);
    r.drawText(rx, topY + 23, "Put down now!", 1, Color::ON);
  } else {
    // ARMED
    r.drawText(rx, topY + 6, "GUARD ARMED", 1, Color::ON);
    r.drawText(rx, topY + 18, "Do not move!", 1, Color::ON);
    const bool blink = ((animMs_ / 500) % 2) == 0;
    if (blink) {
      r.fillCircle(rx + 4, topY + 32, 2, Color::ON);
    }
    r.drawText(rx + 10, topY + 29, "Watching...", 1, Color::ON);
  }
}

void MotionWidgetsScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);
  const int16_t h = r.height();
  const int16_t hdrH = 9;
  const int16_t footerH = 8;
  const int16_t topY = hdrH + 1;
  const int16_t bodyH = h - topY - footerH;

  drawHeader(r, hdrH);

  const char* hint = "L:Act R:Tool";
  switch (tool_) {
    case Tool::SPIRIT_LEVEL:
      drawSpiritLevel(ctx, r, topY, bodyH);
      hint = "L:Zero L+R:Clr R:Tool";
      break;
    case Tool::SHAKE_DICE:
      drawShakeDice(r, topY, bodyH);
      hint = "Shk/L:Roll L+R:1/2d";
      break;
    case Tool::COIN_FLIP:
      drawCoinFlip(r, topY, bodyH);
      hint = "Shk/L:Flip L+R:Clr";
      break;
    case Tool::MAGIC_8BALL:
      drawMagic8Ball(r, topY, bodyH);
      hint = "Shk/L:Ask R:Tool";
      break;
    case Tool::STANDUP:
      drawStandUp(ctx, r, topY, bodyH);
      hint = "L:Reset L+R:On/Off";
      break;
    case Tool::MOTION_ALARM:
      drawMotionAlarm(r, topY, bodyH);
      hint = (alarmState_ == AlarmState::DISARMED) ? "L:Arm Guard R:Tool" : "L:Disarm R:Tool";
      break;
    default:
      break;
  }

  r.drawTextCentered(h - footerH, hint, 1, Color::ON);
}
