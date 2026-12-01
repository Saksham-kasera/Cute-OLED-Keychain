#pragma once

#include <stdint.h>
#include <Wire.h>

#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/motion_events.h"
#include "contracts/nvs_keys.h"
#include "contracts/storage_api.h"
#include "mpu6050_driver.h"

class MotionEngine final : public IMotionService {
public:
  MotionEngine(IEventBus* bus, IStorageService* storage, TwoWire* wire = &Wire);

  bool init() override;
  void update(uint32_t nowMs) override;
  ImuSnapshot getSnapshot() const override;
  bool calibrate() override;
  void setLowPowerMode(bool lowRate) override;
  void prepareMotionWakeInterrupt() override;
  void powerOff() override;
  void setSensitivity(uint8_t level1To5) override;
  uint8_t sensitivity() const override;
  void resetDailySteps() override;

  const Mpu6050Driver& driver() const { return driver_; }

private:
  struct ImuCalibrationBlob {
    uint32_t magic;
    float axBiasG;
    float ayBiasG;
    float azBiasG;
    float gxBiasDps;
    float gyBiasDps;
    float gzBiasDps;
    uint32_t checksum;
  };

  enum class TapState : uint8_t {
    IDLE = 0,
    SETTLE_FIRST,
    WAIT_SECOND
  };

  static constexpr uint8_t GESTURE_COUNT         = 15; // NONE..STEP_INCREMENT
  static constexpr uint32_t NORMAL_INTERVAL_MS   = 20; // 50 Hz
  static constexpr uint32_t SAVER_INTERVAL_MS    = 100; // 10 Hz
  static constexpr uint32_t RECOVER_INTERVAL_MS  = 2000;
  static constexpr uint32_t STEP_PERSIST_MS      = 60000;
  static constexpr uint32_t STEP_PERSIST_DELTA   = 20;
  static constexpr uint32_t CAL_MAGIC            = 0x494D5531UL; // "IMU1"
  static constexpr const char* KEY_DAILY_STEPS   = "steps_day";  // <=15 chars in NvsNs::IMU

  // Persistence helpers
  void loadCalibration();
  bool saveCalibration();
  void loadPersistedSettings();
  void persistStepsIfNeeded(uint32_t nowMs, bool force);
  static uint32_t computeCalChecksum(const ImuCalibrationBlob& blob);

  // Sensitivity scaling helpers
  float threshScale() const;
  uint32_t cooldownScaled(uint32_t baseMs) const;

  // Event dispatch with per-gesture refractory cooldown
  bool canEmit(MotionGesture gesture, uint32_t nowMs, uint32_t baseCooldownMs) const;
  void emitGesture(MotionGesture gesture, float magnitude, uint32_t nowMs);

  // Gesture detector modules
  void detectStillnessAndHandling(float linAcc, float hpMag, float gyroMag, float az, uint32_t nowMs);
  void detectFlip(float azFiltered, uint32_t nowMs);
  void detectFreeFall(float accMag, uint32_t nowMs);
  void detectShake(float hpX, float hpY, float hpZ, float hpMag, uint32_t nowMs);
  void detectSpin(float gz, float dt, uint32_t nowMs);
  void detectTap(float jerk, float hpMag, float gyroMag, uint32_t nowMs);
  void detectGentleRock(float linAcc, float gx, float gy, uint32_t nowMs);
  void detectJump(float accMag, float az, uint32_t nowMs);
  void detectStep(float accMag, float hpMag, uint32_t nowMs);

  IEventBus* bus_;
  IStorageService* storage_;
  TwoWire* wire_;
  Mpu6050Driver driver_;

  ImuSnapshot snapshot_;
  ImuCalibrationBlob cal_;

  uint8_t sensitivity_;
  uint32_t sampleIntervalMs_;
  uint32_t lastSampleMs_;
  uint32_t lastRecoverMs_;
  bool initialized_;
  bool filterInitialized_;
  bool lowPowerMode_;
  bool poweredOff_;

  // Filter & gravity tracking state
  float pitchDeg_;
  float rollDeg_;
  float yawRateDps_;
  float gravX_;
  float gravY_;
  float gravZ_;
  float prevAccMag_;

  // Per-gesture refractory tracking
  uint32_t lastEmitMs_[GESTURE_COUNT];
  bool hasEmitted_[GESTURE_COUNT];
  uint32_t lastHardMotionMs_;

  // Stillness / pickup / put-down state
  bool stillCandidate_;
  uint32_t stillStartMs_;
  uint32_t motionStartMs_;
  bool wasResting_;
  bool isHeldActive_;
  bool longStillnessFired_;
  float restPitchDeg_;
  float restRollDeg_;
  uint32_t flatSettleStartMs_;
  bool flatSettleActive_;

  // Flip state
  uint32_t flipCandidateStartMs_;
  bool flipCandidateUpsideDown_;
  bool flipCandidateActive_;

  // Free-fall state
  bool freeFallActive_;
  uint32_t freeFallStartMs_;

  // Shake state
  uint32_t shakeWindowStartMs_;
  uint32_t lastShakePeakMs_;
  uint8_t shakeLightPeaks_;
  uint8_t shakeHardPeaks_;
  float shakeMaxMag_;
  int8_t prevShakeSign_;

  // Spin state
  float spinAccumDeg_;
  uint32_t spinLowStartMs_;
  bool spinLowTiming_;
  uint32_t spinFastStartMs_;
  bool spinFastTiming_;

  // Tap state
  TapState tapState_;
  uint32_t firstTapMs_;
  float firstTapMag_;

  // Gentle rock state
  int8_t rockLastDir_;
  uint32_t rockLastTurnMs_;
  uint8_t rockCycles_;
  float rockPeakAngle_;
  float rockMinAngle_;
  float rockMaxAngle_;

  // Jump state
  bool jumpLaunchArmed_;
  uint32_t jumpLaunchMs_;
  float jumpPeakMag_;

  // Step counter state
  float stepMeanMag_;
  bool stepAbovePeak_;
  bool stepSawValley_;
  float stepCurPeak_;
  uint32_t lastStepCandidateMs_;
  uint8_t stepCadenceStreak_;
  uint32_t lastPersistedSteps_;
  uint32_t lastStepPersistMs_;
  bool stepsDirty_;
};
