#pragma once
#include <stdint.h>
#include "contracts/pet_api.h"
#include "contracts/renderer.h"

enum class ParticleKind : uint8_t {
  NONE = 0,
  HEART,
  ZZZ,
  STAR,
  SWEAT,
  NOTE,
  CRUMB,
  TEAR
};

enum class IrisStyle : uint8_t {
  NORMAL_GLISTEN = 0,
  SPARKLE_STAR,
  HEART_PUPIL,
  TINY_PANIC
};

struct FacePose {
  float eyeLookX;     // -1..+1
  float eyeLookY;     // -1..+1
  float eyeOpenL;     // 0..1.25
  float eyeOpenR;     // 0..1.25
  float eyeSquintL;   // 0..1 (lower-lid smile lift)
  float eyeSquintR;   // 0..1
  float browTiltL;    // -1 (sad) .. +1 (angry)
  float browTiltR;    // -1 (sad) .. +1 (angry)
  float pupilScale;   // 0.5..1.4
  float mouthCurve;   // -1 (frown) .. +1 (smile)
  float mouthOpen;    // 0..1
  float blush;        // 0..1
};

class PetFaceRenderer {
public:
  static constexpr uint8_t MAX_PARTICLES = 12;

  PetFaceRenderer();

  void reset();

  // Set normalized gaze target (-1..+1, e.g. from IMU gravity tilt or idle look)
  void setGazeTarget(float nx, float ny);

  // Set subtle face parallax (-1..+1)
  void setTiltParallax(float tx, float ty);

  // Impulses for lively physical feedback
  void triggerBounce(float strength = 1.0f);
  void triggerSquash(float strength = 1.0f);
  void triggerWobble(float strength = 1.0f);
  void triggerBlinkNow();

  // Vertical layout shift (normalized fraction of screen height, e.g. when HUD bar is visible)
  void setVerticalShiftFrac(float frac);

  // Particle & butterfly emitters (normalized screen coordinates 0..1)
  void spawnParticle(ParticleKind kind, float nx, float ny, float nvx, float nvy, uint16_t lifeMs);
  void spawnBurst(ParticleKind kind, uint8_t count, float centerNx = 0.5f, float centerNy = 0.45f);
  void spawnButterfly();
  void clearButterfly();
  bool isButterflyActive() const { return butterfly_.active; }
  void getButterflyNormPos(float& outNx, float& outNy) const;

  // Advance easing, blink state machine, particles, butterfly, and expression rhythms
  void update(uint32_t dtMs, PetExpression expr);

  // Render full-screen v1-style expressive pet face + optional species/hat accents + particles
  void draw(IRenderer& r, PetSpecies species, PetHat hat, PetExpression expr) const;

  // Reusable compact mini-pet renderer for Music Remote, Games, Clock, etc.
  static void drawMiniPet(IRenderer& r, int16_t cx, int16_t cy,
                          PetExpression expr, uint32_t animMs,
                          PetSpecies species = PetSpecies::MOCHI_BOT);

private:
  struct Particle {
    bool         active;
    ParticleKind kind;
    float        nx;     // Normalized X (0..1 of r.width())
    float        ny;     // Normalized Y (0..1 of r.height())
    float        nvx;    // Normalized vel X (frac/sec)
    float        nvy;    // Normalized vel Y (frac/sec)
    uint16_t     ageMs;
    uint16_t     lifeMs;
    float        phase;
  };

  struct Butterfly {
    bool     active;
    float    nx;
    float    ny;
    float    nvx;
    float    baseNy;
    float    waveAmp;
    float    waveFreq;
    float    wingPhase;
    uint32_t ageMs;
    uint32_t maxLifeMs;
  };

  // Pose & easing helpers
  static float easeInOutCubic(float t);
  static float easeOutCubic(float t);
  static float approachCubic(float cur, float tgt, float speed, float dtSec);
  static FacePose targetPoseFor(PetExpression expr, float animSec);
  uint32_t nextRand();
  float randRange(float lo, float hi);

  // Modular proportional v1-style sub-renderers
  void drawSpeciesAccents(IRenderer& r, PetSpecies species, PetHat hat,
                          int16_t cx, int16_t eyeY, int16_t W, int16_t H, int16_t u) const;
  void drawHat(IRenderer& r, PetHat hat,
               int16_t cx, int16_t eyeTopY, int16_t eyeSpanW, int16_t H, int16_t u) const;
  void drawEyes(IRenderer& r, PetExpression expr,
                int16_t cx, int16_t eyeY, int16_t eyeSpacing,
                int16_t eyeW, int16_t eyeH, int16_t u) const;
  void drawV1Eye(IRenderer& r, int16_t ex, int16_t ey,
                 int16_t eyeW, int16_t eyeH, float openness,
                 float squint, float browTilt, bool isLeft,
                 IrisStyle irisStyle, bool watery) const;
  void drawV1Iris(IRenderer& r, int16_t ix, int16_t iy,
                  int16_t irisW, int16_t irisH, IrisStyle style) const;
  void drawChevronEye(IRenderer& r, int16_t cx, int16_t cy,
                      int16_t w, int16_t h, bool upward, int16_t thickness) const;
  void drawSpiralEye(IRenderer& r, int16_t cx, int16_t cy, int16_t maxR, float spinOffset) const;
  void drawMouth(IRenderer& r, PetExpression expr,
                 int16_t cx, int16_t mouthY, int16_t W, int16_t H, int16_t u) const;
  void drawBlush(IRenderer& r, int16_t cx, int16_t cheekY, int16_t cheekSpacing,
                 int16_t u, float intensity, bool leftOnly = false) const;
  void drawExpressionAccents(IRenderer& r, PetExpression expr,
                             int16_t cx, int16_t eyeY, int16_t eyeSpacing,
                             int16_t eyeW, int16_t eyeH, int16_t W, int16_t u) const;
  void drawParticles(IRenderer& r, int16_t u) const;
  void drawButterfly(IRenderer& r, int16_t u) const;

  FacePose      pose_;
  PetExpression lastExpr_;
  float         exprBlendT_;

  float         gazeTargetX_;
  float         gazeTargetY_;
  float         tiltParallaxX_;
  float         tiltParallaxY_;
  float         vertShiftFrac_;

  // Natural blinking state machine
  uint32_t      blinkCooldownMs_;
  uint16_t      blinkTimerMs_;
  uint16_t      blinkDurationMs_;
  bool          blinking_;
  bool          pendingDoubleBlink_;

  // Physical bounce / squash / wobble animation state
  float         animSec_;
  float         bounceOffset_;
  float         bounceVel_;
  float         squash_;
  float         squashVel_;
  float         wobbleAmp_;
  float         wobblePhase_;

  // Auto ambient particle timer per expression
  uint32_t      ambientParticleMs_;

  // Fixed-pool particles (zero heap) + butterfly
  Particle      particles_[MAX_PARTICLES];
  Butterfly     butterfly_;
  uint32_t      rngState_;
};
