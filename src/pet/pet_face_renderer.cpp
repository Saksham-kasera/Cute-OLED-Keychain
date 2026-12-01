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

} // namespace

PetFaceRenderer::PetFaceRenderer()
  : lastExpr_(PetExpression::NEUTRAL),
    exprBlendT_(1.0f),
    gazeTargetX_(0.0f),
    gazeTargetY_(0.0f),
    tiltParallaxX_(0.0f),
    tiltParallaxY_(0.0f),
    vertShiftFrac_(0.0f),
    blinkCooldownMs_(2800),
    blinkTimerMs_(0),
    blinkDurationMs_(150),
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
  // Apply subtle cubic shaping for silky organic settle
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
    blinkDurationMs_ = 145;
  }
}

void PetFaceRenderer::setVerticalShiftFrac(float frac) {
  vertShiftFrac_ = clampF(frac, -0.25f, 0.25f);
}

void PetFaceRenderer::spawnParticle(ParticleKind kind, float nx, float ny,
                                    float nvx, float nvy, uint16_t lifeMs) {
  if (kind == ParticleKind::NONE || lifeMs == 0) return;
  // Prefer free slot; otherwise overwrite oldest particle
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
    float ox = randRange(-0.18f, 0.18f);
    float oy = randRange(-0.10f, 0.08f);
    float vx = randRange(-0.10f, 0.10f);
    float vy = (kind == ParticleKind::SWEAT || kind == ParticleKind::TEAR)
                   ? randRange(0.14f, 0.28f)
                   : randRange(-0.26f, -0.10f);
    if (kind == ParticleKind::CRUMB) {
      // Crumbs arc toward the pet's mouth
      ox = randRange(-0.22f, 0.22f);
      oy = randRange(-0.25f, -0.10f);
      vx = -ox * 0.9f;
      vy = randRange(0.15f, 0.30f);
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
  butterfly_.baseNy    = randRange(0.18f, 0.34f);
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
  p.mouthCurve = 0.35f;
  p.mouthOpen  = 0.0f;
  p.blush      = 0.0f;

  switch (expr) {
    case PetExpression::NEUTRAL:
      p.mouthCurve = 0.32f;
      break;
    case PetExpression::HAPPY:
      p.eyeSquintL = 0.85f;
      p.eyeSquintR = 0.85f;
      p.mouthCurve = 1.0f;
      p.mouthOpen  = 0.25f;
      p.blush      = 0.65f;
      break;
    case PetExpression::EXCITED:
      p.eyeOpenL   = 1.18f;
      p.eyeOpenR   = 1.18f;
      p.pupilScale = 1.25f;
      p.mouthCurve = 1.0f;
      p.mouthOpen  = 0.72f;
      p.blush      = 0.75f;
      break;
    case PetExpression::LOVE:
      p.eyeOpenL   = 1.05f;
      p.eyeOpenR   = 1.05f;
      p.pupilScale = 1.3f;
      p.mouthCurve = 0.85f;
      p.blush      = 1.0f;
      break;
    case PetExpression::WINK:
      p.eyeOpenL   = 1.05f;
      p.eyeOpenR   = 0.08f;
      p.eyeSquintR = 0.9f;
      p.mouthCurve = 0.78f;
      p.blush      = 0.45f;
      break;
    case PetExpression::BLUSH:
      p.eyeOpenL   = 0.78f;
      p.eyeOpenR   = 0.78f;
      p.eyeLookY   = 0.35f;
      p.mouthCurve = 0.45f;
      p.blush      = 1.0f;
      break;
    case PetExpression::SLEEPY:
      p.eyeOpenL   = 0.42f + 0.08f * std::sin(animSec * 1.4f);
      p.eyeOpenR   = 0.42f + 0.08f * std::sin(animSec * 1.4f);
      p.eyeLookY   = 0.25f;
      p.mouthCurve = -0.05f;
      p.mouthOpen  = 0.18f;
      break;
    case PetExpression::ASLEEP:
      p.eyeOpenL   = 0.0f;
      p.eyeOpenR   = 0.0f;
      p.mouthCurve = 0.12f;
      p.mouthOpen  = 0.12f + 0.08f * std::sin(animSec * 1.8f);
      p.blush      = 0.25f;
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
      p.eyeOpenL   = 1.05f;
      p.eyeOpenR   = 1.05f;
      p.pupilScale = 0.7f;
      p.mouthCurve = -0.3f;
      p.mouthOpen  = 0.25f;
      break;
    case PetExpression::PANIC:
      p.eyeOpenL   = 1.22f;
      p.eyeOpenR   = 1.22f;
      p.pupilScale = 0.52f;
      p.browTiltL  = -0.8f;
      p.browTiltR  = -0.8f;
      p.mouthCurve = -0.7f;
      p.mouthOpen  = 0.85f;
      break;
    case PetExpression::ANGRY:
      p.eyeOpenL   = 0.85f;
      p.eyeOpenR   = 0.85f;
      p.browTiltL  = 1.0f;
      p.browTiltR  = 1.0f;
      p.pupilScale = 0.82f;
      p.mouthCurve = -0.85f;
      p.mouthOpen  = 0.22f;
      break;
    case PetExpression::SAD:
      p.eyeOpenL   = 0.86f;
      p.eyeOpenR   = 0.86f;
      p.eyeLookY   = 0.40f;
      p.browTiltL  = -0.95f;
      p.browTiltR  = -0.95f;
      p.pupilScale = 1.15f;
      p.mouthCurve = -0.75f;
      break;
    case PetExpression::HUNGRY:
      p.eyeOpenL   = 1.12f;
      p.eyeOpenR   = 1.12f;
      p.browTiltL  = -0.45f;
      p.browTiltR  = -0.45f;
      p.pupilScale = 1.28f;
      p.mouthCurve = -0.25f;
      p.mouthOpen  = 0.42f + 0.14f * std::sin(animSec * 5.0f);
      break;
    case PetExpression::CURIOUS:
      p.eyeOpenL   = 1.12f;
      p.eyeOpenR   = 0.84f;
      p.browTiltL  = -0.35f;
      p.browTiltR  = 0.25f;
      p.pupilScale = 1.12f;
      p.mouthCurve = 0.05f;
      p.mouthOpen  = 0.28f;
      break;
    case PetExpression::MUSIC_DANCE: {
      float beat = std::sin(animSec * 6.283f); // ~120 BPM
      p.eyeOpenL   = (beat > 0.2f) ? 0.95f : 0.20f;
      p.eyeOpenR   = (beat < -0.2f) ? 0.95f : 0.20f;
      p.eyeSquintL = 0.65f;
      p.eyeSquintR = 0.65f;
      p.mouthCurve = 0.92f;
      p.mouthOpen  = 0.35f + 0.25f * absF(beat);
      p.blush      = 0.55f;
      break;
    }
    case PetExpression::FOCUS:
      p.eyeOpenL   = 0.65f;
      p.eyeOpenR   = 0.65f;
      p.browTiltL  = 0.55f;
      p.browTiltR  = 0.55f;
      p.pupilScale = 0.92f;
      p.mouthCurve = 0.0f;
      break;
    case PetExpression::PROUD:
      p.eyeOpenL   = 0.15f;
      p.eyeOpenR   = 0.15f;
      p.eyeSquintL = 0.95f;
      p.eyeSquintR = 0.95f;
      p.mouthCurve = 0.92f;
      p.blush      = 0.55f;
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
      p.eyeOpenL   = 1.20f;
      p.eyeOpenR   = 1.20f;
      p.eyeLookY   = -0.25f;
      p.pupilScale = 1.12f;
      p.mouthCurve = 0.30f;
      p.mouthOpen  = 0.45f;
      break;
    default:
      break;
  }
  return p;
}

void PetFaceRenderer::update(uint32_t dtMs, PetExpression expr) {
  if (dtMs > 120) dtMs = 120; // Clamp frame spike for spring stability
  const float dtSec = static_cast<float>(dtMs) * 0.001f;
  animSec_ += dtSec;
  if (animSec_ > 10000.0f) {
    animSec_ -= 10000.0f;
  }

  // Detect expression change -> start cubic transition & gentle bounce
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

  // Target pose from current expression + gaze input
  FacePose tgt = targetPoseFor(expr, animSec_);
  if (expr != PetExpression::ASLEEP && expr != PetExpression::FOCUS) {
    tgt.eyeLookX = clampF(tgt.eyeLookX + gazeTargetX_, -1.0f, 1.0f);
    tgt.eyeLookY = clampF(tgt.eyeLookY + gazeTargetY_, -1.0f, 1.0f);
  }

  // Natural random blinking (only for open-eye expressions)
  const bool allowBlink = (expr != PetExpression::ASLEEP &&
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
          uint32_t base = (expr == PetExpression::SLEEPY) ? 1400UL : 2400UL;
          blinkCooldownMs_ = base + (nextRand() % 3200UL);
        }
      }
    } else {
      if (dtMs >= blinkCooldownMs_) {
        blinking_ = true;
        blinkTimerMs_ = 0;
        blinkDurationMs_ = (expr == PetExpression::SLEEPY) ? 240 : 145;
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
    // Cubic ease closed (0..0.45) then open (0.45..1.0)
    float closed = (u < 0.45f)
                       ? easeInOutCubic(u / 0.45f)
                       : (1.0f - easeInOutCubic((u - 0.45f) / 0.55f));
    blinkFactor = 1.0f - 0.96f * closed;
  }

  // Smooth cubic-shaped tweening of face pose parameters
  const float poseSpeed = 8.5f + 4.5f * easeOutCubic(exprBlendT_);
  const float gazeSpeed = 11.0f;
  pose_.eyeLookX   = approachCubic(pose_.eyeLookX,   tgt.eyeLookX,   gazeSpeed, dtSec);
  pose_.eyeLookY   = approachCubic(pose_.eyeLookY,   tgt.eyeLookY,   gazeSpeed, dtSec);
  pose_.eyeOpenL   = approachCubic(pose_.eyeOpenL,   tgt.eyeOpenL * blinkFactor, 18.0f, dtSec);
  pose_.eyeOpenR   = approachCubic(pose_.eyeOpenR,   tgt.eyeOpenR * blinkFactor, 18.0f, dtSec);
  pose_.eyeSquintL = approachCubic(pose_.eyeSquintL, tgt.eyeSquintL, poseSpeed, dtSec);
  pose_.eyeSquintR = approachCubic(pose_.eyeSquintR, tgt.eyeSquintR, poseSpeed, dtSec);
  pose_.browTiltL  = approachCubic(pose_.browTiltL,  tgt.browTiltL,  poseSpeed, dtSec);
  pose_.browTiltR  = approachCubic(pose_.browTiltR,  tgt.browTiltR,  poseSpeed, dtSec);
  pose_.pupilScale = approachCubic(pose_.pupilScale, tgt.pupilScale, poseSpeed, dtSec);
  pose_.mouthCurve = approachCubic(pose_.mouthCurve, tgt.mouthCurve, poseSpeed, dtSec);
  pose_.mouthOpen  = approachCubic(pose_.mouthOpen,  tgt.mouthOpen,  poseSpeed, dtSec);
  pose_.blush      = approachCubic(pose_.blush,      tgt.blush,      6.5f,      dtSec);

  // Spring physics for bounce & squash-and-stretch
  const float kSpring = 46.0f;
  const float kDamp   = 8.0f;
  bounceVel_    += (-kSpring * bounceOffset_ - kDamp * bounceVel_) * dtSec;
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
    spawnParticle(ParticleKind::ZZZ, 0.68f, 0.34f, 0.04f, -0.18f, 1700);
  } else if (expr == PetExpression::SLEEPY && ambientParticleMs_ >= 2200) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::ZZZ, 0.68f, 0.36f, 0.03f, -0.14f, 1500);
  } else if (expr == PetExpression::LOVE && ambientParticleMs_ >= 650) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::HEART, randRange(0.28f, 0.72f), 0.32f,
                  randRange(-0.04f, 0.04f), -0.20f, 1300);
  } else if (expr == PetExpression::MUSIC_DANCE && ambientParticleMs_ >= 520) {
    ambientParticleMs_ = 0;
    bool leftSide = (nextRand() & 1U) == 0;
    spawnParticle(ParticleKind::NOTE, leftSide ? 0.18f : 0.82f, 0.44f,
                  leftSide ? -0.05f : 0.05f, -0.22f, 1250);
  } else if ((expr == PetExpression::EXCITED || expr == PetExpression::PROUD) &&
             ambientParticleMs_ >= 700) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::STAR, randRange(0.15f, 0.85f), randRange(0.16f, 0.44f),
                  randRange(-0.03f, 0.03f), -0.10f, 950);
  } else if ((expr == PetExpression::PANIC || expr == PetExpression::SICK_LOW_BAT) &&
             ambientParticleMs_ >= 850) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::SWEAT, 0.74f, 0.32f, 0.03f, 0.24f, 850);
  } else if (expr == PetExpression::SAD && ambientParticleMs_ >= 1300) {
    ambientParticleMs_ = 0;
    bool leftEye = (nextRand() & 1U) == 0;
    spawnParticle(ParticleKind::TEAR, leftEye ? 0.37f : 0.63f, 0.56f, 0.0f, 0.25f, 900);
  } else if (expr == PetExpression::DIZZY && ambientParticleMs_ >= 600) {
    ambientParticleMs_ = 0;
    spawnParticle(ParticleKind::STAR, randRange(0.26f, 0.74f), 0.22f,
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
      // Gentle sinusoidal drift
      p.nx += std::sin(animSec_ * 4.0f + p.phase) * 0.06f * dtSec;
    } else if (p.kind == ParticleKind::SWEAT || p.kind == ParticleKind::TEAR || p.kind == ParticleKind::CRUMB) {
      // Gravity pull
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

  // Organic breathing + expression rhythm
  float breathFreq = (expr == PetExpression::ASLEEP) ? 1.5f
                     : (expr == PetExpression::EXCITED || expr == PetExpression::MUSIC_DANCE) ? 6.283f
                     : (expr == PetExpression::PANIC) ? 14.0f
                     : 2.3f;
  float breathAmp  = (expr == PetExpression::ASLEEP) ? 0.025f
                     : (expr == PetExpression::MUSIC_DANCE) ? 0.055f
                     : (expr == PetExpression::EXCITED) ? 0.045f
                     : 0.020f;
  float breathY    = std::sin(animSec_ * breathFreq) * breathAmp;

  float danceX     = (expr == PetExpression::MUSIC_DANCE)
                         ? std::sin(animSec_ * 3.1415f) * 0.06f
                         : 0.0f;
  float panicJitX  = (expr == PetExpression::PANIC)
                         ? std::sin(animSec_ * 42.0f) * 0.03f
                         : (expr == PetExpression::SICK_LOW_BAT)
                               ? std::sin(animSec_ * 26.0f) * 0.012f
                               : 0.0f;
  float wobbleX    = std::sin(wobblePhase_) * wobbleAmp_ * 0.075f;
  float wobbleY    = std::cos(wobblePhase_ * 0.5f) * wobbleAmp_ * 0.025f;

  // Subtle squash & stretch
  float sq = squash_ + ((expr == PetExpression::MUSIC_DANCE) ? (std::sin(animSec_ * 6.283f) * 0.045f) : 0.0f);
  int16_t faceW = sc(u, 1.06f * (1.0f - sq * 0.45f));
  int16_t faceH = sc(u, 0.72f * (1.0f + sq * 0.45f));

  int16_t cx = static_cast<int16_t>(W / 2) +
               sc(u, danceX + panicJitX + wobbleX + tiltParallaxX_ * 0.05f);
  int16_t cy = sc(H, 0.56f + vertShiftFrac_) +
               sc(u, breathY + bounceOffset_ * 0.25f + wobbleY + tiltParallaxY_ * 0.04f);

  // 1. Species body / ears silhouette
  drawSpeciesBody(r, species, hat, cx, cy, faceW, faceH, u);

  // 2. Hat perched on top of head
  int16_t headTopY = static_cast<int16_t>(cy - faceH / 2);
  drawHat(r, hat, cx, headTopY, faceW, faceH, u);

  // 3. Expressive eyes
  int16_t eyeY       = static_cast<int16_t>(cy - sc(u, 0.045f));
  int16_t eyeSpacing = sc(u, 0.245f);
  int16_t eyeW       = maxI16(4, sc(u, 0.21f));
  int16_t eyeH       = maxI16(5, sc(u, 0.25f));
  drawEyes(r, expr, cx, eyeY, eyeSpacing, eyeW, eyeH, u);

  // 4. Cheek blush
  if (pose_.blush > 0.08f) {
    int16_t cheekY = static_cast<int16_t>(cy + sc(u, 0.125f));
    int16_t cheekSpacing = static_cast<int16_t>(eyeSpacing + sc(u, 0.135f));
    drawBlush(r, cx, cheekY, cheekSpacing, u, pose_.blush);
  }

  // 5. Expressive mouth
  int16_t mouthY = static_cast<int16_t>(cy + sc(u, 0.175f));
  drawMouth(r, expr, cx, mouthY, u);

  // 6. Special expression accents (?, !, anger vein, low-bat icon, hungry bubble)
  drawExpressionAccents(r, expr, cx, cy, faceW, faceH, u);

  // 7. Particles & animated butterfly on top
  drawParticles(r, u);
  drawButterfly(r, u);
}

void PetFaceRenderer::drawSpeciesBody(IRenderer& r, PetSpecies species, PetHat hat,
                                      int16_t cx, int16_t cy, int16_t faceW, int16_t faceH,
                                      int16_t u) const {
  int16_t left   = static_cast<int16_t>(cx - faceW / 2);
  int16_t top    = static_cast<int16_t>(cy - faceH / 2);
  int16_t right  = static_cast<int16_t>(left + faceW - 1);
  int16_t bottom = static_cast<int16_t>(top + faceH - 1);
  int16_t rad    = maxI16(4, sc(u, 0.19f));

  switch (species) {
    case PetSpecies::MOCHI_BOT: {
      // Cozy desk-robot visor head + side ear nubs + spring antenna
      r.drawRoundRect(left, top, faceW, faceH, rad, Color::ON);
      int16_t nubW = maxI16(2, sc(u, 0.055f));
      int16_t nubH = maxI16(6, sc(u, 0.22f));
      int16_t nubY = static_cast<int16_t>(cy - nubH / 2);
      if (hat != PetHat::HEADPHONES) {
        r.fillRoundRect(static_cast<int16_t>(left - nubW), nubY, nubW, nubH, 1, Color::ON);
        r.fillRoundRect(static_cast<int16_t>(right + 1), nubY, nubW, nubH, 1, Color::ON);
      }
      if (hat == PetHat::NONE || hat == PetHat::HALO) {
        int16_t sway = sc(u, std::sin(animSec_ * 3.2f) * 0.03f + tiltParallaxX_ * 0.04f);
        int16_t antH = maxI16(5, sc(u, 0.13f));
        int16_t tipX = static_cast<int16_t>(cx + sway);
        int16_t tipY = static_cast<int16_t>(top - antH);
        r.drawLine(cx, top, tipX, tipY, Color::ON);
        r.fillCircle(tipX, tipY, maxI16(1, sc(u, 0.035f)), Color::ON);
      }
      break;
    }

    case PetSpecies::CAT: {
      // Soft rounded head + pointed cat ears + cute cheek whiskers
      r.drawRoundRect(left, top, faceW, faceH, maxI16(6, sc(u, 0.25f)), Color::ON);
      int16_t earW = maxI16(6, sc(u, 0.20f));
      int16_t earH = maxI16(6, sc(u, 0.18f));
      int16_t earOff = sc(u, 0.22f);
      // Left ear
      int16_t lx0 = static_cast<int16_t>(cx - earOff - earW / 2);
      int16_t lx1 = static_cast<int16_t>(cx - earOff + earW / 2);
      int16_t ltipX = static_cast<int16_t>(cx - earOff - sc(u, 0.04f));
      int16_t tipY = static_cast<int16_t>(top - earH);
      r.fillTriangle(lx0, static_cast<int16_t>(top + 3), lx1, static_cast<int16_t>(top + 1),
                     ltipX, tipY, Color::ON);
      r.fillTriangle(static_cast<int16_t>(lx0 + 2), static_cast<int16_t>(top + 2),
                     static_cast<int16_t>(lx1 - 2), static_cast<int16_t>(top + 1),
                     ltipX, static_cast<int16_t>(tipY + 3), Color::OFF);
      // Right ear
      int16_t rx0 = static_cast<int16_t>(cx + earOff - earW / 2);
      int16_t rx1 = static_cast<int16_t>(cx + earOff + earW / 2);
      int16_t rtipX = static_cast<int16_t>(cx + earOff + sc(u, 0.04f));
      r.fillTriangle(rx0, static_cast<int16_t>(top + 1), rx1, static_cast<int16_t>(top + 3),
                     rtipX, tipY, Color::ON);
      r.fillTriangle(static_cast<int16_t>(rx0 + 2), static_cast<int16_t>(top + 1),
                     static_cast<int16_t>(rx1 - 2), static_cast<int16_t>(top + 2),
                     rtipX, static_cast<int16_t>(tipY + 3), Color::OFF);
      // Whiskers
      int16_t wLen = maxI16(4, sc(u, 0.11f));
      int16_t wy1 = static_cast<int16_t>(cy + sc(u, 0.06f));
      int16_t wy2 = static_cast<int16_t>(cy + sc(u, 0.14f));
      r.drawLine(static_cast<int16_t>(left - 1), wy1, static_cast<int16_t>(left - wLen),
                 static_cast<int16_t>(wy1 - 1), Color::ON);
      r.drawLine(static_cast<int16_t>(left - 1), wy2, static_cast<int16_t>(left - wLen),
                 static_cast<int16_t>(wy2 + 1), Color::ON);
      r.drawLine(static_cast<int16_t>(right + 1), wy1, static_cast<int16_t>(right + wLen),
                 static_cast<int16_t>(wy1 - 1), Color::ON);
      r.drawLine(static_cast<int16_t>(right + 1), wy2, static_cast<int16_t>(right + wLen),
                 static_cast<int16_t>(wy2 + 1), Color::ON);
      break;
    }

    case PetSpecies::FOX: {
      // Sleek head + large angular fox ears + fluffy cheek tufts
      r.drawRoundRect(left, top, faceW, faceH, maxI16(5, sc(u, 0.22f)), Color::ON);
      int16_t earW = maxI16(7, sc(u, 0.24f));
      int16_t earH = maxI16(8, sc(u, 0.22f));
      int16_t earOff = sc(u, 0.24f);
      int16_t tipY = static_cast<int16_t>(top - earH);
      // Left tall fox ear
      r.drawTriangle(static_cast<int16_t>(cx - earOff - earW / 2), static_cast<int16_t>(top + 4),
                     static_cast<int16_t>(cx - earOff + earW / 2), top,
                     static_cast<int16_t>(cx - earOff - sc(u, 0.08f)), tipY, Color::ON);
      r.drawLine(static_cast<int16_t>(cx - earOff - sc(u, 0.04f)), static_cast<int16_t>(top + 1),
                 static_cast<int16_t>(cx - earOff - sc(u, 0.07f)), static_cast<int16_t>(tipY + 4), Color::ON);
      // Right tall fox ear
      r.drawTriangle(static_cast<int16_t>(cx + earOff - earW / 2), top,
                     static_cast<int16_t>(cx + earOff + earW / 2), static_cast<int16_t>(top + 4),
                     static_cast<int16_t>(cx + earOff + sc(u, 0.08f)), tipY, Color::ON);
      r.drawLine(static_cast<int16_t>(cx + earOff + sc(u, 0.04f)), static_cast<int16_t>(top + 1),
                 static_cast<int16_t>(cx + earOff + sc(u, 0.07f)), static_cast<int16_t>(tipY + 4), Color::ON);
      // Fluffy cheek tufts
      int16_t tuftW = maxI16(3, sc(u, 0.08f));
      int16_t ty = static_cast<int16_t>(cy + sc(u, 0.10f));
      r.drawTriangle(left, static_cast<int16_t>(ty - 3), left, static_cast<int16_t>(ty + 4),
                     static_cast<int16_t>(left - tuftW), static_cast<int16_t>(ty + 1), Color::ON);
      r.drawTriangle(right, static_cast<int16_t>(ty - 3), right, static_cast<int16_t>(ty + 4),
                     static_cast<int16_t>(right + tuftW), static_cast<int16_t>(ty + 1), Color::ON);
      break;
    }

    case PetSpecies::GHOST: {
      // Floating rounded ghost dome + animated wavy bottom hem + cute stub arms
      int16_t domeH = static_cast<int16_t>(faceH - sc(u, 0.06f));
      r.drawRoundRect(left, top, faceW, domeH, maxI16(8, sc(u, 0.32f)), Color::ON);
      // Erase straight bottom line to replace with waving ghost scallops
      r.fillRect(static_cast<int16_t>(left + 1), static_cast<int16_t>(top + domeH - sc(u, 0.14f)),
                 static_cast<int16_t>(faceW - 2), sc(u, 0.16f), Color::OFF);
      r.drawLine(left, static_cast<int16_t>(top + domeH / 2), left, static_cast<int16_t>(bottom - 2), Color::ON);
      r.drawLine(right, static_cast<int16_t>(top + domeH / 2), right, static_cast<int16_t>(bottom - 2), Color::ON);

      int16_t waveAmp = maxI16(2, sc(u, 0.045f));
      int16_t prevX = left;
      int16_t prevY = static_cast<int16_t>(bottom - 2);
      for (int16_t x = static_cast<int16_t>(left + 2); x <= right; x = static_cast<int16_t>(x + 2)) {
        float frac = static_cast<float>(x - left) / static_cast<float>(faceW);
        float wv = std::sin(frac * 3.0f * TWO_PI_F + animSec_ * 4.2f);
        int16_t y = static_cast<int16_t>(bottom - waveAmp + static_cast<int16_t>(wv * waveAmp));
        r.drawLine(prevX, prevY, x, y, Color::ON);
        prevX = x;
        prevY = y;
      }
      // Cute floating stub arms
      int16_t armBob = sc(u, std::sin(animSec_ * 3.6f) * 0.025f);
      int16_t armY = static_cast<int16_t>(cy + sc(u, 0.08f) + armBob);
      int16_t armR = maxI16(2, sc(u, 0.05f));
      r.drawCircle(static_cast<int16_t>(left - armR), armY, armR, Color::ON);
      r.drawCircle(static_cast<int16_t>(right + armR), static_cast<int16_t>(armY - armBob * 2), armR, Color::ON);
      break;
    }

    case PetSpecies::BUNNY: {
      // Soft round face + two tall adorable bunny ears (right ear playfully floppy)
      r.drawRoundRect(left, top, faceW, faceH, maxI16(7, sc(u, 0.28f)), Color::ON);
      int16_t earW = maxI16(5, sc(u, 0.13f));
      int16_t earH = maxI16(9, sc(u, 0.23f));
      int16_t sway = sc(u, std::sin(animSec_ * 2.8f) * 0.02f + tiltParallaxX_ * 0.03f);
      // Left upright bunny ear
      int16_t lx = static_cast<int16_t>(cx - sc(u, 0.20f) - earW / 2 + sway);
      int16_t ly = static_cast<int16_t>(top - earH + 3);
      r.fillRoundRect(lx, ly, earW, earH, maxI16(2, earW / 2), Color::ON);
      if (earW >= 5) {
        r.fillRoundRect(static_cast<int16_t>(lx + 2), static_cast<int16_t>(ly + 3),
                        static_cast<int16_t>(earW - 4), static_cast<int16_t>(earH - 5), 1, Color::OFF);
      }
      // Right slightly tilted/bent bunny ear
      int16_t rx = static_cast<int16_t>(cx + sc(u, 0.18f) - earW / 2 + sway);
      int16_t ry = static_cast<int16_t>(top - earH + 5);
      r.fillRoundRect(rx, ry, earW, static_cast<int16_t>(earH - 2), maxI16(2, earW / 2), Color::ON);
      r.fillRoundRect(static_cast<int16_t>(rx + earW - 2), static_cast<int16_t>(ry + 1),
                      maxI16(4, sc(u, 0.10f)), maxI16(3, sc(u, 0.075f)), 2, Color::ON);
      if (earW >= 5) {
        r.fillRoundRect(static_cast<int16_t>(rx + 2), static_cast<int16_t>(ry + 3),
                        static_cast<int16_t>(earW - 4), static_cast<int16_t>(earH - 7), 1, Color::OFF);
      }
      break;
    }

    default:
      r.drawRoundRect(left, top, faceW, faceH, rad, Color::ON);
      break;
  }
}

void PetFaceRenderer::drawHat(IRenderer& r, PetHat hat,
                              int16_t cx, int16_t headTopY,
                              int16_t faceW, int16_t faceH, int16_t u) const {
  if (hat == PetHat::NONE) return;

  switch (hat) {
    case PetHat::CROWN: {
      int16_t cw = maxI16(12, sc(u, 0.38f));
      int16_t ch = maxI16(6, sc(u, 0.16f));
      int16_t base = static_cast<int16_t>(headTopY + 1);
      int16_t lx = static_cast<int16_t>(cx - cw / 2);
      int16_t rx = static_cast<int16_t>(cx + cw / 2);
      // Clear small band so crown silhouette pops cleanly over head outline
      r.fillRect(static_cast<int16_t>(lx + 1), static_cast<int16_t>(base - ch + 2),
                 static_cast<int16_t>(cw - 2), ch, Color::OFF);
      // Base band + 3 royal peaks
      r.fillRect(lx, static_cast<int16_t>(base - 3), cw, 4, Color::ON);
      r.fillTriangle(lx, static_cast<int16_t>(base - 2),
                     static_cast<int16_t>(lx + cw / 3), static_cast<int16_t>(base - 2),
                     static_cast<int16_t>(lx + 1), static_cast<int16_t>(base - ch + 2), Color::ON);
      r.fillTriangle(static_cast<int16_t>(cx - cw / 5), static_cast<int16_t>(base - 2),
                     static_cast<int16_t>(cx + cw / 5), static_cast<int16_t>(base - 2),
                     cx, static_cast<int16_t>(base - ch), Color::ON);
      r.fillTriangle(static_cast<int16_t>(rx - cw / 3), static_cast<int16_t>(base - 2),
                     rx, static_cast<int16_t>(base - 2),
                     static_cast<int16_t>(rx - 1), static_cast<int16_t>(base - ch + 2), Color::ON);
      // Jewel cutout dot in center band
      r.drawPixel(cx, static_cast<int16_t>(base - 1), Color::OFF);
      break;
    }

    case PetHat::BEANIE: {
      int16_t bw = maxI16(16, sc(u, 0.56f));
      int16_t bh = maxI16(7, sc(u, 0.17f));
      int16_t bx = static_cast<int16_t>(cx - bw / 2);
      int16_t by = static_cast<int16_t>(headTopY - bh + 3);
      r.fillRoundRect(bx, by, bw, bh, maxI16(3, bh / 2), Color::ON);
      // Ribbed brim strip
      int16_t brimY = static_cast<int16_t>(headTopY - 1);
      r.fillRoundRect(static_cast<int16_t>(bx - 1), brimY, static_cast<int16_t>(bw + 2), 4, 1, Color::ON);
      for (int16_t x = static_cast<int16_t>(bx + 2); x < static_cast<int16_t>(bx + bw - 1); x = static_cast<int16_t>(x + 4)) {
        r.drawLine(x, brimY, x, static_cast<int16_t>(brimY + 2), Color::OFF);
      }
      // Cute pom-pom on top
      int16_t pomR = maxI16(2, sc(u, 0.048f));
      r.fillCircle(cx, static_cast<int16_t>(by - pomR + 1), pomR, Color::ON);
      break;
    }

    case PetHat::WIZARD: {
      int16_t brimW = maxI16(18, sc(u, 0.64f));
      int16_t coneW = maxI16(12, sc(u, 0.36f));
      int16_t coneH = maxI16(9, sc(u, 0.22f));
      int16_t baseY = static_cast<int16_t>(headTopY + 1);
      // Clear inner overlap
      r.fillRect(static_cast<int16_t>(cx - coneW / 2), static_cast<int16_t>(baseY - coneH + 3),
                 coneW, coneH, Color::OFF);
      // Curved brim
      r.fillRoundRect(static_cast<int16_t>(cx - brimW / 2), static_cast<int16_t>(baseY - 2),
                      brimW, 3, 1, Color::ON);
      // Tilted pointed cone
      int16_t tipX = static_cast<int16_t>(cx + sc(u, 0.09f));
      int16_t tipY = static_cast<int16_t>(baseY - coneH);
      r.fillTriangle(static_cast<int16_t>(cx - coneW / 2), static_cast<int16_t>(baseY - 2),
                     static_cast<int16_t>(cx + coneW / 2), static_cast<int16_t>(baseY - 2),
                     tipX, tipY, Color::ON);
      // Tiny wizard star cutout on cone
      r.drawPixel(cx, static_cast<int16_t>(baseY - coneH / 2), Color::OFF);
      r.drawPixel(static_cast<int16_t>(cx - 1), static_cast<int16_t>(baseY - coneH / 2), Color::OFF);
      r.drawPixel(static_cast<int16_t>(cx + 1), static_cast<int16_t>(baseY - coneH / 2), Color::OFF);
      r.drawPixel(cx, static_cast<int16_t>(baseY - coneH / 2 - 1), Color::OFF);
      r.drawPixel(cx, static_cast<int16_t>(baseY - coneH / 2 + 1), Color::OFF);
      break;
    }

    case PetHat::HEADPHONES: {
      int16_t halfW = static_cast<int16_t>(faceW / 2);
      int16_t bandY = static_cast<int16_t>(headTopY - maxI16(3, sc(u, 0.08f)));
      int16_t cupW  = maxI16(4, sc(u, 0.10f));
      int16_t cupH  = maxI16(10, sc(u, 0.28f));
      int16_t cupY  = static_cast<int16_t>(headTopY + faceH / 2 - cupH / 2);
      // Over-head headband arch
      r.drawLine(static_cast<int16_t>(cx - halfW - 1), cupY,
                 static_cast<int16_t>(cx - halfW + sc(u, 0.10f)), bandY, Color::ON);
      r.drawLine(static_cast<int16_t>(cx - halfW + sc(u, 0.10f)), bandY,
                 static_cast<int16_t>(cx + halfW - sc(u, 0.10f)), bandY, Color::ON);
      r.drawLine(static_cast<int16_t>(cx - halfW + sc(u, 0.10f)), static_cast<int16_t>(bandY + 1),
                 static_cast<int16_t>(cx + halfW - sc(u, 0.10f)), static_cast<int16_t>(bandY + 1), Color::ON);
      r.drawLine(static_cast<int16_t>(cx + halfW - sc(u, 0.10f)), bandY,
                 static_cast<int16_t>(cx + halfW + 1), cupY, Color::ON);
      // Chunky left & right earcups
      r.fillRoundRect(static_cast<int16_t>(cx - halfW - cupW), cupY, cupW + 1, cupH, 2, Color::ON);
      r.fillRoundRect(static_cast<int16_t>(cx + halfW), cupY, cupW + 1, cupH, 2, Color::ON);
      // Inner acoustic detail line
      r.drawLine(static_cast<int16_t>(cx - halfW - cupW + 2), static_cast<int16_t>(cupY + 3),
                 static_cast<int16_t>(cx - halfW - cupW + 2), static_cast<int16_t>(cupY + cupH - 4), Color::OFF);
      r.drawLine(static_cast<int16_t>(cx + halfW + cupW - 2), static_cast<int16_t>(cupY + 3),
                 static_cast<int16_t>(cx + halfW + cupW - 2), static_cast<int16_t>(cupY + cupH - 4), Color::OFF);
      break;
    }

    case PetHat::HALO: {
      int16_t bob = sc(u, std::sin(animSec_ * 3.0f) * 0.025f);
      int16_t hy  = static_cast<int16_t>(headTopY - maxI16(4, sc(u, 0.11f)) + bob);
      int16_t hw  = maxI16(14, sc(u, 0.42f));
      int16_t hh  = maxI16(4, sc(u, 0.09f));
      r.drawRoundRect(static_cast<int16_t>(cx - hw / 2), static_cast<int16_t>(hy - hh / 2),
                      hw, hh, maxI16(2, hh / 2), Color::ON);
      break;
    }

    default:
      break;
  }
}

void PetFaceRenderer::drawHeartShape(IRenderer& r, int16_t cx, int16_t cy,
                                     int16_t radius, Color c) const {
  if (radius < 2) radius = 2;
  int16_t lobeR = maxI16(1, static_cast<int16_t>((radius * 55) / 100));
  int16_t lobeOff = maxI16(1, static_cast<int16_t>((radius * 46) / 100));
  int16_t topY = static_cast<int16_t>(cy - radius / 4);
  r.fillCircle(static_cast<int16_t>(cx - lobeOff), topY, lobeR, c);
  r.fillCircle(static_cast<int16_t>(cx + lobeOff), topY, lobeR, c);
  r.fillTriangle(static_cast<int16_t>(cx - radius), static_cast<int16_t>(topY + lobeR / 3),
                 static_cast<int16_t>(cx + radius), static_cast<int16_t>(topY + lobeR / 3),
                 cx, static_cast<int16_t>(cy + radius), c);
}

void PetFaceRenderer::drawSpiralEye(IRenderer& r, int16_t cx, int16_t cy,
                                    int16_t maxR, float spinOffset) const {
  if (maxR < 3) maxR = 3;
  int16_t prevX = cx;
  int16_t prevY = cy;
  const int steps = 26;
  const float turns = 2.3f * TWO_PI_F;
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

void PetFaceRenderer::drawArcEye(IRenderer& r, int16_t cx, int16_t cy,
                                 int16_t rx, int16_t ry, bool upward, int16_t thickness) const {
  if (rx < 2) rx = 2;
  if (ry < 1) ry = 1;
  const int steps = 10;
  for (int16_t th = 0; th < thickness; ++th) {
    int16_t prevX = static_cast<int16_t>(cx - rx);
    int16_t prevY = static_cast<int16_t>(cy + (upward ? ry / 2 : -ry / 2) + th);
    for (int i = 1; i <= steps; ++i) {
      float t = static_cast<float>(i) / static_cast<float>(steps); // 0..1
      float xNorm = -1.0f + 2.0f * t;                               // -1..+1
      float arch = 1.0f - xNorm * xNorm;                            // 0..1..0 parabola
      int16_t x = static_cast<int16_t>(cx + static_cast<int16_t>(xNorm * rx));
      int16_t y = static_cast<int16_t>(cy + (upward ? (ry / 2 - static_cast<int16_t>(arch * ry))
                                                    : (-ry / 2 + static_cast<int16_t>(arch * ry))) + th);
      r.drawLine(prevX, prevY, x, y, Color::ON);
      prevX = x;
      prevY = y;
    }
  }
}

void PetFaceRenderer::drawSingleGlossyEye(IRenderer& r, int16_t ex, int16_t ey,
                                          int16_t eyeW, int16_t eyeH, float openness,
                                          float squint, float browTilt, bool isLeft,
                                          bool starHighlight, bool tinyPupil, bool watery) const {
  int16_t curH = maxI16(2, static_cast<int16_t>(static_cast<float>(eyeH) * clampF(openness, 0.08f, 1.25f)));
  int16_t curW = eyeW;
  int16_t left = static_cast<int16_t>(ex - curW / 2);
  int16_t top  = static_cast<int16_t>(ey - curH / 2);
  int16_t rad  = minI16(static_cast<int16_t>(curW / 2), static_cast<int16_t>(curH / 2));

  // If almost shut, draw a clean rounded horizontal blink bar
  if (curH <= 3) {
    r.fillRoundRect(left, static_cast<int16_t>(ey - 1), curW, 2, 1, Color::ON);
    return;
  }

  // Main bright glossy sclera/eye shape
  r.fillRoundRect(left, top, curW, curH, rad, Color::ON);

  // Dark pupil shifted smoothly with gaze
  int16_t maxOffX = maxI16(1, static_cast<int16_t>(curW / 5));
  int16_t maxOffY = maxI16(1, static_cast<int16_t>(curH / 5));
  int16_t px = static_cast<int16_t>(ex + static_cast<int16_t>(pose_.eyeLookX * maxOffX));
  int16_t py = static_cast<int16_t>(ey + static_cast<int16_t>(pose_.eyeLookY * maxOffY));

  float pScale = tinyPupil ? 0.50f : pose_.pupilScale;
  int16_t pupilR = maxI16(1, static_cast<int16_t>(static_cast<float>(minI16(curW, curH)) * 0.27f * pScale));
  if (pupilR > curW / 2 - 2) pupilR = maxI16(1, static_cast<int16_t>(curW / 2 - 2));
  if (pupilR > curH / 2 - 2) pupilR = maxI16(1, static_cast<int16_t>(curH / 2 - 2));
  r.fillCircle(px, py, pupilR, Color::OFF);

  // Sparkling specular catchlight inside pupil
  if (starHighlight && pupilR >= 2) {
    // 4-point twinkle star inside eye!
    int16_t sr = maxI16(2, static_cast<int16_t>(pupilR - 1));
    r.drawLine(static_cast<int16_t>(px - sr), py, static_cast<int16_t>(px + sr), py, Color::ON);
    r.drawLine(px, static_cast<int16_t>(py - sr), px, static_cast<int16_t>(py + sr), Color::ON);
  } else if (pupilR >= 2) {
    int16_t spX = static_cast<int16_t>(px - maxI16(1, pupilR / 2));
    int16_t spY = static_cast<int16_t>(py - maxI16(1, pupilR / 2));
    r.fillRect(spX, spY, 2, 2, Color::ON);
    if (watery) {
      // Shimmering tear highlight near lower eye rim
      r.drawLine(static_cast<int16_t>(ex - curW / 4), static_cast<int16_t>(top + curH - 2),
                 static_cast<int16_t>(ex + curW / 4), static_cast<int16_t>(top + curH - 2), Color::OFF);
      r.drawPixel(static_cast<int16_t>(ex - curW / 4 + 1), static_cast<int16_t>(top + curH - 2), Color::ON);
    }
  } else {
    r.drawPixel(px, static_cast<int16_t>(py - 1), Color::ON);
  }

  // Lower-eyelid smile squint mask
  if (squint > 0.15f) {
    int16_t cutH = static_cast<int16_t>(static_cast<float>(curH) * 0.45f * squint);
    r.fillCircle(ex, static_cast<int16_t>(top + curH + curW / 2 - cutH),
                 static_cast<int16_t>(curW / 2 + 2), Color::OFF);
  }

  // Brow slant slicing across top of eye (angry V or sad /)
  if (absF(browTilt) > 0.15f) {
    int16_t slope = static_cast<int16_t>(browTilt * static_cast<float>(curH) * 0.36f);
    // For left eye: positive browTilt (angry) lowers inner-right side; negative (sad) lowers outer-left side
    int16_t yOuter = static_cast<int16_t>(top - 2 + ((slope < 0) ? -slope : 0));
    int16_t yInner = static_cast<int16_t>(top - 2 + ((slope > 0) ? slope : 0));
    int16_t x0 = static_cast<int16_t>(left - 1);
    int16_t x1 = static_cast<int16_t>(left + curW + 1);
    int16_t yL = isLeft ? yOuter : yInner;
    int16_t yR = isLeft ? yInner : yOuter;
    // Mask triangle above brow line
    r.fillTriangle(x0, static_cast<int16_t>(top - 4), x1, static_cast<int16_t>(top - 4), x0, yL, Color::OFF);
    r.fillTriangle(x1, static_cast<int16_t>(top - 4), x1, yR, x0, yL, Color::OFF);
    // Crisp expressive brow line
    r.drawLine(x0, static_cast<int16_t>(yL + 1), x1, static_cast<int16_t>(yR + 1), Color::ON);
  }
}

void PetFaceRenderer::drawEyes(IRenderer& r, PetExpression expr,
                               int16_t cx, int16_t eyeY, int16_t eyeSpacing,
                               int16_t eyeW, int16_t eyeH, int16_t u) const {
  int16_t lx = static_cast<int16_t>(cx - eyeSpacing);
  int16_t rx = static_cast<int16_t>(cx + eyeSpacing);
  int16_t thick = maxI16(2, sc(u, 0.032f));

  switch (expr) {
    case PetExpression::HAPPY:
    case PetExpression::PROUD: {
      // Joyful glowing upward arcs (^ ^)
      drawArcEye(r, lx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
      drawArcEye(r, rx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
      break;
    }

    case PetExpression::LOVE: {
      // Pulsing glowing heart-shaped eyes!
      float pulse = 1.0f + 0.12f * std::sin(animSec_ * 7.5f);
      int16_t hr = maxI16(4, static_cast<int16_t>(static_cast<float>(eyeW) * 0.48f * pulse));
      drawHeartShape(r, lx, eyeY, hr, Color::ON);
      drawHeartShape(r, rx, eyeY, hr, Color::ON);
      // Tiny inner shine dot on each heart lobe
      r.drawPixel(static_cast<int16_t>(lx - hr / 3), static_cast<int16_t>(eyeY - hr / 3), Color::OFF);
      r.drawPixel(static_cast<int16_t>(rx - hr / 3), static_cast<int16_t>(eyeY - hr / 3), Color::OFF);
      break;
    }

    case PetExpression::ASLEEP: {
      // Peaceful closed downward-curved sleeping arcs (u u)
      drawArcEye(r, lx, static_cast<int16_t>(eyeY + 1), static_cast<int16_t>(eyeW / 2),
                 static_cast<int16_t>(eyeH / 4), false, maxI16(1, static_cast<int16_t>(thick - 1)));
      drawArcEye(r, rx, static_cast<int16_t>(eyeY + 1), static_cast<int16_t>(eyeW / 2),
                 static_cast<int16_t>(eyeH / 4), false, maxI16(1, static_cast<int16_t>(thick - 1)));
      break;
    }

    case PetExpression::YAWN: {
      // Squeezed shut > < eyes!
      int16_t s = maxI16(3, static_cast<int16_t>(eyeW / 3));
      // Left eye: '>'
      r.drawLine(static_cast<int16_t>(lx - s), static_cast<int16_t>(eyeY - s), static_cast<int16_t>(lx + s), eyeY, Color::ON);
      r.drawLine(static_cast<int16_t>(lx + s), eyeY, static_cast<int16_t>(lx - s), static_cast<int16_t>(eyeY + s), Color::ON);
      // Right eye: '<'
      r.drawLine(static_cast<int16_t>(rx + s), static_cast<int16_t>(eyeY - s), static_cast<int16_t>(rx - s), eyeY, Color::ON);
      r.drawLine(static_cast<int16_t>(rx - s), eyeY, static_cast<int16_t>(rx + s), static_cast<int16_t>(eyeY + s), Color::ON);
      break;
    }

    case PetExpression::DIZZY: {
      // Counter-rotating spiral eyes!
      int16_t maxR = maxI16(4, static_cast<int16_t>(minI16(eyeW, eyeH) / 2));
      drawSpiralEye(r, lx, eyeY, maxR, animSec_ * 8.0f);
      drawSpiralEye(r, rx, eyeY, maxR, -animSec_ * 8.0f);
      break;
    }

    case PetExpression::SICK_LOW_BAT: {
      // Weary X-eyes
      int16_t s = maxI16(3, static_cast<int16_t>(eyeW / 3));
      for (int16_t d = 0; d < 2; ++d) {
        r.drawLine(static_cast<int16_t>(lx - s + d), static_cast<int16_t>(eyeY - s),
                   static_cast<int16_t>(lx + s + d), static_cast<int16_t>(eyeY + s), Color::ON);
        r.drawLine(static_cast<int16_t>(lx + s + d), static_cast<int16_t>(eyeY - s),
                   static_cast<int16_t>(lx - s + d), static_cast<int16_t>(eyeY + s), Color::ON);
        r.drawLine(static_cast<int16_t>(rx - s + d), static_cast<int16_t>(eyeY - s),
                   static_cast<int16_t>(rx + s + d), static_cast<int16_t>(eyeY + s), Color::ON);
        r.drawLine(static_cast<int16_t>(rx + s + d), static_cast<int16_t>(eyeY - s),
                   static_cast<int16_t>(rx - s + d), static_cast<int16_t>(eyeY + s), Color::ON);
      }
      break;
    }

    case PetExpression::WINK: {
      // Left eye open & sparkling, right eye playfully curved closed
      drawSingleGlossyEye(r, lx, eyeY, eyeW, eyeH, pose_.eyeOpenL, 0.0f, 0.0f,
                          true, true, false, false);
      drawArcEye(r, rx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
      break;
    }

    case PetExpression::MUSIC_DANCE: {
      // Rhythmic alternating happy bounce wink
      float beat = std::sin(animSec_ * 6.283f);
      if (beat > 0.25f) {
        drawSingleGlossyEye(r, lx, eyeY, eyeW, eyeH, 0.95f, 0.25f, 0.0f, true, true, false, false);
        drawArcEye(r, rx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
      } else if (beat < -0.25f) {
        drawArcEye(r, lx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
        drawSingleGlossyEye(r, rx, eyeY, eyeW, eyeH, 0.95f, 0.25f, 0.0f, false, true, false, false);
      } else {
        drawArcEye(r, lx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
        drawArcEye(r, rx, eyeY, static_cast<int16_t>(eyeW / 2), static_cast<int16_t>(eyeH / 3), true, thick);
      }
      break;
    }

    default: {
      bool starShine = (expr == PetExpression::EXCITED || expr == PetExpression::NOTIFICATION_ALERT);
      bool tinyPupil = (expr == PetExpression::PANIC);
      bool watery    = (expr == PetExpression::SAD || expr == PetExpression::HUNGRY);
      drawSingleGlossyEye(r, lx, eyeY, eyeW, eyeH, pose_.eyeOpenL, pose_.eyeSquintL,
                          pose_.browTiltL, true, starShine, tinyPupil, watery);
      drawSingleGlossyEye(r, rx, eyeY, eyeW, eyeH, pose_.eyeOpenR, pose_.eyeSquintR,
                          pose_.browTiltR, false, starShine, tinyPupil, watery);
      break;
    }
  }
}

void PetFaceRenderer::drawBlush(IRenderer& r, int16_t cx, int16_t cheekY,
                                int16_t cheekSpacing, int16_t u, float intensity) const {
  int16_t len = maxI16(2, sc(u, 0.048f));
  int16_t gap = maxI16(2, sc(u, 0.042f));
  uint8_t strokes = (intensity > 0.65f) ? 3 : 2;
  for (int side = -1; side <= 1; side += 2) {
    int16_t bx = static_cast<int16_t>(cx + side * cheekSpacing);
    int16_t startX = static_cast<int16_t>(bx - ((strokes - 1) * gap) / 2);
    for (uint8_t i = 0; i < strokes; ++i) {
      int16_t sx = static_cast<int16_t>(startX + i * gap);
      r.drawLine(sx, static_cast<int16_t>(cheekY + len / 2),
                 static_cast<int16_t>(sx + len / 2), static_cast<int16_t>(cheekY - len / 2),
                 Color::ON);
    }
  }
}

void PetFaceRenderer::drawMouth(IRenderer& r, PetExpression expr,
                                int16_t cx, int16_t mouthY, int16_t u) const {
  int16_t mw = maxI16(6, sc(u, 0.19f));

  if (expr == PetExpression::YAWN || expr == PetExpression::PANIC) {
    // Tall expressive open O mouth
    int16_t rx = maxI16(3, sc(u, 0.08f * (0.6f + 0.5f * pose_.mouthOpen)));
    int16_t ry = maxI16(4, sc(u, 0.11f * (0.5f + 0.7f * pose_.mouthOpen)));
    r.drawRoundRect(static_cast<int16_t>(cx - rx), static_cast<int16_t>(mouthY - ry / 2),
                    static_cast<int16_t>(rx * 2), static_cast<int16_t>(ry + 2), rx, Color::ON);
    return;
  }

  if (expr == PetExpression::DIZZY || expr == PetExpression::SICK_LOW_BAT) {
    // Wobbly wavy '~' mouth
    int16_t prevX = static_cast<int16_t>(cx - mw / 2);
    int16_t prevY = mouthY;
    for (int16_t i = 1; i <= 8; ++i) {
      float t = static_cast<float>(i) / 8.0f;
      int16_t x = static_cast<int16_t>(cx - mw / 2 + static_cast<int16_t>(t * mw));
      int16_t y = static_cast<int16_t>(mouthY + static_cast<int16_t>(std::sin(t * TWO_PI_F * 1.5f + animSec_ * 5.0f) * 2.0f));
      r.drawLine(prevX, prevY, x, y, Color::ON);
      prevX = x;
      prevY = y;
    }
    return;
  }

  if (expr == PetExpression::NEUTRAL || expr == PetExpression::LOVE ||
      expr == PetExpression::PROUD || expr == PetExpression::BLUSH) {
    // Signature cute cat/Mochi ":3" double-w smile
    int16_t hw = maxI16(3, static_cast<int16_t>(mw / 2));
    int16_t dip = maxI16(2, sc(u, 0.045f * (0.5f + 0.5f * pose_.mouthCurve)));
    r.drawLine(static_cast<int16_t>(cx - hw), static_cast<int16_t>(mouthY - 1),
               static_cast<int16_t>(cx - hw / 2), static_cast<int16_t>(mouthY + dip), Color::ON);
    r.drawLine(static_cast<int16_t>(cx - hw / 2), static_cast<int16_t>(mouthY + dip),
               cx, static_cast<int16_t>(mouthY - 1), Color::ON);
    r.drawLine(cx, static_cast<int16_t>(mouthY - 1),
               static_cast<int16_t>(cx + hw / 2), static_cast<int16_t>(mouthY + dip), Color::ON);
    r.drawLine(static_cast<int16_t>(cx + hw / 2), static_cast<int16_t>(mouthY + dip),
               static_cast<int16_t>(cx + hw), static_cast<int16_t>(mouthY - 1), Color::ON);
    return;
  }

  if (expr == PetExpression::EXCITED || expr == PetExpression::MUSIC_DANCE ||
      (expr == PetExpression::HAPPY && pose_.mouthOpen > 0.18f)) {
    // Big joyful open 'D' laugh mouth
    int16_t rx = maxI16(4, static_cast<int16_t>(mw / 2));
    int16_t mh = maxI16(4, sc(u, 0.085f + 0.05f * pose_.mouthOpen));
    r.drawLine(static_cast<int16_t>(cx - rx), static_cast<int16_t>(mouthY - 2),
               static_cast<int16_t>(cx + rx), static_cast<int16_t>(mouthY - 2), Color::ON);
    int16_t prevX = static_cast<int16_t>(cx - rx);
    int16_t prevY = static_cast<int16_t>(mouthY - 2);
    for (int i = 1; i <= 8; ++i) {
      float t = -1.0f + 2.0f * (static_cast<float>(i) / 8.0f);
      int16_t x = static_cast<int16_t>(cx + static_cast<int16_t>(t * rx));
      int16_t y = static_cast<int16_t>(mouthY - 2 + static_cast<int16_t>((1.0f - t * t) * mh));
      r.drawLine(prevX, prevY, x, y, Color::ON);
      prevX = x;
      prevY = y;
    }
    return;
  }

  if (expr == PetExpression::CURIOUS || expr == PetExpression::NOTIFICATION_ALERT ||
      expr == PetExpression::ASLEEP || expr == PetExpression::SLEEPY) {
    // Cute small 'o' mouth
    int16_t mr = maxI16(2, sc(u, 0.038f + 0.025f * pose_.mouthOpen));
    r.drawCircle(cx, static_cast<int16_t>(mouthY + 1), mr, Color::ON);
    return;
  }

  if (expr == PetExpression::HUNGRY) {
    // Open pleading mouth + cute little drool drop at right corner
    int16_t rx = maxI16(4, sc(u, 0.08f));
    int16_t ry = maxI16(3, sc(u, 0.055f + 0.03f * pose_.mouthOpen));
    r.drawRoundRect(static_cast<int16_t>(cx - rx), static_cast<int16_t>(mouthY - ry / 2),
                    static_cast<int16_t>(rx * 2), static_cast<int16_t>(ry * 2), ry, Color::ON);
    int16_t droolBob = sc(u, 0.02f * absF(std::sin(animSec_ * 3.5f)));
    r.drawLine(static_cast<int16_t>(cx + rx - 1), static_cast<int16_t>(mouthY + ry),
               static_cast<int16_t>(cx + rx - 1), static_cast<int16_t>(mouthY + ry + 2 + droolBob), Color::ON);
    return;
  }

  // General parabolic smile / frown driven smoothly by pose_.mouthCurve
  int16_t rx = maxI16(4, static_cast<int16_t>(mw / 2));
  int16_t bend = sc(u, pose_.mouthCurve * 0.075f);
  int16_t prevX = static_cast<int16_t>(cx - rx);
  int16_t prevY = static_cast<int16_t>(mouthY - bend / 2);
  for (int i = 1; i <= 8; ++i) {
    float t = -1.0f + 2.0f * (static_cast<float>(i) / 8.0f);
    int16_t x = static_cast<int16_t>(cx + static_cast<int16_t>(t * rx));
    int16_t y = static_cast<int16_t>(mouthY - bend / 2 + static_cast<int16_t>((1.0f - t * t) * bend));
    r.drawLine(prevX, prevY, x, y, Color::ON);
    prevX = x;
    prevY = y;
  }
}

void PetFaceRenderer::drawExpressionAccents(IRenderer& r, PetExpression expr,
                                            int16_t cx, int16_t cy,
                                            int16_t faceW, int16_t faceH, int16_t u) const {
  int16_t rightEdge = static_cast<int16_t>(cx + faceW / 2);
  int16_t topEdge   = static_cast<int16_t>(cy - faceH / 2);

  if (expr == PetExpression::ANGRY) {
    // Classic pulsing anime anger vein mark on top-right
    int16_t ax = static_cast<int16_t>(rightEdge + sc(u, 0.09f));
    int16_t ay = static_cast<int16_t>(topEdge + sc(u, 0.06f));
    int16_t s  = maxI16(2, sc(u, 0.045f));
    r.drawLine(static_cast<int16_t>(ax - s), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay - s), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - s), static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay - 1), static_cast<int16_t>(ax + s), static_cast<int16_t>(ay - 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - s), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax - 1), static_cast<int16_t>(ay + s), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + s), static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(ax + 1), static_cast<int16_t>(ay + 1), static_cast<int16_t>(ax + s), static_cast<int16_t>(ay + 1), Color::ON);
  } else if (expr == PetExpression::CURIOUS) {
    // Floating '?' next to head
    int16_t qx = static_cast<int16_t>(rightEdge + sc(u, 0.08f));
    int16_t qy = static_cast<int16_t>(topEdge + sc(u, 0.04f) + sc(u, std::sin(animSec_ * 4.0f) * 0.03f));
    r.drawText(qx, qy, "?", 1, Color::ON);
  } else if (expr == PetExpression::NOTIFICATION_ALERT) {
    // Pulsing '!' alert badge
    int16_t bx = static_cast<int16_t>(rightEdge + sc(u, 0.07f));
    int16_t by = static_cast<int16_t>(topEdge + sc(u, 0.02f) + sc(u, absF(std::sin(animSec_ * 8.0f)) * -0.05f));
    int16_t bw = maxI16(7, sc(u, 0.14f));
    int16_t bh = maxI16(10, sc(u, 0.19f));
    r.fillRoundRect(bx, by, bw, bh, 2, Color::ON);
    int16_t mx = static_cast<int16_t>(bx + bw / 2);
    r.drawLine(mx, static_cast<int16_t>(by + 2), mx, static_cast<int16_t>(by + bh - 5), Color::OFF);
    r.drawPixel(mx, static_cast<int16_t>(by + bh - 3), Color::OFF);
  } else if (expr == PetExpression::SICK_LOW_BAT) {
    // Blinking low-battery mini icon near top-right of face
    if (static_cast<int>(animSec_ * 2.5f) % 2 == 0) {
      int16_t bx = static_cast<int16_t>(rightEdge + sc(u, 0.05f));
      int16_t by = static_cast<int16_t>(topEdge + sc(u, 0.08f));
      int16_t bw = maxI16(8, sc(u, 0.16f));
      int16_t bh = maxI16(5, sc(u, 0.10f));
      r.drawRect(bx, by, bw, bh, Color::ON);
      r.fillRect(static_cast<int16_t>(bx + bw), static_cast<int16_t>(by + 1), 2, static_cast<int16_t>(bh - 2), Color::ON);
      r.fillRect(static_cast<int16_t>(bx + 2), static_cast<int16_t>(by + 2), 2, static_cast<int16_t>(bh - 4), Color::ON);
    }
  } else if (expr == PetExpression::HUNGRY) {
    // Cute miniature snack thought dots
    int16_t tx = static_cast<int16_t>(rightEdge + sc(u, 0.06f));
    int16_t ty = static_cast<int16_t>(topEdge + sc(u, 0.10f));
    r.drawPixel(tx, static_cast<int16_t>(ty + 5), Color::ON);
    r.drawCircle(static_cast<int16_t>(tx + 4), static_cast<int16_t>(ty + 1), maxI16(3, sc(u, 0.06f)), Color::ON);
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
        int16_t hr = maxI16(2, sc(u, (lifeFrac < 0.7f) ? 0.048f : 0.032f));
        drawHeartShape(r, px, py, hr, Color::ON);
        break;
      }

      case ParticleKind::ZZZ: {
        // Tiny 'z' growing into crisp 'Z' as it rises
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

  // Body line
  r.drawLine(bx, static_cast<int16_t>(by - 2), bx, static_cast<int16_t>(by + 2), Color::ON);
  // Flapping upper & lower wings
  r.fillTriangle(bx, by,
                 static_cast<int16_t>(bx - wingW), static_cast<int16_t>(by - wingH),
                 static_cast<int16_t>(bx - wingW), static_cast<int16_t>(by + 1), Color::ON);
  r.fillTriangle(bx, by,
                 static_cast<int16_t>(bx + wingW), static_cast<int16_t>(by - wingH),
                 static_cast<int16_t>(bx + wingW), static_cast<int16_t>(by + 1), Color::ON);
  // Lower wing accent pixels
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

  float tSec = static_cast<float>(animMs) * 0.001f;
  int16_t bobY = sc(u, std::sin(tSec * ((expr == PetExpression::MUSIC_DANCE) ? 6.283f : 2.6f)) * 0.025f);
  int16_t bobX = (expr == PetExpression::MUSIC_DANCE) ? sc(u, std::sin(tSec * 3.1415f) * 0.025f) : 0;

  int16_t mx = static_cast<int16_t>(cx + bobX);
  int16_t my = static_cast<int16_t>(cy + bobY);

  int16_t mw = maxI16(14, sc(u, 0.34f));
  int16_t mh = maxI16(12, sc(u, 0.25f));
  int16_t left = static_cast<int16_t>(mx - mw / 2);
  int16_t top  = static_cast<int16_t>(my - mh / 2);
  int16_t rad  = maxI16(3, mh / 3);

  // Mini head outline
  r.fillRoundRect(left, top, mw, mh, rad, Color::OFF);
  r.drawRoundRect(left, top, mw, mh, rad, Color::ON);

  // Mini species ears / antenna
  if (species == PetSpecies::CAT || species == PetSpecies::FOX) {
    int16_t eh = maxI16(3, sc(u, 0.065f));
    r.drawTriangle(static_cast<int16_t>(left + 2), top, static_cast<int16_t>(left + 6), top,
                   static_cast<int16_t>(left + 3), static_cast<int16_t>(top - eh), Color::ON);
    r.drawTriangle(static_cast<int16_t>(left + mw - 7), top, static_cast<int16_t>(left + mw - 3), top,
                   static_cast<int16_t>(left + mw - 4), static_cast<int16_t>(top - eh), Color::ON);
  } else if (species == PetSpecies::BUNNY) {
    int16_t eh = maxI16(4, sc(u, 0.09f));
    r.fillRoundRect(static_cast<int16_t>(mx - 5), static_cast<int16_t>(top - eh + 1), 3, eh, 1, Color::ON);
    r.fillRoundRect(static_cast<int16_t>(mx + 2), static_cast<int16_t>(top - eh + 1), 3, eh, 1, Color::ON);
  } else if (species == PetSpecies::MOCHI_BOT) {
    r.drawLine(mx, top, mx, static_cast<int16_t>(top - 3), Color::ON);
    r.drawPixel(mx, static_cast<int16_t>(top - 4), Color::ON);
  }

  // Mini eyes
  int16_t exOff = maxI16(3, static_cast<int16_t>(mw / 4));
  int16_t ey = static_cast<int16_t>(my - 1);
  int16_t lx = static_cast<int16_t>(mx - exOff);
  int16_t rx = static_cast<int16_t>(mx + exOff);

  if (expr == PetExpression::HAPPY || expr == PetExpression::PROUD || expr == PetExpression::MUSIC_DANCE) {
    r.drawLine(static_cast<int16_t>(lx - 2), static_cast<int16_t>(ey + 1), lx, static_cast<int16_t>(ey - 1), Color::ON);
    r.drawLine(lx, static_cast<int16_t>(ey - 1), static_cast<int16_t>(lx + 2), static_cast<int16_t>(ey + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(rx - 2), static_cast<int16_t>(ey + 1), rx, static_cast<int16_t>(ey - 1), Color::ON);
    r.drawLine(rx, static_cast<int16_t>(ey - 1), static_cast<int16_t>(rx + 2), static_cast<int16_t>(ey + 1), Color::ON);
  } else if (expr == PetExpression::ASLEEP || expr == PetExpression::SLEEPY) {
    r.drawLine(static_cast<int16_t>(lx - 2), ey, static_cast<int16_t>(lx + 2), ey, Color::ON);
    r.drawLine(static_cast<int16_t>(rx - 2), ey, static_cast<int16_t>(rx + 2), ey, Color::ON);
  } else if (expr == PetExpression::DIZZY || expr == PetExpression::SICK_LOW_BAT) {
    r.drawLine(static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey - 1), static_cast<int16_t>(lx + 1), static_cast<int16_t>(ey + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(lx + 1), static_cast<int16_t>(ey - 1), static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey - 1), static_cast<int16_t>(rx + 1), static_cast<int16_t>(ey + 1), Color::ON);
    r.drawLine(static_cast<int16_t>(rx + 1), static_cast<int16_t>(ey - 1), static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey + 1), Color::ON);
  } else if (expr == PetExpression::LOVE) {
    r.fillRect(static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey - 1), 3, 2, Color::ON);
    r.drawPixel(lx, static_cast<int16_t>(ey + 1), Color::ON);
    r.fillRect(static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey - 1), 3, 2, Color::ON);
    r.drawPixel(rx, static_cast<int16_t>(ey + 1), Color::ON);
  } else {
    bool blink = ((animMs % 3400UL) < 120UL);
    if (blink) {
      r.drawLine(static_cast<int16_t>(lx - 2), ey, static_cast<int16_t>(lx + 2), ey, Color::ON);
      r.drawLine(static_cast<int16_t>(rx - 2), ey, static_cast<int16_t>(rx + 2), ey, Color::ON);
    } else {
      r.fillRect(static_cast<int16_t>(lx - 1), static_cast<int16_t>(ey - 2), 3, 4, Color::ON);
      r.fillRect(static_cast<int16_t>(rx - 1), static_cast<int16_t>(ey - 2), 3, 4, Color::ON);
      r.drawPixel(lx, static_cast<int16_t>(ey - 1), Color::OFF);
      r.drawPixel(rx, static_cast<int16_t>(ey - 1), Color::OFF);
    }
  }

  // Mini mouth
  int16_t mouthY = static_cast<int16_t>(my + maxI16(2, mh / 4));
  if (expr == PetExpression::SAD || expr == PetExpression::ANGRY || expr == PetExpression::SICK_LOW_BAT) {
    r.drawLine(static_cast<int16_t>(mx - 2), static_cast<int16_t>(mouthY + 1), mx, mouthY, Color::ON);
    r.drawLine(mx, mouthY, static_cast<int16_t>(mx + 2), static_cast<int16_t>(mouthY + 1), Color::ON);
  } else if (expr == PetExpression::PANIC || expr == PetExpression::YAWN) {
    r.drawCircle(mx, mouthY, 2, Color::ON);
  } else {
    r.drawLine(static_cast<int16_t>(mx - 2), mouthY, mx, static_cast<int16_t>(mouthY + 1), Color::ON);
    r.drawLine(mx, static_cast<int16_t>(mouthY + 1), static_cast<int16_t>(mx + 2), mouthY, Color::ON);
  }
}
