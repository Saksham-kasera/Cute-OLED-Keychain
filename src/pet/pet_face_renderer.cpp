#include "pet_face_renderer.h"
#include <cmath>

namespace {

constexpr float TWO_PI_F = 6.28318530f;

inline float clampF(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float absF(float v) {
  return (v < 0.0f) ? -v : v;
}

inline int16_t sc(int16_t base, float frac) {
  float v = static_cast<float>(base) * frac;
  return static_cast<int16_t>((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

inline int16_t maxI16(int16_t a, int16_t b) { return (a > b) ? a : b; }
inline int16_t minI16(int16_t a, int16_t b) { return (a < b) ? a : b; }
inline int16_t clampI16(int16_t v, int16_t lo, int16_t hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

} // namespace

PetFaceRenderer::PetFaceRenderer()
  : lastExpr_(PetExpression::NEUTRAL),
    exprBlendT_(1.0f),
    gazeTargetX_(0.0f),
    gazeTargetY_(0.0f),
    tiltParallaxX_(0.0f),
    tiltParallaxY_(0.0f),
    vertShiftFrac_(0.0f),
    blinkCooldownMs_(2600),
    blinkTimerMs_(0),
    blinkDurationMs_(140),
    blinking_(false),
    pendingDoubleBlink_(false),
    animSec_(0.0f),
    bounceOffset_(0.0f),
    bounceVel_(0.0f),
    squash_(0.0f),
    squashVel_(0.0f),
    wobbleAmp_(0.0f),
    wobblePhase_(0.0f),
    ambientParticleMs_(0),
    rngState_(0xA53C9E17UL) {
  reset();
}

void PetFaceRenderer::reset() {
  pose_ = targetPoseFor(PetExpression::NEUTRAL, 0.0f);
  lastExpr_ = PetExpression::NEUTRAL;
  exprBlendT_ = 1.0f;
  gazeTargetX_ = 0.0f;
  gazeTargetY_ = 0.0f;
  tiltParallaxX_ = 0.0f;
  tiltParallaxY_ = 0.0f;
  vertShiftFrac_ = 0.0f;
  blinkCooldownMs_ = 2400;
  blinkTimerMs_ = 0;
  blinking_ = false;
  pendingDoubleBlink_ = false;
  bounceOffset_ = 0.0f;
  bounceVel_ = 0.0f;
  squash_ = 0.0f;
  squashVel_ = 0.0f;
  wobbleAmp_ = 0.0f;
  wobblePhase_ = 0.0f;
  ambientParticleMs_ = 0;

  for (uint8_t i = 0; i < MAX_PARTICLES; ++i) {
    particles_[i].active = false;
    particles_[i].kind = ParticleKind::NONE;
  }
  butterfly_.active = false;
}

uint32_t PetFaceRenderer::nextRand() {
  uint32_t x = rngState_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState_ = (x == 0) ? 0x9E3779B9UL : x;
  return rngState_;
}

float PetFaceRenderer::randRange(float lo, float hi) {
  float u = static_cast<float>(nextRand() & 0xFFFFU) / 65535.0f;
  return lo + (hi - lo) * u;
}

float PetFaceRenderer::easeInOutCubic(float t) {
  t = clampF(t, 0.0f, 1.0f);
  return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f);
}

float PetFaceRenderer::easeOutCubic(float t) {
  t = clampF(t, 0.0f, 1.0f);
  float inv = 1.0f - t;
  return 1.0f - inv * inv * inv;
}

float PetFaceRenderer::approachCubic(float cur, float tgt, float speed, float dtSec) {
  float alpha = clampF(1.0f - std::exp(-speed * dtSec), 0.0f, 1.0f);
  float shaped = alpha * (1.0f + 0.35f * (1.0f - alpha) * (1.0f - alpha));
  return cur + (tgt - cur) * clampF(shaped, 0.0f, 1.0f);
}

void PetFaceRenderer::setGazeTarget(float nx, float ny) {
  gazeTargetX_ = clampF(nx, -1.0f, 1.0f);
  gazeTargetY_ = clampF(ny, -1.0f, 1.0f);
}

void PetFaceRenderer::setTiltParallax(float tx, float ty) {
  tiltParallaxX_ = clampF(tx, -1.0f, 1.0f);
  tiltParallaxY_ = clampF(ty, -1.0f, 1.0f);
}

void PetFaceRenderer::triggerBounce(float strength) {
  bounceVel_ -= clampF(strength, 0.2f, 2.0f) * 1.15f;
  squashVel_ += clampF(strength, 0.2f, 2.0f) * 1.6f;
}

void PetFaceRenderer::triggerSquash(float strength) {
  squashVel_ -= clampF(strength, 0.2f, 2.0f) * 2.2f;
}

void PetFaceRenderer::triggerWobble(float strength) {
  float nextAmp = wobbleAmp_ + clampF(strength, 0.1f, 1.5f);
  wobbleAmp_ = clampF(nextAmp, 0.0f, 1.5f);
}

void PetFaceRenderer::triggerBlinkNow() {
  if (!blinking_) {
    blinking_ = true;
    blinkTimerMs_ = 0;
    blinkDurationMs_ = 140;
  }
}

void PetFaceRenderer::setVerticalShiftFrac(float frac) {
  vertShiftFrac_ = clampF(frac, -0.25f, 0.25f);
}

void PetFaceRenderer::spawnParticle(ParticleKind kind, float nx, float ny,
                                    float nvx, float nvy, uint16_t lifeMs) {
  if (kind == ParticleKind::NONE || lifeMs == 0) return;
  uint8_t slot = 0;
  uint16_t oldestAge = 0;
  for (uint8_t i = 0; i < MAX_PARTICLES; ++i) {
    if (!particles_[i].active) {
      slot = i;
      break;
    }
    if (particles_[i].ageMs >= oldestAge) {
      oldestAge = particles_[i].ageMs;
      slot = i;
    }
  }
  Particle& p = particles_[slot];
  p.active = true;
  p.kind   = kind;
  p.nx     = nx;
  p.ny     = ny;
  p.nvx    = nvx;
  p.nvy    = nvy;
  p.ageMs  = 0;
  p.lifeMs = lifeMs;
  p.phase  = randRange(0.0f, TWO_PI_F);
}

void PetFaceRenderer::spawnBurst(ParticleKind kind, uint8_t count, float centerNx, float centerNy) {
  if (count > MAX_PARTICLES) count = MAX_PARTICLES;
  for (uint8_t i = 0; i < count; ++i) {
    float ox = randRange(-0.22f, 0.22f);
    float oy = randRange(-0.12f, 0.08f);
    float vx = randRange(-0.11f, 0.11f);
    float vy = (kind == ParticleKind::SWEAT || kind == ParticleKind::TEAR)
                   ? randRange(0.14f, 0.28f)
                   : randRange(-0.28f, -0.11f);
    if (kind == ParticleKind::CRUMB) {
      ox = randRange(-0.24f, 0.24f);
      oy = randRange(-0.26f, -0.10f);
      vx = -ox * 0.9f;
      vy = randRange(0.16f, 0.30f);
    }
    uint16_t life = static_cast<uint16_t>(750 + (nextRand() % 700));
    spawnParticle(kind, centerNx + ox, centerNy + oy, vx, vy, life);
  }
}

void PetFaceRenderer::spawnButterfly() {
  bool fromLeft = (nextRand() & 1U) == 0;
  butterfly_.active    = true;
  butterfly_.nx        = fromLeft ? -0.05f : 1.05f;
  butterfly_.nvx       = fromLeft ? randRange(0.13f, 0.19f) : -randRange(0.13f, 0.19f);
  butterfly_.baseNy    = randRange(0.16f, 0.32f);
  butterfly_.ny        = butterfly_.baseNy;
  butterfly_.waveAmp   = randRange(0.07f, 0.12f);
  butterfly_.waveFreq  = randRange(2.2f, 3.6f);
  butterfly_.wingPhase = 0.0f;
  butterfly_.ageMs     = 0;
  butterfly_.maxLifeMs = 7500;
}

void PetFaceRenderer::clearButterfly() {
  butterfly_.active = false;
}

void PetFaceRenderer::getButterflyNormPos(float& outNx, float& outNy) const {
  outNx = butterfly_.nx;
  outNy = butterfly_.ny;
}

FacePose PetFaceRenderer::targetPoseFor(PetExpression expr, float animSec) {
  FacePose p;
  p.eyeLookX   = 0.0f;
  p.eyeLookY   = 0.0f;
  p.eyeOpenL   = 1.0f;
  p.eyeOpenR   = 1.0f;
  p.eyeSquintL = 0.0f;
  p.eyeSquintR = 0.0f;
  p.browTiltL  = 0.0f;
  p.browTiltR  = 0.0f;
  p.pupilScale = 1.0f;
  p.mouthCurve = 0.55f;
  p.mouthOpen  = 0.0f;
  p.blush      = 0.0f;

  switch (expr) {
    case PetExpression::NEUTRAL:
      p.mouthCurve = 0.55f;
      break;
    case PetExpression::HAPPY:
      p.eyeSquintL = 0.90f;
      p.eyeSquintR = 0.90f;
      p.mouthCurve = 1.0f;
      p.mouthOpen  = 0.45f;
      p.blush      = 0.85f;
      break;
    case PetExpression::EXCITED:
      p.eyeOpenL   = 1.08f;
      p.eyeOpenR   = 1.08f;
      p.pupilScale = 1.10f;
      p.mouthCurve = 1.0f;
      p.mouthOpen  = 0.72f;
      p.blush      = 0.85f;
      break;
    case PetExpression::LOVE:
      p.eyeOpenL   = 1.02f;
      p.eyeOpenR   = 1.02f;
      p.pupilScale = 1.05f;
      p.mouthCurve = 1.0f;
      p.mouthOpen  = 0.65f;
      p.blush      = 1.0f;
      break;
    case PetExpression::WINK:
      p.eyeOpenL   = 0.12f;
      p.eyeOpenR   = 1.02f;
      p.eyeSquintL = 0.9f;
      p.mouthCurve = 0.78f;
      p.blush      = 0.65f;
      break;
    case PetExpression::BLUSH:
      p.eyeOpenL   = 0.95f;
      p.eyeOpenR   = 0.95f;
      p.eyeLookY   = 0.25f;
      p.mouthCurve = 0.65f;
      p.blush      = 1.0f;
      break;
    case PetExpression::SLEEPY:
      p.eyeOpenL   = 0.18f;
      p.eyeOpenR   = 0.18f;
      p.mouthCurve = 0.0f;
      p.mouthOpen  = 0.05f;
      break;
    case PetExpression::ASLEEP:
      p.eyeOpenL   = 0.0f;
      p.eyeOpenR   = 0.0f;
      p.mouthCurve = 0.10f;
      p.mouthOpen  = 0.12f + 0.08f * std::sin(animSec * 1.8f);
      p.blush      = 0.35f;
      break;
    case PetExpression::YAWN: {
      float yw = 0.5f + 0.5f * std::sin(animSec * 3.0f);
      p.eyeOpenL   = 0.10f;
      p.eyeOpenR   = 0.10f;
      p.eyeSquintL = 0.7f;
      p.eyeSquintR = 0.7f;
      p.mouthCurve = -0.1f;
      p.mouthOpen  = 0.55f + 0.45f * yw;
      break;
    }
    case PetExpression::DIZZY:
      p.eyeOpenL   = 1.0f;
      p.eyeOpenR   = 1.0f;
      p.pupilScale = 0.7f;
      p.mouthCurve = -0.3f;
      p.mouthOpen  = 0.25f;
      break;
    case PetExpression::PANIC:
      p.eyeOpenL   = 1.12f;
      p.eyeOpenR   = 1.12f;
      p.pupilScale = 0.52f;
      p.browTiltL  = -0.65f;
      p.browTiltR  = -0.65f;
      p.mouthCurve = -0.7f;
      p.mouthOpen  = 0.85f;
      break;
    case PetExpression::ANGRY:
      p.eyeOpenL   = 0.92f;
      p.eyeOpenR   = 0.92f;
      p.browTiltL  = 1.0f;
      p.browTiltR  = 1.0f;
      p.pupilScale = 0.90f;
      p.mouthCurve = -0.85f;
      p.mouthOpen  = 0.22f;
      break;
    case PetExpression::SAD:
      p.eyeOpenL   = 0.92f;
      p.eyeOpenR   = 0.92f;
      p.eyeLookY   = 0.42f;
      p.browTiltL  = -0.95f;
      p.browTiltR  = -0.95f;
      p.pupilScale = 1.08f;
      p.mouthCurve = -0.75f;
      break;
    case PetExpression::HUNGRY:
      p.eyeOpenL   = 1.04f;
      p.eyeOpenR   = 1.04f;
      p.browTiltL  = -0.45f;
      p.browTiltR  = -0.45f;
      p.pupilScale = 1.12f;
      p.mouthCurve = -0.25f;
      p.mouthOpen  = 0.42f + 0.14f * std::sin(animSec * 5.0f);
      break;
    case PetExpression::CURIOUS:
      p.eyeOpenL   = 1.06f;
      p.eyeOpenR   = 0.86f;
      p.browTiltL  = -0.30f;
      p.browTiltR  = 0.25f;
      p.pupilScale = 1.04f;
      p.mouthCurve = 0.05f;
      p.mouthOpen  = 0.28f;
      break;
    case PetExpression::MUSIC_DANCE: {
      float beat = std::sin(animSec * 6.283f);
      p.eyeOpenL   = (beat > 0.2f) ? 0.98f : 0.20f;
      p.eyeOpenR   = (beat < -0.2f) ? 0.98f : 0.20f;
      p.eyeSquintL = 0.65f;
      p.eyeSquintR = 0.65f;
      p.mouthCurve = 0.95f;
      p.mouthOpen  = 0.45f + 0.25f * absF(beat);
      p.blush      = 0.85f;
      break;
    }
    case PetExpression::FOCUS:
      p.eyeOpenL   = 0.62f;
      p.eyeOpenR   = 0.62f;
      p.browTiltL  = 0.50f;
      p.browTiltR  = 0.50f;
      p.pupilScale = 0.92f;
      p.mouthCurve = 0.10f;
      break;
    case PetExpression::PROUD:
      p.eyeOpenL   = 0.15f;
      p.eyeOpenR   = 0.15f;
      p.eyeSquintL = 0.95f;
      p.eyeSquintR = 0.95f;
      p.mouthCurve = 0.95f;
      p.blush      = 0.85f;
      break;
    case PetExpression::SICK_LOW_BAT:
      p.eyeOpenL   = 0.55f;
      p.eyeOpenR   = 0.55f;
      p.browTiltL  = -0.6f;
      p.browTiltR  = -0.6f;
      p.mouthCurve = -0.55f;
      p.mouthOpen  = 0.16f;
      break;
    case PetExpression::NOTIFICATION_ALERT:
      p.eyeOpenL   = 1.08f;
      p.eyeOpenR   = 1.08f;
      p.eyeLookY   = -0.25f;
      p.pupilScale = 1.05f;
      p.mouthCurve = 0.40f;
      p.mouthOpen  = 0.45f;
      break;
    default:
      break;
  }
  return p;
}

void PetFaceRenderer::update(uint32_t dtMs, PetExpression expr) {
  if (dtMs > 120) dtMs = 120;
  const float dtSec = static_cast<float>(dtMs) * 0.001f;
  animSec_ += dtSec;
  if (animSec_ > 10000.0f) {
    animSec_ -= 10000.0f;
  }

  if (expr != lastExpr_) {
    lastExpr_ = expr;
    exprBlendT_ = 0.0f;
    if (expr == PetExpression::EXCITED || expr == PetExpression::NOTIFICATION_ALERT ||
        expr == PetExpression::PROUD || expr == PetExpression::HAPPY) {
      triggerBounce(0.65f);
    } else if (expr == PetExpression::DIZZY || expr == PetExpression::PANIC) {
      triggerWobble(0.6f);
    }
  }
  exprBlendT_ = clampF(exprBlendT_ + dtSec * 4.5f, 0.0f, 1.0f);

  FacePose tgt = targetPoseFor(expr, animSec_);
  if (expr != PetExpression::ASLEEP && expr != PetExpression::SLEEPY &&
      expr != PetExpression::FOCUS) {
    tgt.eyeLookX = clampF(tgt.eyeLookX + gazeTargetX_, -1.0f, 1.0f);
    tgt.eyeLookY = clampF(tgt.eyeLookY + gazeTargetY_, -1.0f, 1.0f);
  }

  // Natural random blinking (only for open-eye expressions, matching v1 squash blink)
  const bool allowBlink = (expr != PetExpression::ASLEEP &&
                           expr != PetExpression::SLEEPY &&
                           expr != PetExpression::YAWN &&
                           expr != PetExpression::HAPPY &&
                           expr != PetExpression::PROUD &&
                           expr != PetExpression::DIZZY &&
                           expr != PetExpression::SICK_LOW_BAT &&
                           expr != PetExpression::LOVE);
  if (allowBlink) {
    if (blinking_) {
      blinkTimerMs_ = static_cast<uint16_t>(blinkTimerMs_ + dtMs);
      if (blinkTimerMs_ >= blinkDurationMs_) {
        blinking_ = false;
        blinkTimerMs_ = 0;
        if (pendingDoubleBlink_) {
          pendingDoubleBlink_ = false;
          blinkCooldownMs_ = 110;
        } else {
          blinkCooldownMs_ = 2500UL + (nextRand() % 2300UL);
        }
      }
    } else {
      if (dtMs >= blinkCooldownMs_) {
        blinking_ = true;
        blinkTimerMs_ = 0;
        blinkDurationMs_ = 140;
        pendingDoubleBlink_ = ((nextRand() % 7U) == 0);
      } else {
        blinkCooldownMs_ -= dtMs;
      }
    }
  } else {
    blinking_ = false;
  }

  float blinkFactor = 1.0f;
  if (blinking_ && blinkDurationMs_ > 0) {
    float u = clampF(static_cast<float>(blinkTimerMs_) / static_cast<float>(blinkDurationMs_), 0.0f, 1.0f);
    float closed = (u < 0.48f)
                       ? easeInOutCubic(u / 0.48f)
                       : (1.0f - easeInOutCubic((u - 0.48f) / 0.52f));
    blinkFactor = 1.0f - 0.90f * closed;
  }

  const float poseSpeed = 9.0f + 4.5f * easeOutCubic(exprBlendT_);
  const float gazeSpeed = 12.0f;
  pose_.eyeLookX   = approachCubic(pose_.eyeLookX,   tgt.eyeLookX,   gazeSpeed, dtSec);
  pose_.eyeLookY   = approachCubic(pose_.eyeLookY,   tgt.eyeLookY,   gazeSpeed, dtSec);
  pose_.eyeOpenL   = approachCubic(pose_.eyeOpenL,   tgt.eyeOpenL * blinkFactor, 22.0f, dtSec);
  pose_.eyeOpenR   = approachCubic(pose_.eyeOpenR,   tgt.eyeOpenR * blinkFactor, 22.0f, dtSec);
  pose_.eyeSquintL = approachCubic(pose_.eyeSquintL, tgt.eyeSquintL, poseSpeed, dtSec);
  pose_.eyeSquintR = approachCubic(pose_.eyeSquintR, tgt.eyeSquintR, poseSpeed, dtSec);
  pose_.browTiltL  = approachCubic(pose_.browTiltL,  tgt.browTiltL,  poseSpeed, dtSec);
  pose_.browTiltR  = approachCubic(pose_.browTiltR,  tgt.browTiltR,  poseSpeed, dtSec);
  pose_.pupilScale = approachCubic(pose_.pupilScale, tgt.pupilScale, poseSpeed, dtSec);
  pose_.mouthCurve = approachCubic(pose_.mouthCurve, tgt.mouthCurve, poseSpeed, dtSec);
  pose_.mouthOpen  = approachCubic(pose_.mouthOpen,  tgt.mouthOpen,  poseSpeed, dtSec);
  pose_.blush      = approachCubic(pose_.blush,      tgt.blush,      7.0f,      dtSec);

  // Spring physics for bounce & squash-and-stretch
  bounceVel_    += (-46.0f * bounceOffset_ - 8.0f * bounceVel_) * dtSec;
  bounceOffset_  = clampF(bounceOffset_ + bounceVel_ * dtSec, -0.25f, 0.25f);

  squashVel_ += (-54.0f * squash_ - 9.0f * squashVel_) * dtSec;
  squash_     = clampF(squash_ + squashVel_ * dtSec, -0.22f, 0.22f);

  // Wobble decay
  wobblePhase_ += dtSec * 22.0f;
  if (wobblePhase_ > TWO_PI_F * 100.0f) wobblePhase_ -= TWO_PI_F * 100.0f;
  wobbleAmp_ *= std::exp(-2.8f * dtSec);
  if (wobbleAmp_ < 0.01f) wobbleAmp_ = 0.0f;

  // Ambient expression particles
  ambientParticleMs_ += dtMs;
  if (expr == PetExpression::ASLEEP && ambientParticleMs_ >= 1100) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::ZZZ, 0.80f, 0.36f, 0.04f, -0.20f, 1700);
  } else if (expr == PetExpression::SLEEPY && ambientParticleMs_ >= 1400) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::ZZZ, 0.81f, 0.38f, 0.03f, -0.18f, 1600);
  } else if (expr == PetExpression::LOVE && ambientParticleMs_ >= 580) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::HEART, randRange(0.18f, 0.82f), 0.34f,
                  randRange(-0.04f, 0.04f), -0.22f, 1300);
  } else if (expr == PetExpression::MUSIC_DANCE && ambientParticleMs_ >= 520) {
    ambientParticleMs_ = 0;
    bool leftSide = (nextRand() & 1U) == 0;
    spawnParticle(ParticleKind::NOTE, leftSide ? 0.08f : 0.90f, 0.44f,
                  leftSide ? -0.04f : 0.04f, -0.22f, 1250);
  } else if ((expr == PetExpression::EXCITED || expr == PetExpression::PROUD) &&
             ambientParticleMs_ >= 700) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::STAR, randRange(0.10f, 0.90f), randRange(0.12f, 0.42f),
                  randRange(-0.03f, 0.03f), -0.10f, 950);
  } else if ((expr == PetExpression::PANIC || expr == PetExpression::SICK_LOW_BAT) &&
             ambientParticleMs_ >= 850) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::SWEAT, 0.86f, 0.28f, 0.02f, 0.24f, 850);
  } else if (expr == PetExpression::SAD && ambientParticleMs_ >= 1300) {
    ambientParticleMs_ = 0;
    bool leftEye = (nextRand() & 1U) == 0;
    spawnParticle(ParticleKind::TEAR, leftEye ? 0.30f : 0.70f, 0.65f, 0.0f, 0.25f, 900);
  } else if (expr == PetExpression::DIZZY && ambientParticleMs_ >= 600) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::STAR, randRange(0.15f, 0.85f), 0.16f,
                  randRange(-0.08f, 0.08f), -0.06f, 850);
  } else if (ambientParticleMs_ > 3000) {
    ambientParticleMs_ = 0;
  }

  // Update fixed-pool particles
  for (uint8_t i = 0; i < MAX_PARTICLES; ++i) {
    Particle& p = particles_[i];
    if (!p.active) continue;
    p.ageMs = static_cast<uint16_t>(p.ageMs + dtMs);
    if (p.ageMs >= p.lifeMs) {
      p.active = false;
      continue;
    }
    p.nx += p.nvx * dtSec;
    p.ny += p.nvy * dtSec;
    if (p.kind == ParticleKind::ZZZ || p.kind == ParticleKind::HEART || p.kind == ParticleKind::NOTE) {
      p.nx += std::sin(animSec_ * 4.0f + p.phase) * 0.06f * dtSec;
    } else if (p.kind == ParticleKind::SWEAT || p.kind == ParticleKind::TEAR || p.kind == ParticleKind::CRUMB) {
      p.nvy += 0.35f * dtSec;
    }
  }

  // Update animated butterfly
  if (butterfly_.active) {
    butterfly_.ageMs += dtMs;
    butterfly_.nx += butterfly_.nvx * dtSec;
    butterfly_.wingPhase += dtSec * 22.0f;
    float tSec = static_cast<float>(butterfly_.ageMs) * 0.001f;
    butterfly_.ny = clampF(butterfly_.baseNy +
                               std::sin(tSec * butterfly_.waveFreq) * butterfly_.waveAmp,
                           0.08f, 0.62f);
    if (butterfly_.ageMs >= butterfly_.maxLifeMs ||
        butterfly_.nx < -0.12f || butterfly_.nx > 1.12f) {
      butterfly_.active = false;
    }
  }
}

void PetFaceRenderer::draw(IRenderer& r, PetSpecies species, PetHat hat, PetExpression expr) const {
  const int16_t W = r.width();
  const int16_t H = r.height();
  const int16_t u = minI16(static_cast<int16_t>(W / 2), H);
  if (u <= 0) return;

  // Organic breathing bob (matches v1's gentle ~1.5 px float on 128x64)
  float breathFreq = (expr == PetExpression::ASLEEP || expr == PetExpression::SLEEPY) ? 1.5f
                     : (expr == PetExpression::EXCITED || expr == PetExpression::MUSIC_DANCE) ? 6.283f
                     : (expr == PetExpression::PANIC) ? 14.0f
                     : 3.5f;
  float breathAmp  = (expr == PetExpression::ASLEEP) ? 0.020f
                     : (expr == PetExpression::MUSIC_DANCE) ? 0.048f
                     : (expr == PetExpression::EXCITED) ? 0.040f
                     : 0.023f;
  float breathY    = std::sin(animSec_ * breathFreq) * breathAmp;

  float danceX     = (expr == PetExpression::MUSIC_DANCE)
                         ? std::sin(animSec_ * 3.1415f) * 0.055f
                         : 0.0f;
  float panicJitX  = (expr == PetExpression::PANIC)
                         ? std::sin(animSec_ * 42.0f) * 0.028f
                         : (expr == PetExpression::SICK_LOW_BAT)
                               ? std::sin(animSec_ * 26.0f) * 0.012f
                               : 0.0f;
  float wobbleX    = std::sin(wobblePhase_) * wobbleAmp_ * 0.065f;
  float wobbleY    = std::cos(wobblePhase_ * 0.5f) * wobbleAmp_ * 0.025f;

  // Giant full-screen v1 eye geometry (exact 24x26 at lex=26, rex=78, baseY=17 on 128x64)
  float sq = squash_ + ((expr == PetExpression::MUSIC_DANCE) ? (std::sin(animSec_ * 6.283f) * 0.045f) : 0.0f);
  int16_t eyeW       = maxI16(10, sc(W, 0.1875f * (1.0f - sq * 0.35f)));
  int16_t eyeH       = maxI16(10, sc(H, 0.40625f * (1.0f + sq * 0.35f)));
  int16_t eyeSpacing = maxI16(12, sc(W, 0.203125f));

  int16_t cx = static_cast<int16_t>(W / 2) +
               sc(u, danceX + panicJitX + wobbleX + tiltParallaxX_ * 0.045f);
  int16_t eyeY = sc(H, 0.46875f + vertShiftFrac_) +
                 sc(u, breathY + bounceOffset_ * 0.22f + wobbleY + tiltParallaxY_ * 0.035f);

  // 1. Optional species corner accents (MOCHI_BOT = pure frameless v1 screen face!)
  drawSpeciesAccents(r, species, hat, cx, eyeY, W, H, u);

  // 2. Optional hat perched cleanly along top margin above eyes
  int16_t eyeTopY  = static_cast<int16_t>(eyeY - eyeH / 2);
  int16_t eyeSpanW = static_cast<int16_t>(eyeSpacing * 2 + eyeW);
  drawHat(r, hat, cx, eyeTopY, eyeSpanW, H, u);

  // 3. Expressive v1-style eyes
  drawEyes(r, expr, cx, eyeY, eyeSpacing, eyeW, eyeH, u);

  // 4. Cheek blush slashes (///   ///)
  if (pose_.blush > 0.08f) {
    int16_t cheekY = static_cast<int16_t>(eyeY + eyeH / 2 - 1);
    int16_t cheekSpacing = static_cast<int16_t>(eyeSpacing + maxI16(6, sc(W, 0.156f)));
    bool leftOnly = (expr == PetExpression::WINK);
    drawBlush(r, cx, cheekY, cheekSpacing, u, pose_.blush, leftOnly);
  }

  // 5. Bold v1-style mouths
  int16_t mouthY = static_cast<int16_t>(eyeY + eyeH / 2 + maxI16(2, sc(H, 0.047f)));
  drawMouth(r, expr, cx, mouthY, W, H, u);

  // 6. Expression badges (?, !, anger vein, low-bat icon, snack dot)
  drawExpressionAccents(r, expr, cx, eyeY, eyeSpacing, eyeW, eyeH, W, u);

  // 7. Particles & animated butterfly on top
  drawParticles(r, u);
  drawButterfly(r, u);
}

void PetFaceRenderer::drawSpeciesAccents(IRenderer& r, PetSpecies species, PetHat hat,
                                         int16_t cx, int16_t eyeY,
                                         int16_t W, int16_t H, int16_t u) const {
  if (species == PetSpecies::MOCHI_BOT) {
    // Pure v1 frameless robot-screen face: the entire OLED glass is the face!
    (void)hat; (void)cx; (void)eyeY; (void)W; (void)H; (void)u;
    return;
  }

  switch (species) {
    case PetSpecies::CAT: {
      // Subtle top-corner cat ears + edge whiskers (never enclosing/shrinking the v1 face!)
      int16_t earW = maxI16(7, sc(W, 0.10f));
      int16_t earH = maxI16(6, sc(H, 0.14f));
      int16_t earX = maxI16(14, sc(W, 0.25f));
      int16_t baseY = maxI16(7, sc(H, 0.14f));
      r.drawTriangle(static_cast<int16_t>(cx - earX - earW / 2), baseY,
                     static_cast<int16_t>(cx - earX + earW / 2), baseY,
                     static_cast<int16_t>(cx - earX - 2), 1, Color::ON);
      r.drawTriangle(static_cast<int16_t>(cx + earX - earW / 2), baseY,
                     static_cast<int16_t>(cx + earX + earW / 2), baseY,
                     static_cast<int16_t>(cx + earX + 2), 1, Color::ON);
      int16_t wLen = maxI16(6, sc(W, 0.07f));
      int16_t wy1 = static_cast<int16_t>(eyeY + maxI16(3, sc(H, 0.08f)));
      int16_t wy2 = static_cast<int16_t>(wy1 + maxI16(4, sc(H, 0.08f)));
      r.drawLine(1, wy1, wLen, static_cast<int16_t>(wy1 + 1), Color::ON);
      r.drawLine(1, wy2, wLen, static_cast<int16_t>(wy2 - 1), Color::ON);
      r.drawLine(static_cast<int16_t>(W - 2), wy1, static_cast<int16_t>(W - 1 - wLen),
                 static_cast<int16_t>(wy1 + 1), Color::ON);
      r.drawLine(static_cast<int16_t>(W - 2), wy2, static_cast<int16_t>(W - 1 - wLen),
                 static_cast<int16_t>(wy2 - 1), Color::ON);
      (void)earH;
      break;
    }

    case PetSpecies::FOX: {
      // Sharp outer fox ears at top corners + subtle edge cheek tufts
      int16_t earW = maxI16(9, sc(W, 0.12f));
      int16_t earX = maxI16(16, sc(W, 0.27f));
      int16_t baseY = maxI16(8, sc(H, 0.16f));
      r.fillTriangle(static_cast<int16_t>(cx - earX - earW / 2), baseY,
                     static_cast<int16_t>(cx - earX + earW / 2), baseY,
                     static_cast<int16_t>(cx - earX - 4), 1, Color::ON);
      r.fillTriangle(static_cast<int16_t>(cx - earX - earW / 4), static_cast<int16_t>(baseY - 1),
                     static_cast<int16_t>(cx - earX + earW / 4), static_cast<int16_t>(baseY - 1),
                     static_cast<int16_t>(cx - earX - 2), 4, Color::OFF);
      r.fillTriangle(static_cast<int16_t>(cx + earX - earW / 2), baseY,
                     static_cast<int16_t>(cx + earX + earW / 2), baseY,
                     static_cast<int16_t>(cx + earX + 4), 1, Color::ON);
      r.fillTriangle(static_cast<int16_t>(cx + earX - earW / 4), static_cast<int16_t>(baseY - 1),
                     static_cast<int16_t>(cx + earX + earW / 4), static_cast<int16_t>(baseY - 1),
                     static_cast<int16_t>(cx + earX + 2), 4, Color::OFF);
      int16_t ty = static_cast<int16_t>(eyeY + maxI16(4, sc(H, 0.10f)));
      r.drawLine(1, ty, maxI16(5, sc(W, 0.05f)), static_cast<int16_t>(ty - 2), Color::ON);
      r.drawLine(1, static_cast<int16_t>(ty + 3), maxI16(6, sc(W, 0.06f)), static_cast<int16_t>(ty + 3), Color::ON);
      r.drawLine(static_cast<int16_t>(W - 2), ty, static_cast<int16_t>(W - 1 - maxI16(5, sc(W, 0.05f))),
                 static_cast<int16_t>(ty - 2), Color::ON);
      r.drawLine(static_cast<int16_t>(W - 2), static_cast<int16_t>(ty + 3),
                 static_cast<int16_t>(W - 1 - maxI16(6, sc(W, 0.06f))), static_cast<int16_t>(ty + 3), Color::ON);
      break;
    }

    case PetSpecies::GHOST: {
      // Animated wavy ghost bottom hem + floating side wisps
      int16_t hemY = static_cast<int16_t>(H - maxI16(3, sc(H, 0.06f)));
      int16_t amp  = maxI16(1, sc(H, 0.032f));
      int16_t prevX = 2;
      int16_t prevY = hemY;
      for (int16_t x = 6; x <= W - 3; x = static_cast<int16_t>(x + 4)) {
        float frac = static_cast<float>(x) / static_cast<float>(W);
        int16_t y = static_cast<int16_t>(hemY + static_cast<int16_t>(std::sin(frac * 4.0f * TWO_PI_F + animSec_ * 4.2f) * amp));
        r.drawLine(prevX, prevY, x, y, Color::ON);
        prevX = x;
        prevY = y;
      }
      int16_t armBob = sc(u, std::sin(animSec_ * 3.6f) * 0.03f);
      int16_t armR = maxI16(2, sc(u, 0.045f));
      r.drawCircle(static_cast<int16_t>(armR + 2), static_cast<int16_t>(eyeY + 6 + armBob), armR, Color::ON);
      r.drawCircle(static_cast<int16_t>(W - armR - 3), static_cast<int16_t>(eyeY + 6 - armBob), armR, Color::ON);
      break;
    }

    case PetSpecies::BUNNY: {
      // Tall cute ears tucked cleanly above/outside eye columns
      int16_t earW = maxI16(5, sc(W, 0.055f));
      int16_t earH = maxI16(8, sc(H, 0.17f));
      int16_t sway = sc(u, std::sin(animSec_ * 2.8f) * 0.02f + tiltParallaxX_ * 0.03f);
      int16_t lx = static_cast<int16_t>(cx - maxI16(14, sc(W, 0.21f)) - earW / 2 + sway);
      int16_t rx = static_cast<int16_t>(cx + maxI16(14, sc(W, 0.21f)) - earW / 2 + sway);
      r.fillRoundRect(lx, 1, earW, earH, maxI16(2, earW / 2), Color::ON);
      if (earW >= 5) {
        r.fillRoundRect(static_cast<int16_t>(lx + 2), 3, static_cast<int16_t>(earW - 4),
                        maxI16(3, static_cast<int16_t>(earH - 4)), 1, Color::OFF);
      }
      r.fillRoundRect(rx, 2, earW, static_cast<int16_t>(earH - 1), maxI16(2, earW / 2), Color::ON);
      r.fillRoundRect(static_cast<int16_t>(rx + earW - 2), 3, maxI16(4, sc(W, 0.05f)),
                      maxI16(3, sc(H, 0.06f)), 1, Color::ON);
      break;
    }

    default:
      break;
  }
}

void PetFaceRenderer::drawHat(IRenderer& r, PetHat hat,
                              int16_t cx, int16_t eyeTopY,
                              int16_t eyeSpanW, int16_t H, int16_t u) const {
  if (hat == PetHat::NONE) return;
  int16_t baseY = maxI16(7, static_cast<int16_t>(eyeTopY - maxI16(3, sc(H, 0.05f))));

  switch (hat) {
    case PetHat::CROWN: {
      int16_t cw = maxI16(14, sc(u, 0.36f));
      int16_t ch = maxI16(6, sc(H, 0.14f));
      int16_t lx = static_cast<int16_t>(cx - cw / 2);
      int16_t rx = static_cast<int16_t>(cx + cw / 2);
      r.fillRect(lx, static_cast<int16_t>(baseY - 3), cw, 3, Color::ON);
      r.fillTriangle(lx, static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(lx + cw / 3), static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(lx + 1), maxI16(1, static_cast<int16_t>(baseY - ch)), Color::ON);
      r.fillTriangle(static_cast<int16_t>(cx - cw / 5), static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(cx + cw / 5), static_cast<int16_t>(baseY - 2),
                     cx, maxI16(1, static_cast<int16_t>(baseY - ch - 1)), Color::ON);
      r.fillTriangle(static_cast<int16_t>(rx - cw / 3), static_cast<int16_t>(baseY - 2),
                     rx, static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(rx - 1), maxI16(1, static_cast<int16_t>(baseY - ch)), Color::ON);
      r.drawPixel(cx, static_cast<int16_t>(baseY - 2), Color::OFF);
      break;
    }

    case PetHat::BEANIE: {
      int16_t bw = maxI16(18, sc(u, 0.50f));
      int16_t bh = maxI16(6, sc(H, 0.12f));
      int16_t bx = static_cast<int16_t>(cx - bw / 2);
      int16_t by = maxI16(3, static_cast<int16_t>(baseY - bh));
      r.fillRoundRect(bx, by, bw, bh, maxI16(2, bh / 2), Color::ON);
      r.fillRoundRect(static_cast<int16_t>(bx - 1), static_cast<int16_t>(baseY - 2),
                      static_cast<int16_t>(bw + 2), 3, 1, Color::ON);
      for (int16_t x = static_cast<int16_t>(bx + 2); x < static_cast<int16_t>(bx + bw - 1); x = static_cast<int16_t>(x + 4)) {
        r.drawLine(x, static_cast<int16_t>(baseY - 2), x, baseY, Color::OFF);
      }
      r.fillCircle(cx, maxI16(1, static_cast<int16_t>(by - 1)), 2, Color::ON);
      break;
    }

    case PetHat::WIZARD: {
      int16_t brimW = maxI16(20, sc(u, 0.56f));
      int16_t coneW = maxI16(12, sc(u, 0.32f));
      int16_t tipY  = maxI16(1, static_cast<int16_t>(baseY - maxI16(7, sc(H, 0.17f))));
      r.fillRoundRect(static_cast<int16_t>(cx - brimW / 2), static_cast<int16_t>(baseY - 2),
                      brimW, 3, 1, Color::ON);
      r.fillTriangle(static_cast<int16_t>(cx - coneW / 2), static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(cx + coneW / 2), static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(cx + 4), tipY, Color::ON);
      r.drawPixel(cx, static_cast<int16_t>(baseY - 5), Color::OFF);
      break;
    }

    case PetHat::HEADPHONES: {
      int16_t halfW = static_cast<int16_t>(eyeSpanW / 2 + maxI16(6, sc(u, 0.14f)));
      int16_t bandY = maxI16(2, static_cast<int16_t>(baseY - 6));
      int16_t cupW  = maxI16(4, sc(u, 0.08f));
      int16_t cupH  = maxI16(12, sc(H, 0.30f));
      int16_t cupY  = static_cast<int16_t>(eyeTopY + 3);
      int16_t lx    = maxI16(1, static_cast<int16_t>(cx - halfW - cupW));
      int16_t rx    = minI16(static_cast<int16_t>(r.width() - cupW - 2), static_cast<int16_t>(cx + halfW));
      r.drawLine(static_cast<int16_t>(lx + cupW / 2), cupY, static_cast<int16_t>(lx + cupW + 4), bandY, Color::ON);
      r.drawLine(static_cast<int16_t>(lx + cupW + 4), bandY, static_cast<int16_t>(rx - 4), bandY, Color::ON);
      r.drawLine(static_cast<int16_t>(lx + cupW + 4), static_cast<int16_t>(bandY + 1),
                 static_cast<int16_t>(rx - 4), static_cast<int16_t>(bandY + 1), Color::ON);
      r.drawLine(static_cast<int16_t>(rx - 4), bandY, static_cast<int16_t>(rx + cupW / 2), cupY, Color::ON);
      r.fillRoundRect(lx, cupY, cupW + 1, cupH, 2, Color::ON);
      r.fillRoundRect(rx, cupY, cupW + 1, cupH, 2, Color::ON);
      break;
    }

    case PetHat::HALO: {
      int16_t bob = sc(u, std::sin(animSec_ * 3.0f) * 0.02f);
      int16_t hy  = maxI16(3, static_cast<int16_t>(baseY - 4 + bob));
      int16_t hw  = maxI16(16, sc(u, 0.42f));
      int16_t hh  = maxI16(4, sc(H, 0.08f));
      r.drawRoundRect(static_cast<int16_t>(cx - hw / 2), static_cast<int16_t>(hy - hh / 2),
                      hw, hh, maxI16(2, hh / 2), Color::ON);
      break;
    }

    default:
      break;
  }
}

void PetFaceRenderer::drawSpiralEye(IRenderer& r, int16_t cx, int16_t cy,
                                    int16_t maxR, float spinOffset) const {
  if (maxR < 4) maxR = 4;
  int16_t prevX = cx;
  int16_t prevY = cy;
  const int steps = 30;
  const float turns = 2.4f * TWO_PI_F;
  for (int i = 1; i <= steps; ++i) {
    float t = static_cast<float>(i) / static_cast<float>(steps);
    float ang = t * turns + spinOffset;
    float rad = t * static_cast<float>(maxR);
    int16_t x = static_cast<int16_t>(cx + static_cast<int16_t>(std::cos(ang) * rad));
    int16_t y = static_cast<int16_t>(cy + static_cast<int16_t>(std::sin(ang) * rad));
    r.drawLine(prevX, prevY, x, y, Color::ON);
    prevX = x;
    prevY = y;
  }
}

void PetFaceRenderer::drawChevronEye(IRenderer& r, int16_t cx, int16_t cy,
                                     int16_t w, int16_t h, bool upward, int16_t thickness) const {
  int16_t halfW = maxI16(4, static_cast<int16_t>(w / 2));
  int16_t peak  = maxI16(3, h);
  int16_t leftX = static_cast<int16_t>(cx - halfW);
  int16_t rightX = static_cast<int16_t>(cx + halfW);
  int16_t baseY = upward ? static_cast<int16_t>(cy + peak / 2 - thickness / 2)
                         : static_cast<int16_t>(cy - peak / 2 - thickness / 2);
  int16_t apexY = upward ? static_cast<int16_t>(cy - peak / 2 - thickness / 2)
                         : static_cast<int16_t>(cy + peak / 2 - thickness / 2);

  for (int16_t t = 0; t < thickness; ++t) {
    r.drawLine(leftX, static_cast<int16_t>(baseY + t), cx, static_cast<int16_t>(apexY + t), Color::ON);
    r.drawLine(cx, static_cast<int16_t>(apexY + t), rightX, static_cast<int16_t>(baseY + t), Color::ON);
  }
}

void PetFaceRenderer::drawV1Iris(IRenderer& r, int16_t ix, int16_t iy,
                                 int16_t irisW, int16_t irisH, IrisStyle style) const {
  int16_t irRad = maxI16(1, minI16(static_cast<int16_t>(irisW / 2), static_cast<int16_t>(irisH * 4 / 10)));
  r.fillRoundRect(ix, iy, irisW, irisH, irRad, Color::OFF);

  if (style == IrisStyle::HEART_PUPIL) {
    // Classic v1 adorable white mini heart cutout inside the dark iris
    if (irisW >= 8 && irisH >= 10) {
      int16_t hx = static_cast<int16_t>(ix + (irisW - 6) / 2);
      int16_t hy = static_cast<int16_t>(iy + (irisH - 4) / 2 - 1);
      r.drawPixel(static_cast<int16_t>(hx + 1), hy, Color::ON);
      r.drawPixel(static_cast<int16_t>(hx + 4), hy, Color::ON);
      r.fillRect(hx, static_cast<int16_t>(hy + 1), 6, 1, Color::ON);
      r.fillRect(static_cast<int16_t>(hx + 1), static_cast<int16_t>(hy + 2), 4, 1, Color::ON);
      r.fillRect(static_cast<int16_t>(hx + 2), static_cast<int16_t>(hy + 3), 2, 1, Color::ON);
    } else {
      r.fillRect(static_cast<int16_t>(ix + irisW / 2 - 1), static_cast<int16_t>(iy + irisH / 2 - 1), 2, 2, Color::ON);
    }
  } else if (style == IrisStyle::SPARKLE_STAR) {
    // Crisp 4-pointed sparkle star + secondary glint (exact v1 style)
    int16_t sx = static_cast<int16_t>(ix + irisW / 2 - 1);
    int16_t sy = static_cast<int16_t>(iy + irisH / 2 - 1);
    int16_t armX = maxI16(2, static_cast<int16_t>(irisW / 2 - 1));
    int16_t armY = maxI16(2, static_cast<int16_t>(irisH / 2 - 2));
    r.drawLine(static_cast<int16_t>(sx - armX), sy, static_cast<int16_t>(sx + armX), sy, Color::ON);
    r.drawLine(sx, static_cast<int16_t>(sy - armY), sx, static_cast<int16_t>(sy + armY), Color::ON);
    if (irisW >= 8) {
      r.drawPixel(static_cast<int16_t>(ix + irisW - 3), static_cast<int16_t>(iy + 2), Color::ON);
    }
  } else if (style == IrisStyle::TINY_PANIC) {
    // Tiny pinpoint highlight inside constricted panic pupil
    r.drawPixel(static_cast<int16_t>(ix + 1), static_cast<int16_t>(iy + 1), Color::ON);
  } else {
    // Classic v1 Glistening Anime Iris: primary 3x3 specular reflection + subtle bottom-right glint
    int16_t glintW = maxI16(2, static_cast<int16_t>((irisW * 3 + 5) / 10));
    int16_t glintX = static_cast<int16_t>(ix + maxI16(1, irisW / 5));
    int16_t glintY = static_cast<int16_t>(iy + maxI16(1, irisH / 6));
    r.fillRect(glintX, glintY, glintW, glintW, Color::ON);
    if (irisW >= 8 && irisH >= 10) {
      r.drawPixel(static_cast<int16_t>(ix + irisW - 4), static_cast<int16_t>(iy + irisH - 4), Color::ON);
    }
  }
}

void PetFaceRenderer::drawV1Eye(IRenderer& r, int16_t ex, int16_t ey,
                                int16_t eyeW, int16_t eyeH, float openness,
                                float squint, float browTilt, bool isLeft,
                                IrisStyle irisStyle, bool watery) const {
  int16_t curH = maxI16(3, static_cast<int16_t>(static_cast<float>(eyeH) * clampF(openness, 0.10f, 1.15f)));
  int16_t curW = eyeW;
  int16_t left = static_cast<int16_t>(ex - curW / 2);
  int16_t top  = static_cast<int16_t>(ey - curH / 2);
  int16_t baseRad = maxI16(3, static_cast<int16_t>((eyeH * 7 + 13) / 26));
  int16_t rad = minI16(baseRad, minI16(static_cast<int16_t>(curW / 2), static_cast<int16_t>(curH / 2)));

  // Bright v1 glowing eye socket
  r.fillRoundRect(left, top, curW, curH, rad, Color::ON);

  // Draw gliding v1 dark iris when eye isn't squashed shut in a blink
  int16_t irisW = maxI16(4, static_cast<int16_t>((curW * 10 + 12) / 24));
  int16_t irisH = maxI16(5, static_cast<int16_t>((eyeH * 12 + 13) / 26));
  if (irisStyle == IrisStyle::TINY_PANIC) {
    irisW = maxI16(4, static_cast<int16_t>(irisW / 2));
    irisH = maxI16(4, static_cast<int16_t>(irisH / 2));
  }

  if (curH >= irisH + 3) {
    int16_t marginX = maxI16(2, static_cast<int16_t>(curW / 8));
    int16_t marginY = maxI16(2, static_cast<int16_t>(curH / 8));
    int16_t travelX = maxI16(1, static_cast<int16_t>((curW - irisW) / 2 - marginX));
    int16_t travelY = maxI16(1, static_cast<int16_t>((curH - irisH) / 2 - marginY));

    int16_t ix = static_cast<int16_t>(ex - irisW / 2 + static_cast<int16_t>(pose_.eyeLookX * travelX));
    int16_t iy = static_cast<int16_t>(ey - irisH / 2 + static_cast<int16_t>(pose_.eyeLookY * travelY));
    ix = clampI16(ix, static_cast<int16_t>(left + marginX), static_cast<int16_t>(left + curW - irisW - marginX));
    iy = clampI16(iy, static_cast<int16_t>(top + marginY), static_cast<int16_t>(top + curH - irisH - marginY));

    drawV1Iris(r, ix, iy, irisW, irisH, irisStyle);

    if (watery && curH > irisH + 5) {
      r.drawLine(static_cast<int16_t>(ex - curW / 4), static_cast<int16_t>(top + curH - 2),
                 static_cast<int16_t>(ex + curW / 4), static_cast<int16_t>(top + curH - 2), Color::OFF);
    }
  }

  // Lower-lid happy squint mask
  if (squint > 0.20f && curH > 8) {
    int16_t cutH = static_cast<int16_t>(static_cast<float>(curH) * 0.35f * squint);
    r.fillRect(left, static_cast<int16_t>(top + curH - cutH), curW, cutH, Color::OFF);
  }

  // Expressive brow cut (ANGRY V or SAD /) slicing cleanly across top of eye socket
  if (absF(browTilt) > 0.18f && curH > 8) {
    int16_t slope = static_cast<int16_t>(browTilt * static_cast<float>(curH) * 0.34f);
    int16_t yOuter = static_cast<int16_t>(top - 1 + ((slope < 0) ? -slope : 0));
    int16_t yInner = static_cast<int16_t>(top - 1 + ((slope > 0) ? slope : 0));
    int16_t x0 = static_cast<int16_t>(left - 1);
    int16_t x1 = static_cast<int16_t>(left + curW + 1);
    int16_t yL = isLeft ? yOuter : yInner;
    int16_t yR = isLeft ? yInner : yOuter;
    r.fillTriangle(x0, static_cast<int16_t>(top - 4), x1, static_cast<int16_t>(top - 4), x0, yL, Color::OFF);
    r.fillTriangle(x1, static_cast<int16_t>(top - 4), x1, yR, x0, yL, Color::OFF);
    r.drawLine(x0, static_cast<int16_t>(yL + 1), x1, static_cast<int16_t>(yR + 1), Color::ON);
  }
}

void PetFaceRenderer::drawEyes(IRenderer& r, PetExpression expr,
                               int16_t cx, int16_t eyeY, int16_t eyeSpacing,
                               int16_t eyeW, int16_t eyeH, int16_t u) const {
  int16_t lx = static_cast<int16_t>(cx - eyeSpacing);
  int16_t rx = static_cast<int16_t>(cx + eyeSpacing);
  int16_t thick = maxI16(2, sc(u, 0.055f)); // ~4 px bold v1 chevron thickness

  switch (expr) {
    case PetExpression::HAPPY:
    case PetExpression::PROUD: {
      // Exact v1 chunky upward squint chevrons (^ ^)
      drawChevronEye(r, lx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 10 / 26)), true, thick);
      drawChevronEye(r, rx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 10 / 26)), true, thick);
      break;
    }

    case PetExpression::LOVE: {
      // Exact v1 LOVE_HEARTS: glowing eyes with dark irises containing white heart pupils!
      drawV1Eye(r, lx, eyeY, eyeW, eyeH, pose_.eyeOpenL, 0.0f, 0.0f,
                true, IrisStyle::HEART_PUPIL, false);
      drawV1Eye(r, rx, eyeY, eyeW, eyeH, pose_.eyeOpenR, 0.0f, 0.0f,
                false, IrisStyle::HEART_PUPIL, false);
      break;
    }

    case PetExpression::SLEEPY: {
      // Exact v1 SLEEPY sleek horizontal rounded visor bars (20x4)
      int16_t barW = maxI16(8, static_cast<int16_t>(eyeW - 4));
      int16_t barH = maxI16(3, static_cast<int16_t>(eyeH / 6));
      int16_t barY = static_cast<int16_t>(eyeY - barH / 2);
      r.fillRoundRect(static_cast<int16_t>(lx - barW / 2), barY, barW, barH, 2, Color::ON);
      r.fillRoundRect(static_cast<int16_t>(rx - barW / 2), barY, barW, barH, 2, Color::ON);
      break;
    }

    case PetExpression::ASLEEP: {
      // Peaceful downward-curved sleeping arcs (u u)
      drawChevronEye(r, lx, static_cast<int16_t>(eyeY + 2), static_cast<int16_t>(eyeW - 4),
                     maxI16(4, static_cast<int16_t>(eyeH / 4)), false, maxI16(2, static_cast<int16_t>(thick - 1)));
      drawChevronEye(r, rx, static_cast<int16_t>(eyeY + 2), static_cast<int16_t>(eyeW - 4),
                     maxI16(4, static_cast<int16_t>(eyeH / 4)), false, maxI16(2, static_cast<int16_t>(thick - 1)));
      break;
    }

    case PetExpression::YAWN: {
      // Squeezed shut > < eyes
      int16_t sx = maxI16(4, static_cast<int16_t>(eyeW / 3));
      int16_t sy = maxI16(4, static_cast<int16_t>(eyeH / 4));
      for (int16_t t = 0; t < 2; ++t) {
        r.drawLine(static_cast<int16_t>(lx - sx), static_cast<int16_t>(eyeY - sy + t),
                   static_cast<int16_t>(lx + sx), static_cast<int16_t>(eyeY + t), Color::ON);
        r.drawLine(static_cast<int16_t>(lx + sx), static_cast<int16_t>(eyeY + t),
                   static_cast<int16_t>(lx - sx), static_cast<int16_t>(eyeY + sy + t), Color::ON);
        r.drawLine(static_cast<int16_t>(rx + sx), static_cast<int16_t>(eyeY - sy + t),
                   static_cast<int16_t>(rx - sx), static_cast<int16_t>(eyeY + t), Color::ON);
        r.drawLine(static_cast<int16_t>(rx - sx), static_cast<int16_t>(eyeY + t),
                   static_cast<int16_t>(rx + sx), static_cast<int16_t>(eyeY + sy + t), Color::ON);
      }
      break;
    }

    case PetExpression::DIZZY: {
      // Large counter-rotating spiral eyes filling the eye sockets
      int16_t maxR = maxI16(5, static_cast<int16_t>(minI16(eyeW, eyeH) / 2));
      drawSpiralEye(r, lx, eyeY, maxR, animSec_ * 8.0f);
      drawSpiralEye(r, rx, eyeY, maxR, -animSec_ * 8.0f);
      break;
    }

    case PetExpression::SICK_LOW_BAT: {
      // Bold X-eyes
      int16_t sx = maxI16(4, static_cast<int16_t>(eyeW / 3));
      int16_t sy = maxI16(4, static_cast<int16_t>(eyeH / 3));
      for (int16_t d = 0; d < 3; ++d) {
        r.drawLine(static_cast<int16_t>(lx - sx + d), static_cast<int16_t>(eyeY - sy),
                   static_cast<int16_t>(lx + sx + d), static_cast<int16_t>(eyeY + sy), Color::ON);
        r.drawLine(static_cast<int16_t>(lx + sx + d), static_cast<int16_t>(eyeY - sy),
                   static_cast<int16_t>(lx - sx + d), static_cast<int16_t>(eyeY + sy), Color::ON);
        r.drawLine(static_cast<int16_t>(rx - sx + d), static_cast<int16_t>(eyeY - sy),
                   static_cast<int16_t>(rx + sx + d), static_cast<int16_t>(eyeY + sy), Color::ON);
        r.drawLine(static_cast<int16_t>(rx + sx + d), static_cast<int16_t>(eyeY - sy),
                   static_cast<int16_t>(rx - sx + d), static_cast<int16_t>(eyeY + sy), Color::ON);
      }
      break;
    }

    case PetExpression::WINK: {
      // Exact v1 WINK: Left eye winks ^ (3 px thick), Right eye wide with SPARKLE_STAR iris
      drawChevronEye(r, lx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 9 / 26)), true, maxI16(2, static_cast<int16_t>(thick - 1)));
      drawV1Eye(r, rx, eyeY, eyeW, eyeH, pose_.eyeOpenR, 0.0f, 0.0f,
                false, IrisStyle::SPARKLE_STAR, false);
      break;
    }

    case PetExpression::MUSIC_DANCE: {
      // Rhythmic alternating v1 wink & sparkle-star eye
      float beat = std::sin(animSec_ * 6.283f);
      if (beat > 0.25f) {
        drawV1Eye(r, lx, eyeY, eyeW, eyeH, 0.96f, 0.15f, 0.0f, true, IrisStyle::SPARKLE_STAR, false);
        drawChevronEye(r, rx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 9 / 26)), true, maxI16(2, static_cast<int16_t>(thick - 1)));
      } else if (beat < -0.25f) {
        drawChevronEye(r, lx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 9 / 26)), true, maxI16(2, static_cast<int16_t>(thick - 1)));
        drawV1Eye(r, rx, eyeY, eyeW, eyeH, 0.96f, 0.15f, 0.0f, false, IrisStyle::SPARKLE_STAR, false);
      } else {
        drawChevronEye(r, lx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 10 / 26)), true, thick);
        drawChevronEye(r, rx, eyeY, eyeW, maxI16(5, static_cast<int16_t>(eyeH * 10 / 26)), true, thick);
      }
      break;
    }

    default: {
      IrisStyle iris = IrisStyle::NORMAL_GLISTEN;
      if (expr == PetExpression::EXCITED || expr == PetExpression::NOTIFICATION_ALERT ||
          expr == PetExpression::CURIOUS) {
        iris = IrisStyle::SPARKLE_STAR;
      } else if (expr == PetExpression::PANIC) {
        iris = IrisStyle::TINY_PANIC;
      }
      bool watery = (expr == PetExpression::SAD || expr == PetExpression::HUNGRY);
      drawV1Eye(r, lx, eyeY, eyeW, eyeH, pose_.eyeOpenL, pose_.eyeSquintL,
                pose_.browTiltL, true, iris, watery);
      drawV1Eye(r, rx, eyeY, eyeW, eyeH, pose_.eyeOpenR, pose_.eyeSquintR,
                pose_.browTiltR, false, iris, watery);
      break;
    }
  }
}

void PetFaceRenderer::drawBlush(IRenderer& r, int16_t cx, int16_t cheekY,
                                int16_t cheekSpacing, int16_t u, float intensity,
                                bool leftOnly) const {
  // Exact v1 diagonal blush strokes (///   ///)
  int16_t lenX = maxI16(2, sc(u, 0.062f)); // ~4 px horiz delta
  int16_t lenY = maxI16(3, sc(u, 0.094f)); // ~6 px vert delta
  int16_t gap  = maxI16(3, sc(u, 0.078f)); // ~5 px stroke spacing
  uint8_t strokes = (leftOnly || intensity <= 0.65f) ? 2 : 3;

  for (int side = -1; side <= 1; side += 2) {
    if (leftOnly && side > 0) continue;
    int16_t bx = static_cast<int16_t>(cx + side * cheekSpacing);
    int16_t startX = static_cast<int16_t>(bx - ((strokes - 1) * gap) / 2);
    for (uint8_t i = 0; i < strokes; ++i) {
      int16_t sx = static_cast<int16_t>(startX + i * gap);
      r.drawLine(sx, static_cast<int16_t>(cheekY + lenY / 2),
                 static_cast<int16_t>(sx + lenX), static_cast<int16_t>(cheekY - lenY / 2),
                 Color::ON);
    }
  }
}

void PetFaceRenderer::drawMouth(IRenderer& r, PetExpression expr,
                                int16_t cx, int16_t mouthY,
                                int16_t W, int16_t H, int16_t u) const {
  int16_t mw = maxI16(8, sc(W, 0.125f)); // 16 px on 128

  if (expr == PetExpression::SLEEPY) {
    // Calm flat sleeping line (matching v1 SLEEPY)
    int16_t hw = maxI16(3, sc(W, 0.032f));
    r.drawLine(static_cast<int16_t>(cx - hw), static_cast<int16_t>(mouthY + 1),
               static_cast<int16_t>(cx + hw), static_cast<int16_t>(mouthY + 1), Color::ON);
    return;
  }

  if (expr == PetExpression::HAPPY || expr == PetExpression::PROUD ||
      expr == PetExpression::EXCITED || expr == PetExpression::LOVE ||
      expr == PetExpression::MUSIC_DANCE) {
    // Exact v1 joyful filled open D-smile (fillCircle with upper half masked black)
    int16_t mr = maxI16(4, sc(H, (expr == PetExpression::HAPPY || expr == PetExpression::EXCITED) ? 0.094f : 0.080f));
    r.fillCircle(cx, mouthY, mr, Color::ON);
    r.fillRect(static_cast<int16_t>(cx - mr - 1), static_cast<int16_t>(mouthY - mr),
               static_cast<int16_t>(mr * 2 + 2), mr, Color::OFF);
    return;
  }

  if (expr == PetExpression::YAWN || expr == PetExpression::PANIC) {
    // Expressive open O mouth
    int16_t rx = maxI16(3, sc(u, 0.085f * (0.6f + 0.5f * pose_.mouthOpen)));
    int16_t ry = maxI16(4, sc(u, 0.115f * (0.5f + 0.7f * pose_.mouthOpen)));
    r.drawRoundRect(static_cast<int16_t>(cx - rx), static_cast<int16_t>(mouthY - 2),
                    static_cast<int16_t>(rx * 2), static_cast<int16_t>(ry + 2), rx, Color::ON);
    return;
  }

  if (expr == PetExpression::DIZZY || expr == PetExpression::SICK_LOW_BAT) {
    // Wobbly wavy '~' mouth
    int16_t prevX = static_cast<int16_t>(cx - mw / 2);
    int16_t prevY = static_cast<int16_t>(mouthY + 2);
    for (int16_t i = 1; i <= 8; ++i) {
      float t = static_cast<float>(i) / 8.0f;
      int16_t x = static_cast<int16_t>(cx - mw / 2 + static_cast<int16_t>(t * mw));
      int16_t y = static_cast<int16_t>(mouthY + 2 + static_cast<int16_t>(std::sin(t * TWO_PI_F * 1.5f + animSec_ * 5.0f) * 2.0f));
      r.drawLine(prevX, prevY, x, y, Color::ON);
      prevX = x;
      prevY = y;
    }
    return;
  }

  if (expr == PetExpression::CURIOUS || expr == PetExpression::NOTIFICATION_ALERT ||
      expr == PetExpression::ASLEEP) {
    // Cute small 'o' mouth
    int16_t mr = maxI16(2, sc(u, 0.045f + 0.025f * pose_.mouthOpen));
    r.drawCircle(cx, static_cast<int16_t>(mouthY + 2), mr, Color::ON);
    return;
  }

  if (expr == PetExpression::HUNGRY) {
    int16_t rx = maxI16(4, sc(u, 0.085f));
    int16_t ry = maxI16(3, sc(u, 0.055f + 0.03f * pose_.mouthOpen));
    r.drawRoundRect(static_cast<int16_t>(cx - rx), mouthY,
                    static_cast<int16_t>(rx * 2), static_cast<int16_t>(ry * 2), ry, Color::ON);
    int16_t droolBob = sc(u, 0.02f * absF(std::sin(animSec_ * 3.5f)));
    r.drawLine(static_cast<int16_t>(cx + rx - 1), static_cast<int16_t>(mouthY + ry * 2),
               static_cast<int16_t>(cx + rx - 1), static_cast<int16_t>(mouthY + ry * 2 + 2 + droolBob), Color::ON);
    return;
  }

  if (expr == PetExpression::ANGRY || expr == PetExpression::SAD) {
    // Clear inverted frown
    int16_t rx = maxI16(5, static_cast<int16_t>(mw / 2));
    int16_t fh = maxI16(3, sc(H, 0.062f));
    int16_t prevX = static_cast<int16_t>(cx - rx);
    int16_t prevY = static_cast<int16_t>(mouthY + fh);
    for (int i = 1; i <= 8; ++i) {
      float t = -1.0f + 2.0f * (static_cast<float>(i) / 8.0f);
      int16_t x = static_cast<int16_t>(cx + static_cast<int16_t>(t * rx));
      int16_t y = static_cast<int16_t>(mouthY + fh - static_cast<int16_t>((1.0f - t * t) * fh));
      r.drawLine(prevX, prevY, x, y, Color::ON);
      r.drawLine(prevX, static_cast<int16_t>(prevY + 1), x, static_cast<int16_t>(y + 1), Color::ON);
      prevX = x;
      prevY = y;
    }
    return;
  }

  // Exact v1 sweet curved smile (NEUTRAL / BLUSH / WINK / FOCUS):
  // fillRoundRect with upper half cleared black!
  int16_t smileW = (expr == PetExpression::WINK || expr == PetExpression::BLUSH)
                       ? maxI16(8, sc(W, 0.102f))
                       : mw;
  int16_t smileH = maxI16(4, sc(H, 0.094f)); // 6 px
  int16_t rad    = maxI16(2, static_cast<int16_t>(smileH / 2));
  int16_t topY   = static_cast<int16_t>(mouthY - 1);
  r.fillRoundRect(static_cast<int16_t>(cx - smileW / 2), topY, smileW, smileH, rad, Color::ON);
  r.fillRect(static_cast<int16_t>(cx - smileW / 2), topY, smileW, static_cast<int16_t>(smileH / 2), Color::OFF);
}

void PetFaceRenderer::drawExpressionAccents(IRenderer& r, PetExpression expr,
                                            int16_t cx, int16_t eyeY, int16_t eyeSpacing,
                                            int16_t eyeW, int16_t eyeH, int16_t W, int16_t u) const {
  int16_t rightOuter = minI16(static_cast<int16_t>(W - 11),
                              static_cast<int16_t>(cx + eyeSpacing + eyeW / 2 + 4));
  int16_t topEdge    = maxI16(3, static_cast<int16_t>(eyeY - eyeH / 2 - 2));

  if (expr == PetExpression::ANGRY) {
    int16_t ax = static_cast<int16_t>(rightOuter + 2);
    int16_t ay = static_cast<int16_t>(topEdge + 4);
    int16_t s  = maxI16(2, sc(u, 0.05f));
    r.drawLine(static_cast<int16_t>(ax - s), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - s), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - s), static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax + s), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - s), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + s), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + s), static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax + s), static_cast<int16_t>(ay + 1), Color::ON);
  } else if (expr == PetExpression::CURIOUS) {
    int16_t qy = maxI16(2, static_cast<int16_t>(topEdge + sc(u, std::sin(animSec_ * 4.0f) * 0.03f)));
    r.drawText(rightOuter, qy, "?", 1, Color::ON);
  } else if (expr == PetExpression::NOTIFICATION_ALERT) {
    int16_t by = maxI16(2, static_cast<int16_t>(topEdge + sc(u, absF(std::sin(animSec_ * 8.0f)) * -0.04f)));
    int16_t bw = maxI16(7, sc(u, 0.13f));
    int16_t bh = maxI16(10, sc(u, 0.18f));
    r.fillRoundRect(rightOuter, by, bw, bh, 2, Color::ON);
    int16_t mx = static_cast<int16_t>(rightOuter + bw / 2);
    r.drawLine(mx, static_cast<int16_t>(by + 2), mx, static_cast<int16_t>(by + bh - 5), Color::OFF);
    r.drawPixel(mx, static_cast<int16_t>(by + bh - 3), Color::OFF);
  } else if (expr == PetExpression::SICK_LOW_BAT) {
    if (static_cast<int>(animSec_ * 2.5f) % 2 == 0) {
      int16_t bx = static_cast<int16_t>(rightOuter - 2);
      int16_t by = static_cast<int16_t>(topEdge + 2);
      int16_t bw = maxI16(8, sc(u, 0.15f));
      int16_t bh = maxI16(5, sc(u, 0.09f));
      r.drawRect(bx, by, bw, bh, Color::ON);
      r.fillRect(static_cast<int16_t>(bx + bw), static_cast<int16_t>(by + 1), 2, static_cast<int16_t>(bh - 2), Color::ON);
      r.fillRect(static_cast<int16_t>(bx + 2), static_cast<int16_t>(by + 2), 2, static_cast<int16_t>(bh - 4), Color::ON);
    }
  } else if (expr == PetExpression::HUNGRY) {
    int16_t ty = static_cast<int16_t>(topEdge + 4);
    r.drawPixel(rightOuter, static_cast<int16_t>(ty + 5), Color::ON);
    r.drawCircle(static_cast<int16_t>(rightOuter + 4), static_cast<int16_t>(ty + 1), maxI16(3, sc(u, 0.055f)), Color::ON);
  }
}

void PetFaceRenderer::drawParticles(IRenderer& r, int16_t u) const {
  const int16_t W = r.width();
  const int16_t H = r.height();

  for (uint8_t i = 0; i < MAX_PARTICLES; ++i) {
    const Particle& p = particles_[i];
    if (!p.active) continue;

    int16_t px = static_cast<int16_t>(p.nx * static_cast<float>(W));
    int16_t py = static_cast<int16_t>(p.ny * static_cast<float>(H));
    float lifeFrac = static_cast<float>(p.ageMs) / static_cast<float>(p.lifeMs);

    switch (p.kind) {
      case ParticleKind::HEART: {
        // Exact v1 crisp pixel heart (7x6 growing / 5x4 fading)
        if (px >= 1 && px < W - 8 && py >= 1 && py < H - 6) {
          if (lifeFrac < 0.65f) {
            r.drawLine(static_cast<int16_t>(px + 1), py, static_cast<int16_t>(px + 2), py, Color::ON);
            r.drawLine(static_cast<int16_t>(px + 4), py, static_cast<int16_t>(px + 5), py, Color::ON);
            r.fillRect(px, static_cast<int16_t>(py + 1), 7, 2, Color::ON);
            r.fillRect(static_cast<int16_t>(px + 1), static_cast<int16_t>(py + 3), 5, 1, Color::ON);
            r.fillRect(static_cast<int16_t>(px + 2), static_cast<int16_t>(py + 4), 3, 1, Color::ON);
            r.drawPixel(static_cast<int16_t>(px + 3), static_cast<int16_t>(py + 5), Color::ON);
          } else {
            r.drawPixel(static_cast<int16_t>(px + 1), py, Color::ON);
            r.drawPixel(static_cast<int16_t>(px + 3), py, Color::ON);
            r.fillRect(px, static_cast<int16_t>(py + 1), 5, 1, Color::ON);
            r.fillRect(static_cast<int16_t>(px + 1), static_cast<int16_t>(py + 2), 3, 1, Color::ON);
            r.drawPixel(static_cast<int16_t>(px + 2), static_cast<int16_t>(py + 3), Color::ON);
          }
        }
        break;
      }

      case ParticleKind::ZZZ: {
        int16_t sz = (lifeFrac < 0.4f) ? maxI16(3, sc(u, 0.055f)) : maxI16(5, sc(u, 0.085f));
        r.drawLine(px, py, static_cast<int16_t>(px + sz), py, Color::ON);
        r.drawLine(static_cast<int16_t>(px + sz), py, px, static_cast<int16_t>(py + sz), Color::ON);
        r.drawLine(px, static_cast<int16_t>(py + sz), static_cast<int16_t>(px + sz), static_cast<int16_t>(py + sz), Color::ON);
        break;
      }

      case ParticleKind::STAR: {
        int16_t sr = maxI16(2, sc(u, 0.045f * (0.6f + 0.5f * std::sin(animSec_ * 12.0f + p.phase))));
        r.drawLine(static_cast<int16_t>(px - sr), py, static_cast<int16_t>(px + sr), py, Color::ON);
        r.drawLine(px, static_cast<int16_t>(py - sr), px, static_cast<int16_t>(py + sr), Color::ON);
        break;
      }

      case ParticleKind::SWEAT:
      case ParticleKind::TEAR: {
        int16_t dr = maxI16(1, sc(u, 0.028f));
        r.fillCircle(px, static_cast<int16_t>(py + dr), dr, Color::ON);
        r.drawLine(px, static_cast<int16_t>(py - dr), static_cast<int16_t>(px - dr), static_cast<int16_t>(py + dr), Color::ON);
        r.drawLine(px, static_cast<int16_t>(py - dr), static_cast<int16_t>(px + dr), static_cast<int16_t>(py + dr), Color::ON);
        break;
      }

      case ParticleKind::NOTE: {
        int16_t nr = maxI16(1, sc(u, 0.026f));
        int16_t stemH = maxI16(4, sc(u, 0.09f));
        r.fillCircle(px, py, nr, Color::ON);
        r.drawLine(static_cast<int16_t>(px + nr), py, static_cast<int16_t>(px + nr), static_cast<int16_t>(py - stemH), Color::ON);
        r.drawLine(static_cast<int16_t>(px + nr), static_cast<int16_t>(py - stemH),
                   static_cast<int16_t>(px + nr + 3), static_cast<int16_t>(py - stemH + 2), Color::ON);
        break;
      }

      case ParticleKind::CRUMB: {
        r.fillRect(px, py, 2, 2, Color::ON);
        break;
      }

      default:
        break;
    }
  }
}

void PetFaceRenderer::drawButterfly(IRenderer& r, int16_t u) const {
  if (!butterfly_.active) return;

  const int16_t W = r.width();
  const int16_t H = r.height();
  int16_t bx = static_cast<int16_t>(butterfly_.nx * static_cast<float>(W));
  int16_t by = static_cast<int16_t>(butterfly_.ny * static_cast<float>(H));

  float flap = 0.25f + 0.75f * absF(std::sin(butterfly_.wingPhase));
  int16_t wingW = maxI16(2, sc(u, 0.065f * flap));
  int16_t wingH = maxI16(2, sc(u, 0.055f));

  r.drawLine(bx, static_cast<int16_t>(by - 2), bx, static_cast<int16_t>(by + 2), Color::ON);
  r.fillTriangle(bx, by,
                 static_cast<int16_t>(bx - wingW), static_cast<int16_t>(by - wingH),
                 static_cast<int16_t>(bx - wingW), static_cast<int16_t>(by + 1), Color::ON);
  r.fillTriangle(bx, by,
                 static_cast<int16_t>(bx + wingW), static_cast<int16_t>(by - wingH),
                 static_cast<int16_t>(bx + wingW), static_cast<int16_t>(by + 1), Color::ON);
  r.drawLine(bx, static_cast<int16_t>(by + 1),
             static_cast<int16_t>(bx - maxI16(1, wingW - 1)), static_cast<int16_t>(by + maxI16(2, wingH / 2 + 1)), Color::ON);
  r.drawLine(bx, static_cast<int16_t>(by + 1),
             static_cast<int16_t>(bx + maxI16(1, wingW - 1)), static_cast<int16_t>(by + maxI16(2, wingH / 2 + 1)), Color::ON);
}

void PetFaceRenderer::drawMiniPet(IRenderer& r, int16_t cx, int16_t cy,
                                  PetExpression expr, uint32_t animMs,
                                  PetSpecies species) {
  const int16_t u = minI16(static_cast<int16_t>(r.width() / 2), r.height());
  if (u <= 0) return;
  (void)species;

  float tSec = static_cast<float>(animMs) * 0.001f;
  int16_t bobY = sc(u, std::sin(tSec * ((expr == PetExpression::MUSIC_DANCE) ? 6.283f : 2.6f)) * 0.025f);
  int16_t bobX = (expr == PetExpression::MUSIC_DANCE) ? sc(u, std::sin(tSec * 3.1415f) * 0.025f) : 0;

  int16_t mx = static_cast<int16_t>(cx + bobX);
  int16_t my = static_cast<int16_t>(cy + bobY);

  int16_t eyeW = maxI16(5, sc(u, 0.11f));
  int16_t eyeH = maxI16(6, sc(u, 0.13f));
  int16_t exOff = maxI16(4, static_cast<int16_t>(eyeW + 1));
  int16_t ey = static_cast<int16_t>(my - 2);
  int16_t lx = static_cast<int16_t>(mx - exOff);
  int16_t rx = static_cast<int16_t>(mx + exOff);

  if (expr == PetExpression::HAPPY || expr == PetExpression::PROUD || expr == PetExpression::MUSIC_DANCE) {
    r.drawLine(static_cast<int16_t>(lx - 3), static_cast<int16_t>(ey + 1), lx, static_cast<int16_t>(ey - 2), Color::ON);
    r.drawLine(lx, static_cast<int16_t>(ey - 2), static_cast<int16_t>(lx + 3), static_cast<int16_t>(ey + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(rx - 3), static_cast<int16_t>(ey + 1), rx, static_cast<int16_t>(ey - 2), Color::ON);
    r.drawLine(rx, static_cast<int16_t>(ey - 2), static_cast<int16_t>(rx + 3), static_cast<int16_t>(ey + 1), Color::ON);
  } else if (expr == PetExpression::ASLEEP || expr == PetExpression::SLEEPY) {
    r.fillRoundRect(static_cast<int16_t>(lx - 3), ey, 6, 2, 1, Color::ON);
    r.fillRoundRect(static_cast<int16_t>(rx - 3), ey, 6, 2, 1, Color::ON);
  } else if (expr == PetExpression::DIZZY || expr == PetExpression::SICK_LOW_BAT) {
    r.drawLine(static_cast<int16_t>(lx - 2), static_cast<int16_t>(ey - 2), static_cast<int16_t>(lx + 2), static_cast<int16_t>(ey + 2), Color::ON);
    r.drawLine(static_cast<int16_t>(lx + 2), static_cast<int16_t>(ey - 2), static_cast<int16_t>(lx - 2), static_cast<int16_t>(ey + 2), Color::ON);
    r.drawLine(static_cast<int16_t>(rx - 2), static_cast<int16_t>(ey - 2), static_cast<int16_t>(rx + 2), static_cast<int16_t>(ey + 2), Color::ON);
    r.drawLine(static_cast<int16_t>(rx + 2), static_cast<int16_t>(ey - 2), static_cast<int16_t>(rx - 2), static_cast<int16_t>(ey + 2), Color::ON);
  } else {
    bool blink = ((animMs % 3400UL) < 120UL);
    if (blink) {
      r.fillRoundRect(static_cast<int16_t>(lx - eyeW / 2), ey, eyeW, 2, 1, Color::ON);
      r.fillRoundRect(static_cast<int16_t>(rx - eyeW / 2), ey, eyeW, 2, 1, Color::ON);
    } else {
      r.fillRoundRect(static_cast<int16_t>(lx - eyeW / 2), static_cast<int16_t>(ey - eyeH / 2), eyeW, eyeH, 2, Color::ON);
      r.fillRoundRect(static_cast<int16_t>(rx - eyeW / 2), static_cast<int16_t>(ey - eyeH / 2), eyeW, eyeH, 2, Color::ON);
      r.fillRect(static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey - 1), 2, 3, Color::OFF);
      r.fillRect(static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey - 1), 2, 3, Color::OFF);
      r.drawPixel(static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey - 1), Color::ON);
      r.drawPixel(static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey - 1), Color::ON);
    }
  }

  int16_t mouthY = static_cast<int16_t>(my + maxI16(4, eyeH / 2 + 1));
  if (expr == PetExpression::SAD || expr == PetExpression::ANGRY || expr == PetExpression::SICK_LOW_BAT) {
    r.drawLine(static_cast<int16_t>(mx - 3), static_cast<int16_t>(mouthY + 1), mx, mouthY, Color::ON);
    r.drawLine(mx, mouthY, static_cast<int16_t>(mx + 3), static_cast<int16_t>(mouthY + 1), Color::ON);
  } else if (expr == PetExpression::PANIC || expr == PetExpression::YAWN) {
    r.drawCircle(mx, mouthY, 2, Color::ON);
  } else {
    r.fillRoundRect(static_cast<int16_t>(mx - 4), mouthY, 8, 3, 1, Color::ON);
    r.fillRect(static_cast<int16_t>(mx - 4), mouthY, 8, 1, Color::OFF);
  }
}
