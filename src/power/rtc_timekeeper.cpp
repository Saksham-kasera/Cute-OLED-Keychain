#include "rtc_timekeeper.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <sys/time.h>
#include <climits>

#include "contracts/nvs_keys.h"

namespace {

constexpr uint32_t kRtcPersistMagic = 0x50455454UL; // "PETT"

// Stored in ESP32-C3 RTC slow memory so sync anchor and drift compensation
// survive deep sleep cycles. Cleared on power-on / brownout cold boot.
struct RtcPersistState {
  uint32_t magic;
  int64_t  baseEpochSec;          // Raw gettimeofday() sec captured at last NTP sync
  int64_t  lastNtpEpochSec;       // True UTC epoch sec from last NTP sync
  int64_t  lastSyncBootUptimeUs;  // esp_timer_get_time() at sync, or -1 after deep sleep wake
  int32_t  driftPpm;              // Learned RC drift compensation [-50000, +50000] ppm
  int64_t  lastAlarmMinuteIndex;  // Deduplicates ALARM_TRIGGERED to once per calendar minute
  uint8_t  timeValid;             // 1 = synced & valid, 0 = cold boot / "NEED SYNC"
  uint8_t  reserved[3];
};

RTC_DATA_ATTR RtcPersistState s_rtc = {
  0UL,
  0LL,
  0LL,
  -1LL,
  0,
  -1LL,
  0,
  {0, 0, 0}
};

} // namespace

RtcTimekeeper::RtcTimekeeper(IEventBus* bus, IStorageService* storage)
    : bus_(bus),
      storage_(storage),
      tzOffsetSec_(0),
      alarmHour_(0),
      alarmMinute_(0),
      alarmEnabled_(false),
      lastUpdateMs_(0) {}

void RtcTimekeeper::initFromRtc() {
  int32_t storedDriftPpm = 0;

  if (storage_ != nullptr) {
    const int32_t tz = storage_->getI32(NvsNs::SYS, NvsKey::TZ_OFFSET, 0);
    if (tz < TZ_OFFSET_MIN_SEC) {
      tzOffsetSec_ = TZ_OFFSET_MIN_SEC;
    } else if (tz > TZ_OFFSET_MAX_SEC) {
      tzOffsetSec_ = TZ_OFFSET_MAX_SEC;
    } else {
      tzOffsetSec_ = tz;
    }

    storedDriftPpm = clampDriftPpm(storage_->getI32(NvsNs::SYS, NvsKey::DRIFT_PPM, 0));

    const uint32_t packedAlarm = storage_->getU32(NvsNs::SYS, NvsKey::ALARM_PACK, 0);
    unpackAlarm(packedAlarm, alarmHour_, alarmMinute_, alarmEnabled_);
  }

  const esp_reset_reason_t resetReason = esp_reset_reason();
  const bool rtcSurvivedReset =
      (resetReason == ESP_RST_DEEPSLEEP) || (resetReason == ESP_RST_SW);

  struct timeval tv{};
  gettimeofday(&tv, nullptr);
  const int64_t rawRtcSec = static_cast<int64_t>(tv.tv_sec);

  const bool rtcStructValid =
      rtcSurvivedReset &&
      (s_rtc.magic == kRtcPersistMagic) &&
      (s_rtc.timeValid != 0) &&
      (s_rtc.lastNtpEpochSec >= MIN_VALID_EPOCH_SEC) &&
      (s_rtc.baseEpochSec >= MIN_VALID_EPOCH_SEC) &&
      (rawRtcSec >= s_rtc.baseEpochSec);

  if (rtcStructValid) {
    // Deep sleep or software reset preserved RTC slow memory and wall clock.
    // esp_timer_get_time() restarted at 0 on boot, so mark same-boot uptime invalid
    // and rely on gettimeofday() + learned driftPpm until the next NTP sync.
    s_rtc.lastSyncBootUptimeUs = -1LL;
    s_rtc.driftPpm = clampDriftPpm(s_rtc.driftPpm);
    if (s_rtc.driftPpm == 0 && storedDriftPpm != 0) {
      s_rtc.driftPpm = storedDriftPpm;
    }
  } else {
    // Cold boot, power loss, brownout, or corrupted RTC RAM => require fresh NTP sync.
    s_rtc.magic                = kRtcPersistMagic;
    s_rtc.baseEpochSec         = 0LL;
    s_rtc.lastNtpEpochSec      = 0LL;
    s_rtc.lastSyncBootUptimeUs = -1LL;
    s_rtc.driftPpm             = storedDriftPpm; // Retain board's learned drift from NVS
    s_rtc.lastAlarmMinuteIndex = -1LL;
    s_rtc.timeValid            = 0;
  }

  lastUpdateMs_ = millis();
}

void RtcTimekeeper::update(uint32_t nowMs) {
  // Wrap-safe periodic check (avoid calling gettimeofday() on every 30 FPS frame).
  if (static_cast<uint32_t>(nowMs - lastUpdateMs_) < ALARM_POLL_INTERVAL_MS) {
    return;
  }
  lastUpdateMs_ = nowMs;

  if (!alarmEnabled_ || s_rtc.magic != kRtcPersistMagic || s_rtc.timeValid == 0) {
    return;
  }

  const TimeSnapshot snap = now();
  if (!snap.timeValid) {
    return;
  }

  const int64_t localEpoch = snap.epochSec + static_cast<int64_t>(tzOffsetSec_);
  int64_t secOfDay = localEpoch % 86400LL;
  if (secOfDay < 0) {
    secOfDay += 86400LL;
  }

  const uint8_t localHour = static_cast<uint8_t>(secOfDay / 3600LL);
  const uint8_t localMin  = static_cast<uint8_t>((secOfDay % 3600LL) / 60LL);

  // Euclidean floor division by 60 gives a unique monotonic minute index.
  int64_t minuteIndex = localEpoch / 60LL;
  if (localEpoch < 0 && (localEpoch % 60LL) != 0) {
    --minuteIndex;
  }

  if (localHour == alarmHour_ && localMin == alarmMinute_ &&
      minuteIndex != s_rtc.lastAlarmMinuteIndex) {
    s_rtc.lastAlarmMinuteIndex = minuteIndex;

    if (bus_ != nullptr) {
      Event ev{};
      ev.type = EventType::ALARM_TRIGGERED;
      ev.timestampMs = nowMs;
      ev.data.u8[0] = alarmHour_;
      ev.data.u8[1] = alarmMinute_;
      bus_->publish(ev);
    }
  }
}

TimeSnapshot RtcTimekeeper::now() const {
  TimeSnapshot snap{};
  snap.tzOffsetSec = tzOffsetSec_;

  // TimeSnapshot::driftPpm is int16_t in contract; saturate cleanly without wrap.
  if (s_rtc.driftPpm > INT16_MAX) {
    snap.driftPpm = INT16_MAX;
  } else if (s_rtc.driftPpm < INT16_MIN) {
    snap.driftPpm = INT16_MIN;
  } else {
    snap.driftPpm = static_cast<int16_t>(s_rtc.driftPpm);
  }

  if (s_rtc.magic != kRtcPersistMagic || s_rtc.timeValid == 0) {
    snap.epochSec  = 0;
    snap.timeValid = false;
    return snap;
  }

  int64_t computedEpoch = s_rtc.lastNtpEpochSec;

  if (s_rtc.lastSyncBootUptimeUs >= 0) {
    // Same boot as last NTP sync: esp_timer uses 40 MHz XTAL (~+/-20 ppm).
    const int64_t nowUs = esp_timer_get_time();
    if (nowUs >= s_rtc.lastSyncBootUptimeUs) {
      computedEpoch = s_rtc.lastNtpEpochSec +
                      ((nowUs - s_rtc.lastSyncBootUptimeUs) / 1000000LL);
    }
  } else {
    // Crossed one or more deep sleep cycles: use RTC-backed gettimeofday()
    // with learned internal RC driftPpm compensation.
    struct timeval tv{};
    gettimeofday(&tv, nullptr);
    int64_t rawElapsedSec = static_cast<int64_t>(tv.tv_sec) - s_rtc.baseEpochSec;
    if (rawElapsedSec < 0) {
      rawElapsedSec = 0;
    }

    const int64_t scaled = rawElapsedSec * static_cast<int64_t>(s_rtc.driftPpm);
    const int64_t corrSec = (scaled >= 0) ? ((scaled + 500000LL) / 1000000LL)
                                          : ((scaled - 500000LL) / 1000000LL);
    computedEpoch = s_rtc.lastNtpEpochSec + rawElapsedSec + corrSec;
  }

  snap.epochSec  = computedEpoch;
  snap.timeValid = true;
  return snap;
}

void RtcTimekeeper::applyNtpSync(int64_t ntpEpochSec) {
  if (ntpEpochSec < MIN_VALID_EPOCH_SEC) {
    return;
  }

  struct timeval tvBefore{};
  gettimeofday(&tvBefore, nullptr);
  const int64_t rawRtcNowSec = static_cast<int64_t>(tvBefore.tv_sec);

  // Learn internal RC oscillator drift when a subsequent NTP sync arrives
  // at least 10 minutes (600 s) after the previous sync anchor.
  if (s_rtc.magic == kRtcPersistMagic &&
      s_rtc.timeValid != 0 &&
      s_rtc.lastNtpEpochSec >= MIN_VALID_EPOCH_SEC &&
      s_rtc.baseEpochSec >= MIN_VALID_EPOCH_SEC) {
    const int64_t rawElapsedSec  = rawRtcNowSec - s_rtc.baseEpochSec;
    const int64_t trueElapsedSec = ntpEpochSec - s_rtc.lastNtpEpochSec;

    if (rawElapsedSec >= MIN_DRIFT_LEARN_SEC && trueElapsedSec >= MIN_DRIFT_LEARN_SEC) {
      const int64_t errorSec    = trueElapsedSec - rawElapsedSec;
      const int64_t measuredPpm = (errorSec * 1000000LL) / rawElapsedSec;

      if (measuredPpm >= -DRIFT_OUTLIER_MAX_PPM && measuredPpm <= DRIFT_OUTLIER_MAX_PPM) {
        const int32_t clampedMeasured = clampDriftPpm(measuredPpm);
        if (s_rtc.driftPpm == 0) {
          s_rtc.driftPpm = clampedMeasured;
        } else {
          // 50/50 smoothing damps NTP network jitter while converging in 2-3 syncs.
          s_rtc.driftPpm = clampDriftPpm(
              (static_cast<int64_t>(s_rtc.driftPpm) + static_cast<int64_t>(clampedMeasured)) / 2LL);
        }

        if (storage_ != nullptr) {
          storage_->putI32(NvsNs::SYS, NvsKey::DRIFT_PPM, s_rtc.driftPpm);
        }
      }
    }
  }

  // Re-anchor system wall clock (backed by RTC slow clock across deep sleep).
  struct timeval tvNew{};
  tvNew.tv_sec  = static_cast<time_t>(ntpEpochSec);
  tvNew.tv_usec = 0;
  settimeofday(&tvNew, nullptr);

  s_rtc.magic                = kRtcPersistMagic;
  s_rtc.baseEpochSec         = ntpEpochSec;
  s_rtc.lastNtpEpochSec      = ntpEpochSec;
  s_rtc.lastSyncBootUptimeUs = esp_timer_get_time();
  s_rtc.timeValid            = 1;

  if (bus_ != nullptr) {
    Event ev{};
    ev.type = EventType::TIME_SYNCED;
    ev.timestampMs = millis();
    ev.data.u32[0] = static_cast<uint32_t>(ntpEpochSec & 0xFFFFFFFFLL);
    ev.data.u32[1] = static_cast<uint32_t>(s_rtc.driftPpm);
    bus_->publish(ev);
  }
}

void RtcTimekeeper::setTimezoneOffset(int32_t offsetSec) {
  if (offsetSec < TZ_OFFSET_MIN_SEC) {
    offsetSec = TZ_OFFSET_MIN_SEC;
  } else if (offsetSec > TZ_OFFSET_MAX_SEC) {
    offsetSec = TZ_OFFSET_MAX_SEC;
  }

  tzOffsetSec_ = offsetSec;
  if (storage_ != nullptr) {
    storage_->putI32(NvsNs::SYS, NvsKey::TZ_OFFSET, tzOffsetSec_);
  }
}

void RtcTimekeeper::setAlarm(uint8_t hour, uint8_t minute, bool enabled) {
  hour   = static_cast<uint8_t>(hour % 24U);
  minute = static_cast<uint8_t>(minute % 60U);

  if (hour != alarmHour_ || minute != alarmMinute_ || enabled != alarmEnabled_) {
    // Allow a newly configured alarm for the current/upcoming minute to trigger.
    s_rtc.lastAlarmMinuteIndex = -1LL;
  }

  alarmHour_    = hour;
  alarmMinute_  = minute;
  alarmEnabled_ = enabled;

  if (storage_ != nullptr) {
    storage_->putU32(NvsNs::SYS, NvsKey::ALARM_PACK,
                     packAlarm(alarmHour_, alarmMinute_, alarmEnabled_));
  }
}

void RtcTimekeeper::getAlarm(uint8_t& hour, uint8_t& minute, bool& enabled) const {
  hour    = alarmHour_;
  minute  = alarmMinute_;
  enabled = alarmEnabled_;
}

bool RtcTimekeeper::isNightTime() const {
  const TimeSnapshot snap = now();
  if (!snap.timeValid) {
    return false;
  }

  const int64_t localEpoch = snap.epochSec + static_cast<int64_t>(tzOffsetSec_);
  int64_t secOfDay = localEpoch % 86400LL;
  if (secOfDay < 0) {
    secOfDay += 86400LL;
  }
  const uint8_t localHour = static_cast<uint8_t>(secOfDay / 3600LL);
  // Night window: 22:00 - 06:59 local time
  return (localHour >= 22U) || (localHour <= 6U);
}

int32_t RtcTimekeeper::driftPpmFull() const {
  return s_rtc.driftPpm;
}

int32_t RtcTimekeeper::clampDriftPpm(int64_t ppm) {
  if (ppm < DRIFT_PPM_MIN) {
    return DRIFT_PPM_MIN;
  }
  if (ppm > DRIFT_PPM_MAX) {
    return DRIFT_PPM_MAX;
  }
  return static_cast<int32_t>(ppm);
}

uint32_t RtcTimekeeper::packAlarm(uint8_t hour, uint8_t minute, bool enabled) {
  return (enabled ? (1UL << 16) : 0UL) |
         (static_cast<uint32_t>(hour & 0xFFU) << 8) |
         static_cast<uint32_t>(minute & 0xFFU);
}

void RtcTimekeeper::unpackAlarm(uint32_t packed, uint8_t& hour, uint8_t& minute, bool& enabled) {
  const uint8_t h = static_cast<uint8_t>((packed >> 8) & 0xFFU);
  const uint8_t m = static_cast<uint8_t>(packed & 0xFFU);
  const bool en   = ((packed >> 16) & 0x1UL) != 0UL;

  if (h < 24U && m < 60U) {
    hour    = h;
    minute  = m;
    enabled = en;
  } else {
    hour    = 0;
    minute  = 0;
    enabled = false;
  }
}
