#pragma once
#include <stdint.h>
#include "contracts/scene.h"
#include "pet_face_renderer.h"

class PetScene : public IScene {
public:
  PetScene();

  // IScene overrides
  SceneId id() const override { return SceneId::PET_HOME; }
  const char* title() const override { return "Pet"; }
  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

  bool isStatsBarVisible() const { return showStatsBar_; }

private:
  enum class IdleBehavior : uint8_t {
    CALM = 0,
    LOOK_AROUND,
    YAWN,
    STRETCH,
    WHISTLE,
    DANCE,
    SNEEZE,
    CHASE_BUTTERFLY,
    SLEEPING
  };

  void handleInputGesture(SystemContext& ctx, const InputEvent& in);
  void handleMotionGesture(SystemContext& ctx, const MotionEvent& mot);
  void wakeFromSleep(SystemContext& ctx, bool excited);
  void startNextIdleBehavior();
  void updateIdleBehavior(SystemContext& ctx, uint32_t dtMs);
  void updateStepCelebration(SystemContext& ctx);
  PetExpression resolveActiveExpression(SystemContext& ctx) const;

  void drawStatsOverlay(SystemContext& ctx, IRenderer& r) const;
  void drawMiniBar(IRenderer& r, int16_t x, int16_t y, int16_t w, int16_t h,
                   char label, uint8_t pct) const;

  uint32_t nextRand();

  PetFaceRenderer face_;

  // Idle behavior state machine
  IdleBehavior    idleState_;
  uint32_t        idleElapsedMs_;
  uint32_t        idleDurationMs_;
  uint32_t        nextIdleCooldownMs_;
  uint32_t        inactivityMs_;
  uint32_t        whistleNoteAccumMs_;
  bool            sneezeBurstFired_;
  bool            stretchPeakFired_;
  bool            lookRoll360_;
  bool            lookFlipped_;
  float           idleGazeX_;
  float           idleGazeY_;

  // Local reaction lock timer so idle doesn't interrupt recent touch/motion reactions
  uint32_t        reactionRemainMs_;

  // Stats bar toggle & step milestone tracking
  bool            showStatsBar_;
  uint32_t        lastCelebratedStepMilestone_;
  bool            stepMilestoneInit_;
  bool            upsideDownActive_;

  // Cached IMU snapshot values for smooth HUD & gaze blending
  uint32_t        cachedSteps_;
  float           filteredTiltX_;
  float           filteredTiltY_;

  // Lightweight xorshift PRNG
  uint32_t        rngState_;
};
