#include "battery_monitor.h"

#include <Arduino.h>
#include <stddef.h>

namespace {

struct OcvPoint {
  uint16_t mv;
  uint8_t  pct;
};

// 12-point 1S LiPo resting OCV discharge curve (4200 mV = 100% down to 3300 mV = 0%).
// [ASSUMED — generic 3.7V pouch LiPo OCV table; verify against actual keychain cell]
constexpr OcvPoint kLipoOcvTable[12] = {
  {4200, 100},
  {4130,  95},
  {4060,  88},
  {3980,  78},
  {3900,  66},
  {3830,  52},
  {3780,  40},
  {3730,  28},
  {3680,  18},
  {3600,  10},
  {3480,   4},
  {3300,   0}
};

constexpr size_t kOcvTableLen = sizeof(kLipoOcvTable) / sizeof(kLipoOcvTable[0]);

// Raw scaled battery voltage below 2600 mV (< 1300 mV at GPIO0 with 1:1 divider)
// indicates SW1 is OFF on USB-only bench power (Safety Warning W2) or floating/unwired
// divider (a live 1S LiPo powering ESP32-C3 cannot be below 2.60 V due to DW01A/LDO cutoff).
constexpr uint16_t kUsbBenchMaxMv = 2600;

} // namespace

BatteryMonitor::BatteryMonitor()
    : snapshot_{VBAT_MAX_MV, 100, false, PowerTier::NORMAL},
      filteredRawMv_(static_cast<float>(VBAT_MAX_MV)),
      prevRawMv_(VBAT_MAX_MV),
      windowMvHistory_{VBAT_MAX_MV, VBAT_MAX_MV, VBAT_MAX_MV},
      historyCount_(0),
      chargePeakMv_(0),
      lastPollMs_(0),
      lastLoadReleaseMs_(0),
      highLoad_(false),
      initialized_(false) {}

void BatteryMonitor::init() {
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_VBAT_ADC, ADC_11db);

  initialized_ = false;
  historyCount_ = 0;
  chargePeakMv_ = 0;
  snapshot_.chargingSuspected = false;

  sampleNow(millis());
}

bool BatteryMonitor::update(uint32_t nowMs) {
  if (!initialized_) {
    sampleNow(nowMs);
    return true;
  }

  // Wrap-safe elapsed time check (2000 ms poll period; never poll every frame).
  if (static_cast<uint32_t>(nowMs - lastPollMs_) < POLL_INTERVAL_MS) {
    return false;
  }

  sampleNow(nowMs);
  return true;
}

void BatteryMonitor::sampleNow(uint32_t nowMs) {
  lastPollMs_ = nowMs;

  const uint16_t rawSampleMv = readRawBatteryMv();

  // USB-bench / SW1-OFF detection (F-01): when divider reads < 500 mV (< 250 mV at
  // GPIO0), treat as USB-only bench power so CRITICAL/HIBERNATE deep sleep never fires.
  if (rawSampleMv < kUsbBenchMaxMv) {
    filteredRawMv_              = static_cast<float>(rawSampleMv);
    prevRawMv_                  = rawSampleMv;
    windowMvHistory_[0]         = rawSampleMv;
    windowMvHistory_[1]         = rawSampleMv;
    windowMvHistory_[2]         = rawSampleMv;
    historyCount_               = 1;
    chargePeakMv_               = rawSampleMv;
    snapshot_.voltageMv         = rawSampleMv;
    snapshot_.percent           = 100;
    snapshot_.chargingSuspected = true;
    snapshot_.tier              = PowerTier::NORMAL;
    initialized_                = true;
    return;
  }

  if (!initialized_ || prevRawMv_ < kUsbBenchMaxMv) {
    filteredRawMv_ = static_cast<float>(rawSampleMv);
    prevRawMv_ = rawSampleMv;
    windowMvHistory_[0] = rawSampleMv;
    windowMvHistory_[1] = rawSampleMv;
    windowMvHistory_[2] = rawSampleMv;
    historyCount_ = 1;
    chargePeakMv_ = rawSampleMv;
    snapshot_.chargingSuspected = false;
  } else {
    filteredRawMv_ = (EMA_ALPHA * static_cast<float>(rawSampleMv)) +
                     ((1.0f - EMA_ALPHA) * filteredRawMv_);
  }

  const uint16_t smoothedRawMv = static_cast<uint16_t>(filteredRawMv_ + 0.5f);

  // Evaluate charging on uncompensated voltage so toggling radio load hint
  // never falsely triggers chargingSuspected.
  updateChargingDetection(smoothedRawMv, nowMs);

  // Apply Wi-Fi/BLE load-sag compensation when radio load hint is active.
  uint32_t compensatedMv = smoothedRawMv;
  if (highLoad_) {
    compensatedMv += LOAD_SAG_COMP_MV;
  }
  if (compensatedMv > 6000UL) {
    compensatedMv = 6000UL;
  }
  const uint16_t effectiveMv = static_cast<uint16_t>(compensatedMv);

  const uint8_t pct = voltageToPercent(effectiveMv);
  const PowerTier newTier = evaluateTier(effectiveMv, pct, snapshot_.chargingSuspected);

  snapshot_.voltageMv = effectiveMv;
  snapshot_.percent   = pct;
  snapshot_.tier      = newTier;

  prevRawMv_ = smoothedRawMv;
  initialized_ = true;
}

void BatteryMonitor::setRadioLoadHint(bool highLoad) {
  if (highLoad_ && !highLoad) {
    // Remember when a high-load burst ended so natural voltage rebound is not
    // misclassified as USB charger insertion.
    lastLoadReleaseMs_ = millis();
  }
  highLoad_ = highLoad;
}

uint16_t BatteryMonitor::readRawBatteryMv() const {
  uint32_t sumPinMv = 0;
  for (uint8_t i = 0; i < ADC_SAMPLE_COUNT; ++i) {
    sumPinMv += analogReadMilliVolts(PIN_VBAT_ADC);
  }
  const float avgPinMv = static_cast<float>(sumPinMv) / static_cast<float>(ADC_SAMPLE_COUNT);
  const float vbatMv = avgPinMv * VBAT_DIVIDER_RATIO;
  if (vbatMv <= 0.0f) {
    return 0;
  }
  if (vbatMv >= 6000.0f) {
    return 6000;
  }
  return static_cast<uint16_t>(vbatMv + 0.5f);
}

void BatteryMonitor::updateChargingDetection(uint16_t rawMv, uint32_t nowMs) {
  // Shift 3-sample (~6 s) rolling history
  const uint16_t oldestMv = windowMvHistory_[0];
  windowMvHistory_[0] = windowMvHistory_[1];
  windowMvHistory_[1] = windowMvHistory_[2];
  windowMvHistory_[2] = rawMv;
  if (historyCount_ < 3) {
    ++historyCount_;
  }

  // Absolute high-voltage threshold (above resting full-charge OCV)
  if (rawMv >= CHARGING_HIGH_MV) {
    snapshot_.chargingSuspected = true;
    if (rawMv > chargePeakMv_) {
      chargePeakMv_ = rawMv;
    }
    return;
  }

  // Ignore brief voltage rebound right after a Wi-Fi/BLE TX burst ends
  const bool inLoadReboundGuard =
      (!highLoad_) && (lastLoadReleaseMs_ != 0) &&
      (static_cast<uint32_t>(nowMs - lastLoadReleaseMs_) < LOAD_RELEASE_GUARD_MS);

  if (initialized_ && !inLoadReboundGuard) {
    const int32_t stepDeltaMv = static_cast<int32_t>(rawMv) - static_cast<int32_t>(prevRawMv_);
    const int32_t windowDeltaMv =
        (historyCount_ >= 3) ? (static_cast<int32_t>(rawMv) - static_cast<int32_t>(oldestMv)) : 0;

    if (stepDeltaMv >= CHARGING_RISE_STEP_MV || windowDeltaMv >= CHARGING_RISE_WINDOW_MV) {
      snapshot_.chargingSuspected = true;
      chargePeakMv_ = rawMv;
      return;
    }
  }

  if (snapshot_.chargingSuspected) {
    if (rawMv > chargePeakMv_) {
      chargePeakMv_ = rawMv;
    } else if (static_cast<int32_t>(chargePeakMv_) - static_cast<int32_t>(rawMv) >=
               CHARGING_DROP_CLEAR_MV) {
      // Sustained decline below peak indicates charger unplugged
      snapshot_.chargingSuspected = false;
      chargePeakMv_ = rawMv;
    }
  }
}

PowerTier BatteryMonitor::evaluateTier(uint16_t effectiveMv, uint8_t pct, bool charging) const {
  // Safety-first hibernate check (unless charger is actively connected)
  if (!charging && (pct <= BAT_PCT_HIBERNATE || effectiveMv <= VBAT_HIBERNATE_MV)) {
    return PowerTier::HIBERNATE;
  }

  // Initial boot evaluation (no hysteresis prior state yet)
  if (!initialized_) {
    if (!charging && pct <= BAT_PCT_CRIT_ENTER) {
      return PowerTier::CRITICAL;
    }
    if (pct <= BAT_PCT_SAVER_ENTER) {
      return PowerTier::SAVER;
    }
    return PowerTier::NORMAL;
  }

  const PowerTier current = snapshot_.tier;

  switch (current) {
    case PowerTier::NORMAL:
      if (!charging && pct <= BAT_PCT_CRIT_ENTER) {
        return PowerTier::CRITICAL;
      }
      if (pct <= BAT_PCT_SAVER_ENTER) {
        return PowerTier::SAVER;
      }
      return PowerTier::NORMAL;

    case PowerTier::SAVER:
      if (!charging && pct <= BAT_PCT_CRIT_ENTER) {
        return PowerTier::CRITICAL;
      }
      if (pct >= BAT_PCT_SAVER_EXIT) {
        return PowerTier::NORMAL;
      }
      return PowerTier::SAVER;

    case PowerTier::CRITICAL:
      // Exit CRITICAL when >= 20% OR charging suspected
      if (charging || pct >= BAT_PCT_CRIT_EXIT) {
        return (pct >= BAT_PCT_SAVER_EXIT) ? PowerTier::NORMAL : PowerTier::SAVER;
      }
      return PowerTier::CRITICAL;

    case PowerTier::HIBERNATE:
      if (charging || (pct >= BAT_PCT_CRIT_EXIT && effectiveMv > (VBAT_HIBERNATE_MV + 150))) {
        return (pct >= BAT_PCT_SAVER_EXIT) ? PowerTier::NORMAL : PowerTier::SAVER;
      }
      return PowerTier::HIBERNATE;
  }

  return PowerTier::NORMAL;
}

uint8_t BatteryMonitor::voltageToPercent(uint16_t mv) {
  if (mv >= kLipoOcvTable[0].mv) {
    return kLipoOcvTable[0].pct; // 100%
  }
  if (mv <= kLipoOcvTable[kOcvTableLen - 1].mv) {
    return kLipoOcvTable[kOcvTableLen - 1].pct; // 0%
  }

  for (size_t i = 0; i < kOcvTableLen - 1; ++i) {
    const OcvPoint& hi = kLipoOcvTable[i];
    const OcvPoint& lo = kLipoOcvTable[i + 1];
    if (mv <= hi.mv && mv >= lo.mv) {
      const uint32_t spanMv  = static_cast<uint32_t>(hi.mv - lo.mv);
      const uint32_t spanPct = static_cast<uint32_t>(hi.pct - lo.pct);
      const uint32_t posMv   = static_cast<uint32_t>(mv - lo.mv);
      const uint32_t interp  = lo.pct + ((posMv * spanPct + (spanMv / 2UL)) / spanMv);
      return static_cast<uint8_t>(interp > 100UL ? 100UL : interp);
    }
  }

  return 0;
}
