#pragma once

#include <stdint.h>
#include "contracts/event_bus.h"
#include "contracts/power_api.h"
#include "contracts/storage_api.h"

// Deep-sleep-persistent RTC timekeeper for ESP32-C3 (internal 150 kHz RC oscillator).
//
// HARDWARE ACCURACY NOTE:
// The ESP32-C3 Super Mini has no external 32.768 kHz crystal (ENABLE_EXT_RTC == 0).
// Its internal RC slow clock typically exhibits +/-5% drift (+/-50,000 ppm) across
// temperature and voltage [ASSUMED — verify per board].
// RtcTimekeeper mitigates this by:
//   1. Persisting sync anchor state in RTC_DATA_ATTR slow RAM across deep sleep.
//   2. Measuring actual RTC elapsed error on subsequent NTP syncs (>= 10 min apart)
//      and learning a board-specific driftPpm correction clamped to [-50000, +50000]
//      ppm, persisted in NVS (NvsKey::DRIFT_PPM).
//   3. Reporting timeValid = false ("NEED SYNC") after cold boot / power loss.
class RtcTimekeeper : public ITimeService {
public:
  static constexpr int32_t  DRIFT_PPM_MIN           = -50000;
  static constexpr int32_t  DRIFT_PPM_MAX           =  50000;
  static constexpr int32_t  DRIFT_OUTLIER_MAX_PPM   = 100000; // Reject >10% anomalous jumps
  static constexpr int64_t  MIN_DRIFT_LEARN_SEC     = 600;    // >= 10 minutes between NTP syncs
  static constexpr int64_t  MIN_VALID_EPOCH_SEC     = 1700000000LL; // Nov 2023 sanity floor
  static constexpr int32_t  TZ_OFFSET_MIN_SEC       = -43200; // UTC-12:00
  static constexpr int32_t  TZ_OFFSET_MAX_SEC       =  50400; // UTC+14:00
  static constexpr uint32_t ALARM_POLL_INTERVAL_MS  = 500UL;

  RtcTimekeeper(IEventBus* bus, IStorageService* storage);

  void initFromRtc() override;
  void update(uint32_t nowMs) override;
  TimeSnapshot now() const override;
  void applyNtpSync(int64_t ntpEpochSec) override;
  void setTimezoneOffset(int32_t offsetSec) override;
  void setAlarm(uint8_t hour, uint8_t minute, bool enabled) override;
  void getAlarm(uint8_t& hour, uint8_t& minute, bool& enabled) const override;
  bool isNightTime() const override;

  // Full-range [-50000, +50000] ppm accessor (TimeSnapshot::driftPpm is int16_t).
  int32_t driftPpmFull() const;

private:
  static int32_t clampDriftPpm(int64_t ppm);
  static uint32_t packAlarm(uint8_t hour, uint8_t minute, bool enabled);
  static void unpackAlarm(uint32_t packed, uint8_t& hour, uint8_t& minute, bool& enabled);

  IEventBus*       bus_;
  IStorageService* storage_;
  int32_t          tzOffsetSec_;
  uint8_t          alarmHour_;
  uint8_t          alarmMinute_;
  bool             alarmEnabled_;
  uint32_t         lastUpdateMs_;
};
