#pragma once

#include <stdint.h>
#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/input_events.h"

class InputEngine final : public IInputService {
public:
  explicit InputEngine(IEventBus* bus);

  void init() override;
  void update(uint32_t nowMs) override;
  bool isLeftHeld() const override { return chL_.stable; }
  bool isRightHeld() const override { return chR_.stable; }
  bool isPocketLocked() const override { return pocketLocked_; }
  void setPocketLocked(bool locked) override;
  void setSensitivity(uint8_t level1To5) override;
  uint8_t sensitivity() const override { return sensitivity_; }

#ifndef ARDUINO
  // Host-side testing helper to inject raw touch pad states
  void setMockRawState(bool leftHigh, bool rightHigh) {
    mockLeft_ = leftHigh;
    mockRight_ = rightHigh;
  }
#endif

private:
  struct Channel {
    bool rawLast;
    uint32_t rawChangeMs;
    bool stable;
    uint32_t pressMs;
    uint32_t releaseMs;
  };

  static constexpr uint8_t SIDE_NONE = 0;
  static constexpr uint8_t SIDE_LEFT = 1;
  static constexpr uint8_t SIDE_RIGHT = 2;
  static constexpr uint16_t CHORD_SYNC_MS = 115;

  void sampleChannel(Channel& ch, bool rawNow, uint32_t nowMs, bool& rose, bool& fell);
  void emitGesture(InputGesture gesture, uint32_t nowMs);
  void recalcTimings();

  IEventBus* bus_;
  Channel chL_;
  Channel chR_;

  uint8_t sensitivity_;
  bool pocketLocked_;
  bool initialized_;

  // Timing parameters derived from sensitivity_ (1..5)
  uint16_t debounceRiseMs_;
  uint16_t debounceFallMs_;
  uint16_t longPressMs_;
  uint16_t doubleTapWinMs_;
  uint16_t swipeWinMs_;
  uint16_t holdBothMs_;

  // Gesture recognition state
  bool bothActive_;
  uint32_t bothStartMs_;
  bool bothHoldFired_;
  bool bothHadConsumed_;
  uint8_t firstDownSide_;
  bool consumedL_;
  bool consumedR_;
  uint8_t pendingTapSide_;
  uint32_t pendingTapMs_;

#ifndef ARDUINO
  bool mockLeft_;
  bool mockRight_;
#endif
};
