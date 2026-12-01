#pragma once
#include <stdint.h>

enum class InputGesture : uint8_t {
  NONE = 0,
  TAP_L,
  TAP_R,
  DOUBLE_TAP_L,
  DOUBLE_TAP_R,
  LONG_PRESS_L,
  LONG_PRESS_R,
  CHORD_BOTH,        // Simultaneous short tap L+R
  SWIPE_L_TO_R,      // Quick L then R (< 350 ms)
  SWIPE_R_TO_L,      // Quick R then L (< 350 ms)
  HOLD_BOTH_2S       // Pocket lock / sleep toggle
};

struct InputEvent {
  InputGesture gesture;
  uint32_t timestampMs;
  bool rawLeft;
  bool rawRight;
};

class IInputService {
public:
  virtual ~IInputService() = default;
  virtual void init() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual bool isLeftHeld() const = 0;
  virtual bool isRightHeld() const = 0;
  virtual bool isPocketLocked() const = 0;
  virtual void setPocketLocked(bool locked) = 0;
  virtual void setSensitivity(uint8_t level1To5) = 0;
  virtual uint8_t sensitivity() const = 0;
};
