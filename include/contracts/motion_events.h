#pragma once
#include <stdint.h>

enum class MotionGesture : uint8_t {
  NONE = 0,
  PICKUP,
  PUT_DOWN,
  SHAKE_LIGHT,
  SHAKE_HARD,
  FLIP_UPSIDE_DOWN,
  FLIP_UPRIGHT,
  FREE_FALL,
  SPIN,
  BODY_TAP_SINGLE,
  BODY_TAP_DOUBLE,
  LONG_STILLNESS,
  GENTLE_ROCK,
  JUMP,
  STEP_INCREMENT
};

struct ImuSnapshot {
  float axG;          // Filtered accel X (g)
  float ayG;          // Filtered accel Y (g)
  float azG;          // Filtered accel Z (g)
  float pitchDeg;     // -90..+90
  float rollDeg;      // -180..+180
  float yawRateDps;   // deg/s
  uint32_t stepCount; // Daily step counter
  bool isUpsideDown;
  bool isStill;
  bool sensorHealthy;
  uint8_t whoAmI;     // Raw WHO_AM_I byte (clone-tolerant)
};

struct MotionEvent {
  MotionGesture gesture;
  float magnitude;
  uint32_t timestampMs;
};

class IMotionService {
public:
  virtual ~IMotionService() = default;
  virtual bool init() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual ImuSnapshot getSnapshot() const = 0;
  virtual bool calibrate() = 0;
  virtual void setLowPowerMode(bool lowRate) = 0;
  virtual void prepareMotionWakeInterrupt() = 0;
  virtual void powerOff() = 0;
  virtual void setSensitivity(uint8_t level1To5) = 0;
  virtual uint8_t sensitivity() const = 0;
  virtual void resetDailySteps() = 0;
};
