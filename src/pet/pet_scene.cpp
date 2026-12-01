#include "pet_scene.h"
#include "pet_state.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t STEP_MILESTONE_INTERVAL = 500UL;
constexpr uint32_t AUTO_SLEEP_IDLE_MS      = 60000UL;

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline int16_t maxI16(int16_t a, int16_t b) { return (a > b) ? a : b; }

inline void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio != nullptr) {
    ctx.audio->play(fx);
  }
}

} // namespace

PetScene::PetScene()
  : idleState_(IdleBehavior::CALM),
    idleElapsedMs_(0),
    idleDurationMs_(0),
    nextIdleCooldownMs_(6500),
    inactivityMs_(0),
    whistleNoteAccumMs_(0),
    sneezeBurstFired_(false),
    stretchPeakFired_(false),
    lookRoll360_(false),
    lookFlipped_(false),
    idleGazeX_(0.0f),
    idleGazeY_(0.0f),
    reactionRemainMs_(0),
    showStatsBar_(false),
    lastCelebratedStepMilestone_(0),
    stepMilestoneInit_(false),
    upsideDownActive_(false),
    cachedSteps_(0),
    filteredTiltX_(0.0f),
    filteredTiltY_(0.0f),
    rngState_(0x51F2A83BUL) {}

uint32_t PetScene::nextRand() {
  uint32_t x = rngState_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState_ = (x == 0) ? 0x6C078965UL : x;
  return rngState_;
}

void PetScene::onEnter(SystemContext& ctx) {
  idleState_          = IdleBehavior::CALM;
  idleElapsedMs_      = 0;
  idleDurationMs_     = 0;
  nextIdleCooldownMs_ = 5500 + (nextRand() % 4000UL);
  inactivityMs_       = 0;
  whistleNoteAccumMs_ = 0;
  sneezeBurstFired_   = false;
  stretchPeakFired_   = false;
  lookRoll360_        = false;
  lookFlipped_        = false;
  idleGazeX_          = 0.0f;
  idleGazeY_          = 0.0f;
  reactionRemainMs_   = 0;

  if (ctx.motion != nullptr) {
    ImuSnapshot imu = ctx.motion->getSnapshot();
    cachedSteps_ = imu.stepCount;
    if (!stepMilestoneInit_) {
      lastCelebratedStepMilestone_ = (imu.stepCount / STEP_MILESTONE_INTERVAL) * STEP_MILESTONE_INTERVAL;
      stepMilestoneInit_ = true;
    }
    upsideDownActive_ = imu.isUpsideDown;
    if (ctx.renderer != nullptr) {
      ctx.renderer->setFlipped(upsideDownActive_);
    }
  }

  // Cheerful tiny welcome bounce on returning home
  face_.triggerBounce(0.45f);
}

void PetScene::onExit(SystemContext& ctx) {
  face_.clearButterfly();
  if (ctx.pet != nullptr) {
    ctx.pet->saveIfDirty();
  }
}

void PetScene::wakeFromSleep(SystemContext& ctx, bool excited) {
  inactivityMs_ = 0;
  if (idleState_ == IdleBehavior::SLEEPING) {
    idleState_ = IdleBehavior::CALM;
    idleElapsedMs_ = 0;
    nextIdleCooldownMs_ = 7000 + (nextRand() % 4500UL);
    face_.triggerBlinkNow();
    face_.triggerBounce(0.55f);
    if (ctx.pet != nullptr) {
      if (excited) {
        ctx.pet->triggerExpression(PetExpression::CURIOUS, 1400UL);
        reactionRemainMs_ = 1400UL;
      } else {
        // Clear any active sleep/expression override cleanly (F-12)
        ctx.pet->triggerExpression(PetExpression::NEUTRAL, 0UL);
      }
    }
  }
}

void PetScene::onEvent(SystemContext& ctx, const Event& ev) {
  switch (ev.type) {
    case EventType::INPUT_GESTURE:
      handleInputGesture(ctx, ev.data.input);
      break;

    case EventType::MOTION_GESTURE:
      handleMotionGesture(ctx, ev.data.motion);
      break;

    case EventType::NOTIFICATION_RECEIVED:
      wakeFromSleep(ctx, false);
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::NOTIFICATION_ALERT, 3000UL);
      }
      reactionRemainMs_ = 3000UL;
      face_.triggerBounce(0.95f);
      face_.spawnBurst(ParticleKind::STAR, 4, 0.5f, 0.30f);
      break;

    case EventType::POWER_TIER_CHANGED:
      if (ctx.power != nullptr) {
        PowerTier t = ctx.power->tier();
        if (t == PowerTier::SAVER || t == PowerTier::CRITICAL) {
          if (ctx.pet != nullptr) {
            ctx.pet->triggerExpression(PetExpression::SICK_LOW_BAT, 3500UL);
          }
          reactionRemainMs_ = 3500UL;
          face_.spawnBurst(ParticleKind::SWEAT, 3, 0.65f, 0.35f);
        }
      }
      break;

    default:
      break;
  }
}

void PetScene::handleInputGesture(SystemContext& ctx, const InputEvent& in) {
  inactivityMs_ = 0;

  switch (in.gesture) {
    case InputGesture::TAP_L: {
      // Gentle head pat -> hearts + happiness
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->petTouch(true);
      }
      reactionRemainMs_ = 2200UL;
      face_.triggerSquash(0.70f);
      face_.triggerBounce(0.65f);
      face_.spawnBurst(ParticleKind::HEART, 5, 0.50f, 0.36f);
      playFx(ctx, SoundEffect::PET_HAPPY);
      break;
    }

    case InputGesture::TAP_R: {
      // Feed snack -> hunger + happiness + crumbs
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->feed(15);
      }
      reactionRemainMs_ = 2300UL;
      face_.triggerBounce(0.80f);
      face_.spawnBurst(ParticleKind::CRUMB, 5, 0.50f, 0.42f);
      face_.spawnBurst(ParticleKind::STAR, 2, 0.50f, 0.30f);
      playFx(ctx, SoundEffect::UI_CONFIRM);
      break;
    }

    case InputGesture::DOUBLE_TAP_L: {
      // Toggle quick stats bar (Hunger/Energy/Happy/Coins/Steps)
      showStatsBar_ = !showStatsBar_;
      playFx(ctx, SoundEffect::UI_CLICK);
      break;
    }

    case InputGesture::DOUBLE_TAP_R: {
      // Open App Launcher
      playFx(ctx, SoundEffect::UI_CONFIRM);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      }
      break;
    }

    case InputGesture::SWIPE_L_TO_R: {
      // Quick jump to Clock
      playFx(ctx, SoundEffect::UI_CLICK);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::CLOCK);
      }
      break;
    }

    case InputGesture::SWIPE_R_TO_L: {
      // Quick jump to Game Hub
      playFx(ctx, SoundEffect::UI_CLICK);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::GAME_HUB);
      }
      break;
    }

    case InputGesture::CHORD_BOTH: {
      // Quick dress-up: cycle pet hat, and advance species when hat wraps to NONE
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        const PetState& st = ctx.pet->state();
        uint8_t nextHatIdx = static_cast<uint8_t>(
            (static_cast<uint8_t>(st.hat) + 1U) % static_cast<uint8_t>(PetHat::COUNT));
        PetHat nextHat = static_cast<PetHat>(nextHatIdx);
        ctx.pet->setHat(nextHat);

        char toastBuf[24];
        if (nextHat == PetHat::NONE) {
          uint8_t nextSpIdx = static_cast<uint8_t>(
              (static_cast<uint8_t>(st.species) + 1U) % static_cast<uint8_t>(PetSpecies::COUNT));
          PetSpecies nextSp = static_cast<PetSpecies>(nextSpIdx);
          ctx.pet->setSpecies(nextSp);
          std::snprintf(toastBuf, sizeof(toastBuf), "Pet: %s", PetStateStore::speciesName(nextSp));
        } else {
          std::snprintf(toastBuf, sizeof(toastBuf), "Hat: %s", PetStateStore::hatName(nextHat));
        }
        if (ctx.scenes != nullptr) {
          ctx.scenes->showToast(toastBuf, 1400);
        }
      }
      reactionRemainMs_ = 1600UL;
      face_.triggerBounce(0.75f);
      face_.spawnBurst(ParticleKind::STAR, 5, 0.50f, 0.25f);
      playFx(ctx, SoundEffect::UI_CLICK);
      break;
    }

    case InputGesture::LONG_PRESS_L: {
      // Open App Launcher
      playFx(ctx, SoundEffect::UI_CONFIRM);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      }
      break;
    }

    case InputGesture::LONG_PRESS_R: {
      // Open Settings
      playFx(ctx, SoundEffect::UI_CONFIRM);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::SETTINGS);
      }
      break;
    }

    default:
      break;
  }
}

void PetScene::handleMotionGesture(SystemContext& ctx, const MotionEvent& mot) {
  switch (mot.gesture) {
    case MotionGesture::PICKUP:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::EXCITED, 2200UL);
      }
      reactionRemainMs_ = 2200UL;
      face_.triggerBounce(0.95f);
      face_.spawnBurst(ParticleKind::STAR, 4, 0.50f, 0.30f);
      playFx(ctx, SoundEffect::PET_HAPPY);
      break;

    case MotionGesture::PUT_DOWN:
      face_.triggerSquash(0.55f);
      break;

    case MotionGesture::SHAKE_LIGHT:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::DIZZY, 2500UL);
      }
      reactionRemainMs_ = 2500UL;
      face_.triggerWobble(0.70f);
      face_.spawnBurst(ParticleKind::STAR, 4, 0.50f, 0.26f);
      playFx(ctx, SoundEffect::PET_SURPRISE);
      break;

    case MotionGesture::SHAKE_HARD:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::DIZZY, 3600UL);
      }
      reactionRemainMs_ = 3600UL;
      face_.triggerWobble(1.25f);
      face_.spawnBurst(ParticleKind::STAR, 5, 0.50f, 0.24f);
      face_.spawnBurst(ParticleKind::SWEAT, 2, 0.68f, 0.32f);
      playFx(ctx, SoundEffect::PET_SURPRISE);
      break;

    case MotionGesture::SPIN:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::DIZZY, 3200UL);
      }
      reactionRemainMs_ = 3200UL;
      face_.triggerWobble(1.05f);
      face_.spawnBurst(ParticleKind::STAR, 5, 0.50f, 0.24f);
      playFx(ctx, SoundEffect::PET_SURPRISE);
      break;

    case MotionGesture::FREE_FALL:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::PANIC, 2400UL);
      }
      reactionRemainMs_ = 2400UL;
      face_.triggerWobble(1.10f);
      face_.spawnBurst(ParticleKind::SWEAT, 4, 0.65f, 0.30f);
      playFx(ctx, SoundEffect::PET_SURPRISE);
      break;

    case MotionGesture::GENTLE_ROCK:
      inactivityMs_ = 0;
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::SLEEPY, 3600UL);
      }
      reactionRemainMs_ = 3600UL;
      face_.spawnParticle(ParticleKind::ZZZ, 0.68f, 0.34f, 0.03f, -0.15f, 1600);
      playFx(ctx, SoundEffect::PET_SLEEP);
      break;

    case MotionGesture::BODY_TAP_SINGLE:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->petTouch(false);
      }
      reactionRemainMs_ = 1600UL;
      face_.triggerSquash(0.75f);
      face_.spawnBurst(ParticleKind::STAR, 3, 0.50f, 0.34f);
      playFx(ctx, SoundEffect::UI_CLICK);
      break;

    case MotionGesture::BODY_TAP_DOUBLE:
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->petTouch(true);
        ctx.pet->triggerExpression(PetExpression::HAPPY, 2200UL);
      }
      reactionRemainMs_ = 2200UL;
      face_.triggerBounce(0.90f);
      face_.triggerWobble(0.45f);
      face_.spawnBurst(ParticleKind::HEART, 4, 0.50f, 0.34f);
      face_.spawnBurst(ParticleKind::STAR, 2, 0.50f, 0.28f);
      playFx(ctx, SoundEffect::PET_HAPPY);
      break;

    case MotionGesture::FLIP_UPSIDE_DOWN:
      upsideDownActive_ = true;
      if (ctx.renderer != nullptr) {
        ctx.renderer->setFlipped(true);
      }
      wakeFromSleep(ctx, false);
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::CURIOUS, 1800UL);
      }
      reactionRemainMs_ = 1800UL;
      face_.triggerBounce(0.60f);
      break;

    case MotionGesture::FLIP_UPRIGHT:
      upsideDownActive_ = false;
      if (ctx.renderer != nullptr) {
        ctx.renderer->setFlipped(false);
      }
      wakeFromSleep(ctx, false);
      idleState_ = IdleBehavior::CALM;
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::HAPPY, 1200UL);
      }
      reactionRemainMs_ = 1200UL;
      face_.triggerBounce(0.45f);
      break;

    case MotionGesture::LONG_STILLNESS:
      idleState_ = IdleBehavior::SLEEPING;
      idleElapsedMs_ = 0;
      inactivityMs_ = AUTO_SLEEP_IDLE_MS;
      face_.clearButterfly();
      if (ctx.pet != nullptr) {
        // Clear any stale expression override; IdleBehavior::SLEEPING renders ASLEEP
        // without locking PetStateStore::overrideActive_ permanently (F-12).
        ctx.pet->triggerExpression(PetExpression::ASLEEP, 0UL);
      }
      reactionRemainMs_ = 0;
      break;

    case MotionGesture::JUMP:
      wakeFromSleep(ctx, false);
      if (ctx.pet != nullptr) {
        ctx.pet->triggerExpression(PetExpression::EXCITED, 1500UL);
      }
      reactionRemainMs_ = 1500UL;
      face_.triggerBounce(1.15f);
      face_.spawnBurst(ParticleKind::STAR, 3, 0.50f, 0.30f);
      break;

    case MotionGesture::STEP_INCREMENT:
      updateStepCelebration(ctx);
      break;

    default:
      break;
  }
}

void PetScene::updateStepCelebration(SystemContext& ctx) {
  if (ctx.motion == nullptr) return;
  ImuSnapshot imu = ctx.motion->getSnapshot();
  cachedSteps_ = imu.stepCount;

  if (!stepMilestoneInit_) {
    lastCelebratedStepMilestone_ = (imu.stepCount / STEP_MILESTONE_INTERVAL) * STEP_MILESTONE_INTERVAL;
    stepMilestoneInit_ = true;
    return;
  }

  // Handle midnight daily step reset cleanly
  if (imu.stepCount < lastCelebratedStepMilestone_) {
    lastCelebratedStepMilestone_ = (imu.stepCount / STEP_MILESTONE_INTERVAL) * STEP_MILESTONE_INTERVAL;
    return;
  }

  if (imu.stepCount >= lastCelebratedStepMilestone_ + STEP_MILESTONE_INTERVAL) {
    lastCelebratedStepMilestone_ = (imu.stepCount / STEP_MILESTONE_INTERVAL) * STEP_MILESTONE_INTERVAL;
    wakeFromSleep(ctx, false);
    idleState_ = IdleBehavior::CALM;
    if (ctx.pet != nullptr) {
      ctx.pet->addCoins(10);
      ctx.pet->triggerExpression(PetExpression::PROUD, 3500UL);
    }
    reactionRemainMs_ = 3500UL;
    face_.triggerBounce(1.15f);
    face_.spawnBurst(ParticleKind::STAR, 5, 0.50f, 0.28f);
    face_.spawnBurst(ParticleKind::HEART, 3, 0.50f, 0.34f);
    playFx(ctx, SoundEffect::GAME_WIN);

    if (ctx.scenes != nullptr) {
      char buf[24];
      std::snprintf(buf, sizeof(buf), "%lu STEPS! +10c",
                    static_cast<unsigned long>(lastCelebratedStepMilestone_));
      ctx.scenes->showToast(buf, 2400);
    }
  }
}

void PetScene::startNextIdleBehavior() {
  idleElapsedMs_      = 0;
  whistleNoteAccumMs_ = 0;
  sneezeBurstFired_   = false;
  stretchPeakFired_   = false;
  lookRoll360_        = false;
  lookFlipped_        = false;

  uint32_t roll = nextRand() % 100U;
  if (roll < 24U) {
    idleState_      = IdleBehavior::LOOK_AROUND;
    lookRoll360_    = ((nextRand() & 1U) == 0);
    idleDurationMs_ = lookRoll360_ ? 2400UL : 2800UL;
    idleGazeX_      = ((nextRand() & 1U) == 0) ? -0.90f : 0.90f;
    idleGazeY_      = -0.15f;
  } else if (roll < 38U) {
    idleState_      = IdleBehavior::YAWN;
    idleDurationMs_ = 2000UL;
  } else if (roll < 52U) {
    idleState_      = IdleBehavior::STRETCH;
    idleDurationMs_ = 1800UL;
    face_.triggerSquash(0.95f);
  } else if (roll < 66U) {
    idleState_      = IdleBehavior::WHISTLE;
    idleDurationMs_ = 2600UL;
    idleGazeX_      = 0.45f;
    idleGazeY_      = -0.55f;
  } else if (roll < 78U) {
    idleState_      = IdleBehavior::DANCE;
    idleDurationMs_ = 3400UL;
    face_.triggerBounce(0.65f);
  } else if (roll < 88U) {
    idleState_      = IdleBehavior::SNEEZE;
    idleDurationMs_ = 2200UL;
  } else {
    idleState_      = IdleBehavior::CHASE_BUTTERFLY;
    idleDurationMs_ = 6800UL;
    face_.spawnButterfly();
  }
}

void PetScene::updateIdleBehavior(SystemContext& ctx, uint32_t dtMs) {
  const bool isNight = (ctx.time != nullptr) ? ctx.time->isNightTime() : false;
  const bool lowBat  = (ctx.power != nullptr) &&
                       (ctx.power->tier() == PowerTier::CRITICAL ||
                        ctx.power->battery().percent <= BAT_PCT_CRIT_ENTER);

  // If a recent reaction or low-battery state is active, hold off idle shenanigans
  if (reactionRemainMs_ > 0 || lowBat) {
    if (idleState_ != IdleBehavior::CALM && idleState_ != IdleBehavior::SLEEPING) {
      idleState_ = IdleBehavior::CALM;
      face_.clearButterfly();
    }
    return;
  }

  inactivityMs_ += dtMs;

  // Automatic sleep at night (after 15 s calm) or after prolonged inactivity
  if (idleState_ != IdleBehavior::SLEEPING) {
    if ((isNight && inactivityMs_ >= 15000UL) || inactivityMs_ >= AUTO_SLEEP_IDLE_MS) {
      idleState_ = IdleBehavior::SLEEPING;
      idleElapsedMs_ = 0;
      face_.clearButterfly();
      return;
    }
  } else {
    // Sleeping: gently wake up if daytime and inactivity timer was reset
    if (!isNight && inactivityMs_ < AUTO_SLEEP_IDLE_MS) {
      wakeFromSleep(ctx, false);
    }
    return;
  }

  if (idleState_ == IdleBehavior::CALM) {
    if (dtMs >= nextIdleCooldownMs_) {
      startNextIdleBehavior();
    } else {
      nextIdleCooldownMs_ -= dtMs;
    }
    return;
  }

  idleElapsedMs_ += dtMs;

  switch (idleState_) {
    case IdleBehavior::LOOK_AROUND:
      if (lookRoll360_) {
        // Signature v1 360-degree curious iris roll
        float ang = (static_cast<float>(idleElapsedMs_) / static_cast<float>(idleDurationMs_)) * 6.2831853f;
        idleGazeX_ = std::cos(ang);
        idleGazeY_ = std::sin(ang);
      } else {
        if (!lookFlipped_ && idleElapsedMs_ > 1000UL && idleElapsedMs_ <= 2000UL) {
          lookFlipped_ = true;
          idleGazeX_ = -idleGazeX_;
        } else if (idleElapsedMs_ > 2000UL) {
          idleGazeX_ = 0.0f;
          idleGazeY_ = -0.55f;
        }
      }
      break;

    case IdleBehavior::STRETCH:
      if (!stretchPeakFired_ && idleElapsedMs_ >= 750UL) {
        stretchPeakFired_ = true;
        face_.triggerBounce(0.95f);
        face_.spawnBurst(ParticleKind::STAR, 2, 0.50f, 0.28f);
      }
      break;

    case IdleBehavior::WHISTLE:
      whistleNoteAccumMs_ += dtMs;
      if (whistleNoteAccumMs_ >= 650UL) {
        whistleNoteAccumMs_ = 0;
        face_.spawnParticle(ParticleKind::NOTE, 0.62f, 0.52f, 0.12f, -0.22f, 1200);
      }
      break;

    case IdleBehavior::SNEEZE:
      if (!sneezeBurstFired_ && idleElapsedMs_ >= 850UL) {
        sneezeBurstFired_ = true;
        face_.triggerWobble(0.95f);
        face_.triggerBounce(0.85f);
        face_.spawnBurst(ParticleKind::SWEAT, 3, 0.52f, 0.50f);
        face_.spawnBurst(ParticleKind::STAR, 2, 0.50f, 0.34f);
        playFx(ctx, SoundEffect::PET_SURPRISE);
      }
      break;

    case IdleBehavior::CHASE_BUTTERFLY:
      if (face_.isButterflyActive()) {
        float bnx = 0.5f;
        float bny = 0.3f;
        face_.getButterflyNormPos(bnx, bny);
        idleGazeX_ = clampF((bnx - 0.5f) * 2.2f, -1.0f, 1.0f);
        idleGazeY_ = clampF((bny - 0.52f) * 2.2f, -1.0f, 1.0f);
      } else {
        // Butterfly exited screen -> finish early
        idleElapsedMs_ = idleDurationMs_;
      }
      break;

    default:
      break;
  }

  if (idleElapsedMs_ >= idleDurationMs_) {
    idleState_ = IdleBehavior::CALM;
    idleElapsedMs_ = 0;
    idleGazeX_ = 0.0f;
    idleGazeY_ = 0.0f;
    nextIdleCooldownMs_ = 6500UL + (nextRand() % 6500UL);
  }
}

PetExpression PetScene::resolveActiveExpression(SystemContext& ctx) const {
  PetExpression base = (ctx.pet != nullptr) ? ctx.pet->state().expression : PetExpression::NEUTRAL;

  // High-priority expressions always take visual precedence
  if (base == PetExpression::SICK_LOW_BAT ||
      base == PetExpression::NOTIFICATION_ALERT ||
      reactionRemainMs_ > 0) {
    return base;
  }

  // Idle behavior expressions
  switch (idleState_) {
    case IdleBehavior::LOOK_AROUND:
      // Keep wide open v1 anime eyes (NEUTRAL) so 360-deg iris roll & look-around shine!
      return PetExpression::NEUTRAL;
    case IdleBehavior::YAWN:
      return PetExpression::YAWN;
    case IdleBehavior::STRETCH:
      return stretchPeakFired_ ? PetExpression::HAPPY : PetExpression::SLEEPY;
    case IdleBehavior::WHISTLE:
      return PetExpression::HAPPY;
    case IdleBehavior::DANCE:
      return PetExpression::MUSIC_DANCE;
    case IdleBehavior::SNEEZE:
      if (!sneezeBurstFired_) return PetExpression::YAWN;
      return (idleElapsedMs_ < 1350UL) ? PetExpression::EXCITED : PetExpression::BLUSH;
    case IdleBehavior::CHASE_BUTTERFLY:
      return (idleElapsedMs_ < 1200UL) ? PetExpression::CURIOUS : PetExpression::EXCITED;
    case IdleBehavior::SLEEPING:
      return PetExpression::ASLEEP;
    case IdleBehavior::CALM:
    default:
      return base;
  }
}

void PetScene::update(SystemContext& ctx, uint32_t dtMs) {
  if (reactionRemainMs_ > 0) {
    reactionRemainMs_ = (dtMs >= reactionRemainMs_) ? 0 : (reactionRemainMs_ - dtMs);
  }

  // Gravity tilt tracking + step polling from IMU
  float gx = 0.0f;
  float gy = 0.0f;
  if (ctx.motion != nullptr) {
    ImuSnapshot imu = ctx.motion->getSnapshot();
    cachedSteps_ = imu.stepCount;
    if (imu.sensorHealthy) {
      // Smooth gravity tilt into normalized eye look (-1..+1)
      float rawX = clampF(imu.rollDeg / 40.0f, -1.0f, 1.0f);
      float rawY = clampF(imu.pitchDeg / 40.0f, -1.0f, 1.0f);
      // Mirror X if screen is currently flipped upside down so eyes follow physical gravity
      if (upsideDownActive_) {
        rawX = -rawX;
        rawY = -rawY;
      }
      float alpha = clampF(static_cast<float>(dtMs) * 0.008f, 0.05f, 0.35f);
      filteredTiltX_ += (rawX - filteredTiltX_) * alpha;
      filteredTiltY_ += (rawY - filteredTiltY_) * alpha;
      gx = filteredTiltX_;
      gy = filteredTiltY_;
    }
  }

  // Advance idle behavior state machine
  updateIdleBehavior(ctx, dtMs);

  // Blend gaze: butterfly / look-around / whistle override gravity tilt
  if (idleState_ == IdleBehavior::CHASE_BUTTERFLY ||
      idleState_ == IdleBehavior::LOOK_AROUND ||
      idleState_ == IdleBehavior::WHISTLE) {
    face_.setGazeTarget(idleGazeX_, idleGazeY_);
  } else {
    face_.setGazeTarget(gx, gy);
  }
  face_.setTiltParallax(gx, gy);

  // Slight vertical centering when stats bar is active
  face_.setVerticalShiftFrac(showStatsBar_ ? -0.045f : 0.0f);

  PetExpression activeExpr = resolveActiveExpression(ctx);
  face_.update(dtMs, activeExpr);
}

void PetScene::drawMiniBar(IRenderer& r, int16_t x, int16_t y, int16_t w, int16_t h,
                           char label, uint8_t pct) const {
  if (pct > 100) pct = 100;
  char lbl[2] = { label, '\0' };
  r.drawText(x, y, lbl, 1, Color::ON);

  int16_t barX = static_cast<int16_t>(x + 7);
  int16_t barW = static_cast<int16_t>(w - 8);
  if (barW < 4) return;
  int16_t barH = maxI16(5, static_cast<int16_t>(h - 2));
  int16_t barY = static_cast<int16_t>(y + 1);

  r.drawRect(barX, barY, barW, barH, Color::ON);
  int16_t innerW = static_cast<int16_t>(barW - 2);
  int16_t fillW  = static_cast<int16_t>((static_cast<int32_t>(innerW) * pct) / 100);
  if (fillW > 0 && barH > 2) {
    r.fillRect(static_cast<int16_t>(barX + 1), static_cast<int16_t>(barY + 1),
               fillW, static_cast<int16_t>(barH - 2), Color::ON);
  }
}

void PetScene::drawStatsOverlay(SystemContext& ctx, IRenderer& r) const {
  if (ctx.pet == nullptr) return;
  const PetState& st = ctx.pet->state();
  const int16_t W = r.width();
  const int16_t H = r.height();
  const int16_t topH = maxI16(10, static_cast<int16_t>(H / 6));
  const int16_t botH = maxI16(10, static_cast<int16_t>(H / 6));

  // Top strip: Name + Level | Coins | Steps
  r.fillRect(0, 0, W, topH, Color::OFF);
  r.drawLine(0, static_cast<int16_t>(topH - 1), static_cast<int16_t>(W - 1),
             static_cast<int16_t>(topH - 1), Color::ON);

  char leftBuf[20];
  std::snprintf(leftBuf, sizeof(leftBuf), "%.6s L%u", st.name, static_cast<unsigned>(st.level));
  r.drawText(1, 1, leftBuf, 1, Color::ON);

  char rightBuf[24];
  if (cachedSteps_ >= 1000UL) {
    std::snprintf(rightBuf, sizeof(rightBuf), "$%lu %lu.%luk",
                  static_cast<unsigned long>(st.coins),
                  static_cast<unsigned long>(cachedSteps_ / 1000UL),
                  static_cast<unsigned long>((cachedSteps_ % 1000UL) / 100UL));
  } else {
    std::snprintf(rightBuf, sizeof(rightBuf), "$%lu %lus",
                  static_cast<unsigned long>(st.coins),
                  static_cast<unsigned long>(cachedSteps_));
  }
  int16_t textPx = static_cast<int16_t>(std::strlen(rightBuf) * 6U);
  int16_t rx = maxI16(static_cast<int16_t>(W / 2 - 4), static_cast<int16_t>(W - textPx - 1));
  r.drawText(rx, 1, rightBuf, 1, Color::ON);

  // Bottom strip: Hunger (F), Energy (E), Happiness (H) progress bars evenly across W
  int16_t botY = static_cast<int16_t>(H - botH);
  r.fillRect(0, botY, W, botH, Color::OFF);
  r.drawLine(0, botY, static_cast<int16_t>(W - 1), botY, Color::ON);

  int16_t segW = static_cast<int16_t>((W - 4) / 3);
  int16_t rowY = static_cast<int16_t>(botY + 2);
  drawMiniBar(r, 2, rowY, segW, static_cast<int16_t>(botH - 2), 'F', st.hunger);
  drawMiniBar(r, static_cast<int16_t>(2 + segW), rowY, segW, static_cast<int16_t>(botH - 2), 'E', st.energy);
  drawMiniBar(r, static_cast<int16_t>(2 + segW * 2), rowY, segW, static_cast<int16_t>(botH - 2), 'H', st.happiness);
}

void PetScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);

  PetSpecies species = PetSpecies::MOCHI_BOT;
  PetHat hat         = PetHat::NONE;
  if (ctx.pet != nullptr) {
    const PetState& st = ctx.pet->state();
    species = st.species;
    hat     = st.hat;
  }

  PetExpression activeExpr = resolveActiveExpression(ctx);
  face_.draw(r, species, hat, activeExpr);

  if (showStatsBar_) {
    drawStatsOverlay(ctx, r);
  }
}
