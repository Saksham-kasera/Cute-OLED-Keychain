#pragma once

#include <stdint.h>

#include "contracts/scene.h"
#include "contracts/social_ble_api.h"

// BLE HID Media Remote & Companion Now-Playing Scene (SceneId::MUSIC_REMOTE):
//   - Auto-offers BLE start if the radio is currently OFF
//   - Shows BLE connection badge, animated 8-bar equalizer, dancing cute pet face
//     reacting to beat, and scrolling companionTrackTitle() ("BLE HID Remote" fallback)
//   - 2-touch media controls:
//       TAP_L        : Previous Track
//       TAP_R        : Next Track
//       CHORD_BOTH   : Play / Pause (or start BLE when offered)
//       LONG_PRESS_R : Volume Up
//       DOUBLE_TAP_R : Volume Up
//       DOUBLE_TAP_L : Volume Down
//       LONG_PRESS_L : Exit back to SceneId::APP_LAUNCHER
class MusicScene : public IScene {
public:
  MusicScene();
  ~MusicScene() override = default;

  SceneId id() const override { return SceneId::MUSIC_REMOTE; }
  const char* title() const override { return "Music"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  static constexpr uint8_t  kEqBarCount        = 8;
  static constexpr uint16_t kBeatPeriodMs      = 480; // ~125 BPM visual groove
  static constexpr uint16_t kFeedbackDurationMs = 900;

  void dispatchMedia(SystemContext& ctx, MediaCommand cmd, const char* label);
  void drawOfferBlePrompt(SystemContext& ctx, IRenderer& r, int16_t w, int16_t h) const;
  void drawEqualizer(IRenderer& r, int16_t x, int16_t baseY, int16_t areaW, int16_t maxH) const;
  void drawDancingPet(IRenderer& r, int16_t cx, int16_t cy, bool dancing, uint8_t beatStep) const;
  void drawScrollingTitle(IRenderer& r, int16_t y, int16_t w, const char* text) const;

  bool     offerBleStart_;
  bool     radioBlocked_;
  bool     isPlaying_;
  uint32_t animMs_;
  uint32_t scrollAccMs_;
  int16_t  scrollOffsetPx_;
  uint16_t feedbackTimerMs_;
  char     feedbackText_[18];
  uint8_t  eqLevels_[kEqBarCount];
  uint8_t  eqTargets_[kEqBarCount];
};
