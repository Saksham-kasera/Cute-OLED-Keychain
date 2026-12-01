#pragma once
#include <stdint.h>

enum class PowerTier : uint8_t {
  NORMAL = 0,    // > 30%
  SAVER,         // 16..30%
  CRITICAL,      // <= 15% (deep-sleep clock peek only; exit >20% or charging)
  HIBERNATE      // <= 3% or <= 3.30V (save NVS, goodbye, deepest sleep)
};

struct BatterySnapshot {
  uint16_t voltageMv;
  uint8_t  percent;
  bool     chargingSuspected;
  PowerTier tier;
};

struct TimeSnapshot {
  int64_t  epochSec;
  int32_t  tzOffsetSec;
  int16_t  driftPpm;
  bool     timeValid;      // false => show "NEED SYNC"
};

class IPowerService {
public:
  virtual ~IPowerService() = default;
  virtual void init() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual BatterySnapshot battery() const = 0;
  virtual PowerTier tier() const = 0;
  virtual uint8_t targetFps() const = 0;
  virtual void setRadioLoadHint(bool highLoad) = 0;
  virtual void enterLightSleep(uint32_t ms) = 0;
  virtual void enterDeepSleep(bool allowMotionWake, uint32_t timerWakeSec) = 0;
};

class ITimeService {
public:
  virtual ~ITimeService() = default;
  virtual void initFromRtc() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual TimeSnapshot now() const = 0;
  virtual void applyNtpSync(int64_t ntpEpochSec) = 0;
  virtual void setTimezoneOffset(int32_t offsetSec) = 0;
  virtual void setAlarm(uint8_t hour, uint8_t minute, bool enabled) = 0;
  virtual void getAlarm(uint8_t& hour, uint8_t& minute, bool& enabled) const = 0;
  virtual bool isNightTime() const = 0;
};
