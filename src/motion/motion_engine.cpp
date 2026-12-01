#include "motion_engine.h"

#include <Arduino.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

namespace {
constexpr float RAD_TO_DEG_F      = 57.2957795f;
constexpr float COMP_GYRO_ALPHA   = 0.96f;
constexpr float COMP_ACCEL_ALPHA  = 0.04f;

inline float clampf(float v, float lo, float hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

inline float wrapAngle180(float deg) {
  while (deg > 180.0f) deg -= 360.0f;
  while (deg < -180.0f) deg += 360.0f;
  return deg;
}

inline int8_t signOf(float v, float deadband) {
  if (v > deadband) return 1;
  if (v < -deadband) return -1;
  return 0;
}
} // namespace

MotionEngine::MotionEngine(IEventBus* bus, IStorageService* storage, TwoWire* wire)
    : bus_(bus),
      storage_(storage),
      wire_(wire != nullptr ? wire : &Wire),
      driver_(),
      snapshot_{},
      cal_{},
      sensitivity_(3),
      sampleIntervalMs_(NORMAL_INTERVAL_MS),
      lastSampleMs_(0),
      lastRecoverMs_(0),
      initialized_(false),
      filterInitialized_(false),
      lowPowerMode_(false),
      poweredOff_(false),
      pitchDeg_(0.0f),
      rollDeg_(0.0f),
      yawRateDps_(0.0f),
      gravX_(0.0f),
      gravY_(0.0f),
      gravZ_(1.0f),
      prevAccMag_(1.0f),
      lastEmitMs_{},
      hasEmitted_{},
      lastHardMotionMs_(0),
      stillCandidate_(false),
      stillStartMs_(0),
      motionStartMs_(0),
      wasResting_(false),
      isHeldActive_(false),
      longStillnessFired_(false),
      restPitchDeg_(0.0f),
      restRollDeg_(0.0f),
      flatSettleStartMs_(0),
      flatSettleActive_(false),
      flipCandidateStartMs_(0),
      flipCandidateUpsideDown_(false),
      flipCandidateActive_(false),
      freeFallActive_(false),
      freeFallStartMs_(0),
      shakeWindowStartMs_(0),
      lastShakePeakMs_(0),
      shakeLightPeaks_(0),
      shakeHardPeaks_(0),
      shakeMaxMag_(0.0f),
      prevShakeSign_(0),
      spinAccumDeg_(0.0f),
      spinLowStartMs_(0),
      spinLowTiming_(false),
      spinFastStartMs_(0),
      spinFastTiming_(false),
      tapState_(TapState::IDLE),
      firstTapMs_(0),
      firstTapMag_(0.0f),
      rockLastDir_(0),
      rockLastTurnMs_(0),
      rockCycles_(0),
      rockPeakAngle_(0.0f),
      rockMinAngle_(0.0f),
      rockMaxAngle_(0.0f),
      jumpLaunchArmed_(false),
      jumpLaunchMs_(0),
      jumpPeakMag_(0.0f),
      stepMeanMag_(1.0f),
      stepAbovePeak_(false),
      stepSawValley_(true),
      stepCurPeak_(0.0f),
      lastStepCandidateMs_(0),
      stepCadenceStreak_(0),
      lastPersistedSteps_(0),
      lastStepPersistMs_(0),
      stepsDirty_(false) {
  snapshot_.azG = 1.0f;
}

bool MotionEngine::init() {
  loadPersistedSettings();
  loadCalibration();

  filterInitialized_ = false;
  lowPowerMode_ = false;
  poweredOff_ = false;
  sampleIntervalMs_ = NORMAL_INTERVAL_MS;

  const uint32_t nowMs = millis();
  lastSampleMs_ = nowMs;
  lastRecoverMs_ = nowMs;
  lastStepPersistMs_ = nowMs;

  const bool ok = driver_.begin(wire_);
  snapshot_.sensorHealthy = driver_.isHealthy();
  snapshot_.whoAmI = driver_.whoAmI();
  initialized_ = true;

  if (ok) {
    // Seed filter immediately with an initial reading so pitch/roll start accurately.
    MpuRawSample raw{};
    if (driver_.readBurst(raw)) {
      const float ax = static_cast<float>(raw.ax) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.axBiasG;
      const float ay = static_cast<float>(raw.ay) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.ayBiasG;
      const float az = static_cast<float>(raw.az) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.azBiasG;
      gravX_ = ax;
      gravY_ = ay;
      gravZ_ = az;
      snapshot_.axG = ax;
      snapshot_.ayG = ay;
      snapshot_.azG = az;
      rollDeg_ = atan2f(ay, az) * RAD_TO_DEG_F;
      pitchDeg_ = clampf(atan2f(-ax, sqrtf(ay * ay + az * az)) * RAD_TO_DEG_F, -90.0f, 90.0f);
      snapshot_.pitchDeg = pitchDeg_;
      snapshot_.rollDeg = rollDeg_;
      snapshot_.yawRateDps = 0.0f;
      snapshot_.isUpsideDown = (az < -0.65f);
      prevAccMag_ = sqrtf(ax * ax + ay * ay + az * az);
      stepMeanMag_ = prevAccMag_;
      restPitchDeg_ = pitchDeg_;
      restRollDeg_ = rollDeg_;
      filterInitialized_ = true;
    }
  }

  return ok;
}

void MotionEngine::update(uint32_t nowMs) {
  if (!initialized_ || poweredOff_) {
    return;
  }

  persistStepsIfNeeded(nowMs, false);

  const uint32_t elapsedMs = nowMs - lastSampleMs_;
  if (elapsedMs < sampleIntervalMs_) {
    return;
  }
  lastSampleMs_ = nowMs;

  if (!driver_.isHealthy()) {
    snapshot_.sensorHealthy = false;
    if ((nowMs - lastRecoverMs_) >= RECOVER_INTERVAL_MS) {
      lastRecoverMs_ = nowMs;
      if (driver_.tryRecover()) {
        if (lowPowerMode_) {
          driver_.setLowPowerCycleMode();
        }
        snapshot_.sensorHealthy = driver_.isHealthy();
        snapshot_.whoAmI = driver_.whoAmI();
        filterInitialized_ = false;
      }
    }
    return;
  }

  MpuRawSample raw{};
  if (!driver_.readBurst(raw)) {
    snapshot_.sensorHealthy = driver_.isHealthy();
    return;
  }

  snapshot_.sensorHealthy = true;
  snapshot_.whoAmI = driver_.whoAmI();

  const float dt = clampf(static_cast<float>(elapsedMs) * 0.001f, 0.005f, 0.25f);

  const float ax = static_cast<float>(raw.ax) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.axBiasG;
  const float ay = static_cast<float>(raw.ay) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.ayBiasG;
  const float az = static_cast<float>(raw.az) / Mpu6050Driver::ACCEL_LSB_PER_G - cal_.azBiasG;

  // When gyros are in standby during LP cycle mode, keep angular rates strictly zero.
  float gx = 0.0f;
  float gy = 0.0f;
  float gz = 0.0f;
  if (!driver_.isLowPowerCycle()) {
    gx = static_cast<float>(raw.gx) / Mpu6050Driver::GYRO_LSB_PER_DPS - cal_.gxBiasDps;
    gy = static_cast<float>(raw.gy) / Mpu6050Driver::GYRO_LSB_PER_DPS - cal_.gyBiasDps;
    gz = static_cast<float>(raw.gz) / Mpu6050Driver::GYRO_LSB_PER_DPS - cal_.gzBiasDps;
  }

  const float accMag = sqrtf(ax * ax + ay * ay + az * az);
  const float accelRollDeg = atan2f(ay, az) * RAD_TO_DEG_F;
  const float accelPitchDeg = clampf(atan2f(-ax, sqrtf(ay * ay + az * az)) * RAD_TO_DEG_F, -90.0f, 90.0f);

  if (!filterInitialized_) {
    gravX_ = ax;
    gravY_ = ay;
    gravZ_ = az;
    snapshot_.axG = ax;
    snapshot_.ayG = ay;
    snapshot_.azG = az;
    pitchDeg_ = accelPitchDeg;
    rollDeg_ = accelRollDeg;
    yawRateDps_ = gz;
    prevAccMag_ = accMag;
    stepMeanMag_ = accMag;
    snapshot_.isUpsideDown = (az < -0.65f);
    restPitchDeg_ = pitchDeg_;
    restRollDeg_ = rollDeg_;
    filterInitialized_ = true;
  } else {
    // Complementary filter: 0.96 * gyro + 0.04 * accel (wrap-safe across +/-180 deg on roll)
    const float predPitch = pitchDeg_ + gy * dt;
    pitchDeg_ = clampf(COMP_GYRO_ALPHA * predPitch + COMP_ACCEL_ALPHA * accelPitchDeg, -90.0f, 90.0f);

    const float predRoll = wrapAngle180(rollDeg_ + gx * dt);
    const float rollErr = wrapAngle180(accelRollDeg - predRoll);
    rollDeg_ = wrapAngle180(predRoll + COMP_ACCEL_ALPHA * rollErr);

    yawRateDps_ = 0.70f * yawRateDps_ + 0.30f * gz;

    // Low-pass filtered accel for smooth UI/game tilt readout
    const float lpfAlpha = lowPowerMode_ ? 0.50f : 0.35f;
    snapshot_.axG += lpfAlpha * (ax - snapshot_.axG);
    snapshot_.ayG += lpfAlpha * (ay - snapshot_.ayG);
    snapshot_.azG += lpfAlpha * (az - snapshot_.azG);

    // Slow gravity vector estimator for orientation-independent dynamic accel
    const float gravAlpha = lowPowerMode_ ? 0.25f : 0.08f;
    gravX_ += gravAlpha * (ax - gravX_);
    gravY_ += gravAlpha * (ay - gravY_);
    gravZ_ += gravAlpha * (az - gravZ_);
  }

  snapshot_.pitchDeg = pitchDeg_;
  snapshot_.rollDeg = rollDeg_;
  snapshot_.yawRateDps = yawRateDps_;

  // Common kinematic features for all 14 gesture detectors
  const float linAcc = fabsf(accMag - 1.0f);
  const float hpX = ax - gravX_;
  const float hpY = ay - gravY_;
  const float hpZ = az - gravZ_;
  const float hpMag = sqrtf(hpX * hpX + hpY * hpY + hpZ * hpZ);
  const float gyroMag = sqrtf(gx * gx + gy * gy + gz * gz);
  const float jerk = fabsf(accMag - prevAccMag_);
  prevAccMag_ = accMag;

  // Run all 14 gesture detectors
  detectFreeFall(accMag, nowMs);
  detectFlip(snapshot_.azG, nowMs);
  detectShake(hpX, hpY, hpZ, hpMag, nowMs);
  detectSpin(gz, dt, nowMs);
  detectJump(accMag, az, nowMs);
  detectTap(jerk, hpMag, gyroMag, nowMs);
  detectGentleRock(linAcc, gx, gy, nowMs);
  detectStep(accMag, hpMag, nowMs);
  detectStillnessAndHandling(linAcc, hpMag, gyroMag, snapshot_.azG, nowMs);
}

ImuSnapshot MotionEngine::getSnapshot() const {
  return snapshot_;
}

bool MotionEngine::calibrate() {
  if (!driver_.isHealthy()) {
    if (!driver_.begin(wire_)) {
      snapshot_.sensorHealthy = false;
      return false;
    }
  }

  const bool wasLowPower = lowPowerMode_;
  const bool wasPoweredOff = poweredOff_;

  if (wasLowPower || wasPoweredOff || driver_.isLowPowerCycle() || driver_.isSleeping()) {
    if (!driver_.setNormalMode()) {
      snapshot_.sensorHealthy = false;
      return false;
    }
    poweredOff_ = false;
  }

  // Sample 64 readings with <= 2 ms spacing (flat upright rest: ax~0, ay~0, az~+1g, g~0).
  constexpr uint8_t CAL_SAMPLES = 64;
  double sumAx = 0.0;
  double sumAy = 0.0;
  double sumAz = 0.0;
  double sumGx = 0.0;
  double sumGy = 0.0;
  double sumGz = 0.0;
  uint8_t validCount = 0;

  for (uint8_t i = 0; i < CAL_SAMPLES; ++i) {
    MpuRawSample raw{};
    if (driver_.readBurst(raw)) {
      sumAx += static_cast<double>(raw.ax) / static_cast<double>(Mpu6050Driver::ACCEL_LSB_PER_G);
      sumAy += static_cast<double>(raw.ay) / static_cast<double>(Mpu6050Driver::ACCEL_LSB_PER_G);
      sumAz += static_cast<double>(raw.az) / static_cast<double>(Mpu6050Driver::ACCEL_LSB_PER_G);
      sumGx += static_cast<double>(raw.gx) / static_cast<double>(Mpu6050Driver::GYRO_LSB_PER_DPS);
      sumGy += static_cast<double>(raw.gy) / static_cast<double>(Mpu6050Driver::GYRO_LSB_PER_DPS);
      sumGz += static_cast<double>(raw.gz) / static_cast<double>(Mpu6050Driver::GYRO_LSB_PER_DPS);
      ++validCount;
    }
    delay(2);
  }

  bool ok = false;
  if (validCount >= (CAL_SAMPLES / 2)) {
    const double invN = 1.0 / static_cast<double>(validCount);
    cal_.magic     = CAL_MAGIC;
    cal_.axBiasG   = static_cast<float>(sumAx * invN);
    cal_.ayBiasG   = static_cast<float>(sumAy * invN);
    cal_.azBiasG   = static_cast<float>(sumAz * invN - 1.0); // Flat upright rest az ≈ +1g
    cal_.gxBiasDps = static_cast<float>(sumGx * invN);
    cal_.gyBiasDps = static_cast<float>(sumGy * invN);
    cal_.gzBiasDps = static_cast<float>(sumGz * invN);
    cal_.checksum  = computeCalChecksum(cal_);

    (void)saveCalibration();

    // Reset orientation to calibrated flat upright
    pitchDeg_ = 0.0f;
    rollDeg_ = 0.0f;
    yawRateDps_ = 0.0f;
    gravX_ = 0.0f;
    gravY_ = 0.0f;
    gravZ_ = 1.0f;
    snapshot_.axG = 0.0f;
    snapshot_.ayG = 0.0f;
    snapshot_.azG = 1.0f;
    snapshot_.pitchDeg = 0.0f;
    snapshot_.rollDeg = 0.0f;
    snapshot_.yawRateDps = 0.0f;
    snapshot_.isUpsideDown = false;
    filterInitialized_ = true;
    ok = true;
  }

  // Restore previous power state if needed
  if (wasPoweredOff) {
    driver_.sleepPowerOff();
    poweredOff_ = true;
  } else if (wasLowPower) {
    driver_.setLowPowerCycleMode();
    lowPowerMode_ = true;
    sampleIntervalMs_ = SAVER_INTERVAL_MS;
  }

  return ok;
}

void MotionEngine::setLowPowerMode(bool lowRate) {
  lowPowerMode_ = lowRate;
  sampleIntervalMs_ = lowRate ? SAVER_INTERVAL_MS : NORMAL_INTERVAL_MS;

  if (!driver_.isHealthy() && driver_.i2cAddr() == 0) {
    return;
  }

  poweredOff_ = false;
  if (lowRate) {
    (void)driver_.setLowPowerCycleMode();
  } else {
    (void)driver_.setNormalMode();
  }
}

void MotionEngine::prepareMotionWakeInterrupt() {
  persistStepsIfNeeded(millis(), true);

  // Scale wake threshold gently by user motion sensitivity (~28..54 mg)
  const float rawThr = clampf(40.0f * threshScale(), 20.0f, 120.0f);
  const uint8_t thrMg = static_cast<uint8_t>(rawThr + 0.5f);
  constexpr uint8_t WAKE_DUR_MS = 20;

  if (driver_.i2cAddr() != 0) {
    (void)driver_.configureMotionWakeInterrupt(thrMg, WAKE_DUR_MS);
  }
  lowPowerMode_ = true;
  poweredOff_ = false;
  sampleIntervalMs_ = SAVER_INTERVAL_MS;
}

void MotionEngine::powerOff() {
  persistStepsIfNeeded(millis(), true);
  if (driver_.i2cAddr() != 0) {
    (void)driver_.sleepPowerOff();
  }
  poweredOff_ = true;
}

void MotionEngine::setSensitivity(uint8_t level1To5) {
  if (level1To5 < 1) level1To5 = 1;
  if (level1To5 > 5) level1To5 = 5;
  sensitivity_ = level1To5;
  if (storage_ != nullptr) {
    (void)storage_->putU32(NvsNs::SYS, NvsKey::MOTION_SENS, static_cast<uint32_t>(sensitivity_));
  }
}

uint8_t MotionEngine::sensitivity() const {
  return sensitivity_;
}

void MotionEngine::resetDailySteps() {
  snapshot_.stepCount = 0;
  lastPersistedSteps_ = 0;
  stepsDirty_ = false;
  lastStepPersistMs_ = millis();
  if (storage_ != nullptr) {
    (void)storage_->putU32(NvsNs::IMU, KEY_DAILY_STEPS, 0);
  }
}

void MotionEngine::loadPersistedSettings() {
  if (storage_ == nullptr) {
    sensitivity_ = 3;
    snapshot_.stepCount = 0;
    lastPersistedSteps_ = 0;
    return;
  }

  const uint32_t savedSens = storage_->getU32(NvsNs::SYS, NvsKey::MOTION_SENS, 3);
  if (savedSens >= 1 && savedSens <= 5) {
    sensitivity_ = static_cast<uint8_t>(savedSens);
  } else {
    sensitivity_ = 3;
  }

  const uint32_t savedSteps = storage_->getU32(NvsNs::IMU, KEY_DAILY_STEPS, 0);
  snapshot_.stepCount = savedSteps;
  lastPersistedSteps_ = savedSteps;
  stepsDirty_ = false;
}

void MotionEngine::loadCalibration() {
  memset(&cal_, 0, sizeof(cal_));
  cal_.magic = CAL_MAGIC;

  if (storage_ == nullptr) {
    return;
  }

  ImuCalibrationBlob loaded{};
  const size_t n = storage_->getBlob(NvsNs::IMU, NvsKey::IMU_CAL, &loaded, sizeof(loaded));
  if (n != sizeof(loaded) || loaded.magic != CAL_MAGIC) {
    return;
  }
  if (loaded.checksum != computeCalChecksum(loaded)) {
    return;
  }

  // Sanity check finite & physically plausible offsets
  const bool finiteOk = isfinite(loaded.axBiasG) && isfinite(loaded.ayBiasG) &&
                        isfinite(loaded.azBiasG) && isfinite(loaded.gxBiasDps) &&
                        isfinite(loaded.gyBiasDps) && isfinite(loaded.gzBiasDps);
  const bool rangeOk = (fabsf(loaded.axBiasG) <= 2.0f) &&
                       (fabsf(loaded.ayBiasG) <= 2.0f) &&
                       (fabsf(loaded.azBiasG) <= 2.0f) &&
                       (fabsf(loaded.gxBiasDps) <= 150.0f) &&
                       (fabsf(loaded.gyBiasDps) <= 150.0f) &&
                       (fabsf(loaded.gzBiasDps) <= 150.0f);
  if (finiteOk && rangeOk) {
    cal_ = loaded;
  }
}

bool MotionEngine::saveCalibration() {
  if (storage_ == nullptr) {
    return false;
  }
  cal_.magic = CAL_MAGIC;
  cal_.checksum = computeCalChecksum(cal_);
  return storage_->putBlob(NvsNs::IMU, NvsKey::IMU_CAL, &cal_, sizeof(cal_));
}

void MotionEngine::persistStepsIfNeeded(uint32_t nowMs, bool force) {
  if (storage_ == nullptr || !stepsDirty_) {
    return;
  }
  const uint32_t delta = (snapshot_.stepCount >= lastPersistedSteps_)
                             ? (snapshot_.stepCount - lastPersistedSteps_)
                             : STEP_PERSIST_DELTA;
  if (force || delta >= STEP_PERSIST_DELTA || (nowMs - lastStepPersistMs_) >= STEP_PERSIST_MS) {
    if (storage_->putU32(NvsNs::IMU, KEY_DAILY_STEPS, snapshot_.stepCount)) {
      lastPersistedSteps_ = snapshot_.stepCount;
      lastStepPersistMs_ = nowMs;
      stepsDirty_ = false;
    }
  }
}

uint32_t MotionEngine::computeCalChecksum(const ImuCalibrationBlob& blob) {
  // FNV-1a 32-bit hash over magic and the 6 calibration floats (excluding checksum field)
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&blob);
  const size_t len = offsetof(ImuCalibrationBlob, checksum);
  uint32_t h = 2166136261UL;
  for (size_t i = 0; i < len; ++i) {
    h ^= bytes[i];
    h *= 16777619UL;
  }
  return h;
}

float MotionEngine::threshScale() const {
  static constexpr float TABLE[5] = {1.35f, 1.18f, 1.00f, 0.85f, 0.72f};
  const uint8_t idx = (sensitivity_ >= 1 && sensitivity_ <= 5) ? static_cast<uint8_t>(sensitivity_ - 1) : 2;
  return TABLE[idx];
}

uint32_t MotionEngine::cooldownScaled(uint32_t baseMs) const {
  static constexpr float TABLE[5] = {1.20f, 1.10f, 1.00f, 0.92f, 0.85f};
  const uint8_t idx = (sensitivity_ >= 1 && sensitivity_ <= 5) ? static_cast<uint8_t>(sensitivity_ - 1) : 2;
  return static_cast<uint32_t>(static_cast<float>(baseMs) * TABLE[idx]);
}

bool MotionEngine::canEmit(MotionGesture gesture, uint32_t nowMs, uint32_t baseCooldownMs) const {
  const uint8_t idx = static_cast<uint8_t>(gesture);
  if (idx == 0 || idx >= GESTURE_COUNT) {
    return false;
  }
  if (!hasEmitted_[idx]) {
    return true;
  }
  return (nowMs - lastEmitMs_[idx]) >= cooldownScaled(baseCooldownMs);
}

void MotionEngine::emitGesture(MotionGesture gesture, float magnitude, uint32_t nowMs) {
  const uint8_t idx = static_cast<uint8_t>(gesture);
  if (idx == 0 || idx >= GESTURE_COUNT) {
    return;
  }
  lastEmitMs_[idx] = nowMs;
  hasEmitted_[idx] = true;

  if (bus_ == nullptr) {
    return;
  }
  Event ev{};
  ev.type = EventType::MOTION_GESTURE;
  ev.timestampMs = nowMs;
  ev.data.motion.gesture = gesture;
  ev.data.motion.magnitude = magnitude;
  ev.data.motion.timestampMs = nowMs;
  (void)bus_->publish(ev);
}

void MotionEngine::detectStillnessAndHandling(float linAcc, float hpMag, float gyroMag, float az, uint32_t nowMs) {
  const float s = threshScale();
  const bool sampleStill = (linAcc < 0.08f * s) && (hpMag < 0.10f * s) && (gyroMag < 12.0f * s);

  if (sampleStill) {
    if (!stillCandidate_) {
      stillCandidate_ = true;
      stillStartMs_ = nowMs;
    }
    motionStartMs_ = nowMs;

    const uint32_t stillDurMs = nowMs - stillStartMs_;
    if (stillDurMs >= 1500UL) {
      snapshot_.isStill = true;
      if (!wasResting_) {
        wasResting_ = true;
        restPitchDeg_ = pitchDeg_;
        restRollDeg_ = rollDeg_;
      }
      // LONG_STILLNESS after 30 seconds continuous stillness (fires once per rest episode)
      if (!longStillnessFired_ && stillDurMs >= 30000UL &&
          canEmit(MotionGesture::LONG_STILLNESS, nowMs, 60000UL)) {
        longStillnessFired_ = true;
        emitGesture(MotionGesture::LONG_STILLNESS, static_cast<float>(stillDurMs) * 0.001f, nowMs);
      }
    }

    // PUT_DOWN: was actively held/moved, then settles flat & still for >= 900 ms
    if (isHeldActive_ && fabsf(az) > 0.78f && linAcc < 0.07f && gyroMag < 10.0f) {
      if (!flatSettleActive_) {
        flatSettleActive_ = true;
        flatSettleStartMs_ = nowMs;
      } else if ((nowMs - flatSettleStartMs_) >= 900UL &&
                 canEmit(MotionGesture::PUT_DOWN, nowMs, 2000UL)) {
        isHeldActive_ = false;
        flatSettleActive_ = false;
        wasResting_ = true;
        restPitchDeg_ = pitchDeg_;
        restRollDeg_ = rollDeg_;
        emitGesture(MotionGesture::PUT_DOWN, fabsf(az), nowMs);
      }
    } else {
      flatSettleActive_ = false;
    }
  } else {
    stillCandidate_ = false;
    flatSettleActive_ = false;

    const float dPitch = fabsf(pitchDeg_ - restPitchDeg_);
    const float dRoll = fabsf(wrapAngle180(rollDeg_ - restRollDeg_));
    const bool strongMove = (linAcc > 0.18f * s) || (gyroMag > 45.0f * s) || (dPitch > 12.0f) || (dRoll > 12.0f);

    if (strongMove) {
      if (snapshot_.isStill || wasResting_) {
        if ((nowMs - motionStartMs_) >= 60UL) {
          snapshot_.isStill = false;
          longStillnessFired_ = false;
          if (wasResting_ && canEmit(MotionGesture::PICKUP, nowMs, 1500UL)) {
            wasResting_ = false;
            isHeldActive_ = true;
            const float mag = (linAcc > 0.01f) ? linAcc : (gyroMag * 0.01f);
            emitGesture(MotionGesture::PICKUP, mag, nowMs);
          } else {
            wasResting_ = false;
            isHeldActive_ = true;
          }
        }
      } else {
        isHeldActive_ = true;
      }
    } else {
      if ((nowMs - motionStartMs_) >= 150UL) {
        snapshot_.isStill = false;
        longStillnessFired_ = false;
      }
    }
  }
}

void MotionEngine::detectFlip(float azFiltered, uint32_t nowMs) {
  constexpr float FLIP_HYST_G = 0.65f;
  constexpr uint32_t FLIP_HOLD_MS = 350UL;

  const bool wantUpsideDown = (azFiltered < -FLIP_HYST_G);
  const bool wantUpright = (azFiltered > FLIP_HYST_G);

  if (wantUpsideDown && !snapshot_.isUpsideDown) {
    if (!flipCandidateActive_ || !flipCandidateUpsideDown_) {
      flipCandidateActive_ = true;
      flipCandidateUpsideDown_ = true;
      flipCandidateStartMs_ = nowMs;
    } else if ((nowMs - flipCandidateStartMs_) >= FLIP_HOLD_MS) {
      snapshot_.isUpsideDown = true;
      flipCandidateActive_ = false;
      if (canEmit(MotionGesture::FLIP_UPSIDE_DOWN, nowMs, 1000UL)) {
        emitGesture(MotionGesture::FLIP_UPSIDE_DOWN, fabsf(azFiltered), nowMs);
      }
    }
  } else if (wantUpright && snapshot_.isUpsideDown) {
    if (!flipCandidateActive_ || flipCandidateUpsideDown_) {
      flipCandidateActive_ = true;
      flipCandidateUpsideDown_ = false;
      flipCandidateStartMs_ = nowMs;
    } else if ((nowMs - flipCandidateStartMs_) >= FLIP_HOLD_MS) {
      snapshot_.isUpsideDown = false;
      flipCandidateActive_ = false;
      if (canEmit(MotionGesture::FLIP_UPRIGHT, nowMs, 1000UL)) {
        emitGesture(MotionGesture::FLIP_UPRIGHT, azFiltered, nowMs);
      }
    }
  } else {
    flipCandidateActive_ = false;
  }
}

void MotionEngine::detectFreeFall(float accMag, uint32_t nowMs) {
  // Higher sensitivity -> easier to trigger (slightly higher low-g threshold)
  const float lowGThr = clampf(0.35f / threshScale(), 0.22f, 0.48f);
  constexpr uint32_t MIN_FREEFALL_MS = 100UL;

  if (accMag < lowGThr) {
    if (!freeFallActive_) {
      freeFallActive_ = true;
      freeFallStartMs_ = nowMs;
    } else if ((nowMs - freeFallStartMs_) >= MIN_FREEFALL_MS &&
               canEmit(MotionGesture::FREE_FALL, nowMs, 1500UL)) {
      lastHardMotionMs_ = nowMs;
      emitGesture(MotionGesture::FREE_FALL, 1.0f - accMag, nowMs);
      freeFallActive_ = false;
    }
  } else {
    freeFallActive_ = false;
  }
}

void MotionEngine::detectShake(float hpX, float hpY, float hpZ, float hpMag, uint32_t nowMs) {
  const float s = threshScale();
  const float lightThr = 1.15f * s;
  const float hardThr  = 2.35f * s;
  constexpr uint32_t SHAKE_WINDOW_MS  = 650UL;
  constexpr uint32_t MIN_PEAK_GAP_MS  = 80UL;

  // Expire stale shake window
  if (shakeLightPeaks_ > 0 && (nowMs - shakeWindowStartMs_) > SHAKE_WINDOW_MS) {
    shakeLightPeaks_ = 0;
    shakeHardPeaks_ = 0;
    shakeMaxMag_ = 0.0f;
    prevShakeSign_ = 0;
  }

  if (hpMag >= lightThr && (shakeLightPeaks_ == 0 || (nowMs - lastShakePeakMs_) >= MIN_PEAK_GAP_MS)) {
    // Identify dominant axis polarity to confirm alternating back-and-forth motion
    float dom = hpX;
    if (fabsf(hpY) > fabsf(dom)) dom = hpY;
    if (fabsf(hpZ) > fabsf(dom)) dom = hpZ;
    const int8_t curSign = signOf(dom, 0.25f);

    if (shakeLightPeaks_ == 0) {
      shakeWindowStartMs_ = nowMs;
      shakeLightPeaks_ = 1;
      shakeHardPeaks_ = (hpMag >= hardThr) ? 1 : 0;
      shakeMaxMag_ = hpMag;
      prevShakeSign_ = curSign;
      lastShakePeakMs_ = nowMs;
    } else if (curSign != 0 && (curSign != prevShakeSign_ || (nowMs - lastShakePeakMs_) >= 140UL)) {
      ++shakeLightPeaks_;
      if (hpMag >= hardThr) {
        ++shakeHardPeaks_;
      }
      if (hpMag > shakeMaxMag_) {
        shakeMaxMag_ = hpMag;
      }
      prevShakeSign_ = curSign;
      lastShakePeakMs_ = nowMs;
    }
  }

  if (shakeLightPeaks_ >= 3) {
    if ((shakeHardPeaks_ >= 2 || shakeMaxMag_ >= hardThr) &&
        canEmit(MotionGesture::SHAKE_HARD, nowMs, 1200UL)) {
      lastHardMotionMs_ = nowMs;
      emitGesture(MotionGesture::SHAKE_HARD, shakeMaxMag_, nowMs);
      shakeLightPeaks_ = 0;
      shakeHardPeaks_ = 0;
      shakeMaxMag_ = 0.0f;
      prevShakeSign_ = 0;
    } else if (shakeHardPeaks_ == 0 && shakeMaxMag_ < hardThr &&
               canEmit(MotionGesture::SHAKE_LIGHT, nowMs, 1000UL)) {
      lastHardMotionMs_ = nowMs;
      emitGesture(MotionGesture::SHAKE_LIGHT, shakeMaxMag_, nowMs);
      shakeLightPeaks_ = 0;
      shakeHardPeaks_ = 0;
      shakeMaxMag_ = 0.0f;
      prevShakeSign_ = 0;
    }
  }
}

void MotionEngine::detectSpin(float gz, float dt, uint32_t nowMs) {
  if (driver_.isLowPowerCycle()) {
    spinAccumDeg_ = 0.0f;
    spinFastTiming_ = false;
    spinLowTiming_ = false;
    return;
  }

  const float s = threshScale();
  const float minRateDps = 130.0f * s;
  const float fastRateDps = 220.0f * s;
  const float targetDeg = clampf(150.0f * s, 110.0f, 220.0f);
  const float absGz = fabsf(gz);

  if (absGz >= minRateDps) {
    spinLowTiming_ = false;
    // Reset accumulated angle if spin direction reverses sharply
    if ((spinAccumDeg_ > 10.0f && gz < 0.0f) || (spinAccumDeg_ < -10.0f && gz > 0.0f)) {
      spinAccumDeg_ = 0.0f;
      spinFastTiming_ = false;
    }
    spinAccumDeg_ += gz * dt;

    if (absGz >= fastRateDps) {
      if (!spinFastTiming_) {
        spinFastTiming_ = true;
        spinFastStartMs_ = nowMs;
      }
    } else {
      spinFastTiming_ = false;
    }

    const bool angleReached = (fabsf(spinAccumDeg_) >= targetDeg);
    const bool fastSustained = spinFastTiming_ && ((nowMs - spinFastStartMs_) >= 280UL);

    if ((angleReached || fastSustained) && canEmit(MotionGesture::SPIN, nowMs, 1200UL)) {
      emitGesture(MotionGesture::SPIN, absGz, nowMs);
      spinAccumDeg_ = 0.0f;
      spinFastTiming_ = false;
    }
  } else {
    spinFastTiming_ = false;
    if (absGz < 40.0f) {
      if (!spinLowTiming_) {
        spinLowTiming_ = true;
        spinLowStartMs_ = nowMs;
      } else if ((nowMs - spinLowStartMs_) >= 180UL) {
        spinAccumDeg_ = 0.0f;
      }
    }
  }
}

void MotionEngine::detectTap(float jerk, float hpMag, float gyroMag, uint32_t nowMs) {
  // Suppress tap detection briefly after vigorous motion (shake/jump/free-fall)
  if (lastHardMotionMs_ != 0 && (nowMs - lastHardMotionMs_) < 400UL) {
    tapState_ = TapState::IDLE;
    return;
  }

  const float s = threshScale();
  const float tapJerkThr = 0.65f * s;
  const float tapSecondThr = 0.58f * s;
  const float maxGyroDps = 125.0f * s;
  const bool sharpImpulse = (jerk >= tapJerkThr || hpMag >= (0.78f * s)) && (gyroMag < maxGyroDps);

  switch (tapState_) {
    case TapState::IDLE:
      if (sharpImpulse) {
        firstTapMs_ = nowMs;
        firstTapMag_ = (jerk > hpMag) ? jerk : hpMag;
        tapState_ = TapState::SETTLE_FIRST;
      }
      break;

    case TapState::SETTLE_FIRST: {
      const uint32_t dtTap = nowMs - firstTapMs_;
      if (gyroMag >= maxGyroDps * 1.3f) {
        // Rotational maneuver, not a crisp body tap
        tapState_ = TapState::IDLE;
      } else if (dtTap >= 60UL && hpMag < (0.40f * s)) {
        // Impulse decayed cleanly; now wait for possible second tap
        tapState_ = TapState::WAIT_SECOND;
      } else if (dtTap > 160UL) {
        // Sustained vibration (not a sharp tap)
        tapState_ = TapState::IDLE;
      }
      break;
    }

    case TapState::WAIT_SECOND: {
      const uint32_t dtTap = nowMs - firstTapMs_;
      const bool secondImpulse = (jerk >= tapSecondThr || hpMag >= (0.70f * s)) && (gyroMag < maxGyroDps);
      if (dtTap >= 120UL && dtTap <= 420UL && secondImpulse) {
        const float mag = (jerk > firstTapMag_) ? jerk : firstTapMag_;
        tapState_ = TapState::IDLE;
        if (canEmit(MotionGesture::BODY_TAP_DOUBLE, nowMs, 500UL)) {
          emitGesture(MotionGesture::BODY_TAP_DOUBLE, mag, nowMs);
        }
      } else if (dtTap > 420UL) {
        tapState_ = TapState::IDLE;
        if (canEmit(MotionGesture::BODY_TAP_SINGLE, nowMs, 350UL)) {
          emitGesture(MotionGesture::BODY_TAP_SINGLE, firstTapMag_, nowMs);
        }
      }
      break;
    }
  }
}

void MotionEngine::detectGentleRock(float linAcc, float gx, float gy, uint32_t nowMs) {
  const float s = threshScale();
  // Violent linear acceleration disqualifies gentle rocking
  if (linAcc > 0.40f * s || shakeLightPeaks_ >= 2) {
    rockCycles_ = 0;
    rockLastDir_ = 0;
    return;
  }

  // Choose primary rocking axis (roll or pitch)
  const float rate = (fabsf(gx) >= fabsf(gy)) ? gx : gy;
  const float angle = (fabsf(gx) >= fabsf(gy)) ? rollDeg_ : pitchDeg_;

  // In LP cycle mode gyros are 0, so track angle excursion directly
  int8_t dir = 0;
  if (!driver_.isLowPowerCycle()) {
    const float rateMin = 18.0f * s;
    const float rateMax = 135.0f;
    if (fabsf(rate) > rateMax) {
      rockCycles_ = 0;
      rockLastDir_ = 0;
      return;
    }
    dir = signOf(rate, rateMin);
  } else {
    // Low-power fallback: derive sign from angle deviation relative to neutral
    dir = signOf(angle, 12.0f * s);
  }

  if (rockCycles_ > 0 && (nowMs - rockLastTurnMs_) > 1600UL) {
    rockCycles_ = 0;
    rockLastDir_ = 0;
  }

  if (dir != 0) {
    if (rockLastDir_ == 0) {
      rockLastDir_ = dir;
      rockLastTurnMs_ = nowMs;
      rockMinAngle_ = angle;
      rockMaxAngle_ = angle;
      rockCycles_ = 1;
    } else if (dir != rockLastDir_) {
      const uint32_t halfPeriodMs = nowMs - rockLastTurnMs_;
      const float swingDeg = fabsf(rockMaxAngle_ - rockMinAngle_);
      if (halfPeriodMs >= 280UL && halfPeriodMs <= 1450UL &&
          swingDeg >= (10.0f * s) && swingDeg <= 75.0f) {
        ++rockCycles_;
        rockPeakAngle_ = swingDeg;
        rockLastDir_ = dir;
        rockLastTurnMs_ = nowMs;
        rockMinAngle_ = angle;
        rockMaxAngle_ = angle;
      } else {
        rockLastDir_ = dir;
        rockLastTurnMs_ = nowMs;
        rockMinAngle_ = angle;
        rockMaxAngle_ = angle;
        rockCycles_ = 1;
      }
    } else {
      if (angle < rockMinAngle_) rockMinAngle_ = angle;
      if (angle > rockMaxAngle_) rockMaxAngle_ = angle;
    }
  }

  if (rockCycles_ >= 4 && canEmit(MotionGesture::GENTLE_ROCK, nowMs, 2500UL)) {
    emitGesture(MotionGesture::GENTLE_ROCK, rockPeakAngle_, nowMs);
    rockCycles_ = 0;
    rockLastDir_ = 0;
  }
}

void MotionEngine::detectJump(float accMag, float az, uint32_t nowMs) {
  if (shakeLightPeaks_ >= 2) {
    jumpLaunchArmed_ = false;
    return;
  }

  const float s = threshScale();
  const float launchThr = 1.75f * s;
  const float unloadThr = clampf(0.75f / s, 0.55f, 0.85f);

  if (!jumpLaunchArmed_) {
    if (accMag >= launchThr && az >= (1.30f * s)) {
      jumpLaunchArmed_ = true;
      jumpLaunchMs_ = nowMs;
      jumpPeakMag_ = accMag;
    }
  } else {
    if (accMag > jumpPeakMag_) {
      jumpPeakMag_ = accMag;
    }
    const uint32_t dtJump = nowMs - jumpLaunchMs_;
    if (dtJump >= 40UL && dtJump <= 380UL && accMag <= unloadThr) {
      jumpLaunchArmed_ = false;
      if (canEmit(MotionGesture::JUMP, nowMs, 650UL)) {
        lastHardMotionMs_ = nowMs;
        emitGesture(MotionGesture::JUMP, jumpPeakMag_, nowMs);
      }
    } else if (dtJump > 380UL) {
      jumpLaunchArmed_ = false;
    }
  }
}

void MotionEngine::detectStep(float accMag, float hpMag, uint32_t nowMs) {
  // Update slow running baseline magnitude (~1.0g)
  const float meanAlpha = lowPowerMode_ ? 0.12f : 0.04f;
  stepMeanMag_ += meanAlpha * (accMag - stepMeanMag_);

  // Suppress false steps during shakes, free-fall, or inverted orientation
  if (freeFallActive_ || snapshot_.isUpsideDown || hpMag > 2.4f || shakeLightPeaks_ >= 2) {
    stepAbovePeak_ = false;
    return;
  }

  const float s = threshScale();
  const float peakThr = clampf(0.20f * s, 0.14f, 0.35f);
  const float valleyThr = -clampf(0.11f * s, 0.07f, 0.18f);
  const float dyn = accMag - stepMeanMag_;

  if (dyn < valleyThr) {
    stepSawValley_ = true;
  }

  if (dyn >= peakThr && stepSawValley_) {
    if (!stepAbovePeak_) {
      stepAbovePeak_ = true;
      stepCurPeak_ = dyn;
    } else if (dyn > stepCurPeak_) {
      stepCurPeak_ = dyn;
    }
  } else if (stepAbovePeak_ && dyn < (peakThr * 0.5f)) {
    // Completed a peak-to-fall transition
    stepAbovePeak_ = false;
    stepSawValley_ = false;

    const uint32_t intervalMs = nowMs - lastStepCandidateMs_;
    if (lastStepCandidateMs_ == 0 || intervalMs > 2000UL) {
      // First candidate step in a new walking bout
      stepCadenceStreak_ = 1;
      lastStepCandidateMs_ = nowMs;
    } else if (intervalMs >= 260UL && intervalMs <= 1800UL) {
      // Valid walking/jogging cadence (0.55 Hz .. 3.8 Hz)
      lastStepCandidateMs_ = nowMs;
      if (stepCadenceStreak_ < 255) {
        ++stepCadenceStreak_;
      }
      if (stepCadenceStreak_ >= 2 && canEmit(MotionGesture::STEP_INCREMENT, nowMs, 240UL)) {
        ++snapshot_.stepCount;
        stepsDirty_ = true;
        emitGesture(MotionGesture::STEP_INCREMENT, stepCurPeak_, nowMs);
      }
    }
  }
}
