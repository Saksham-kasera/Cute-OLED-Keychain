#pragma once

#include <stdint.h>
#include "contracts/config.h"
#include "contracts/power_api.h"

// Reads 1S LiPo voltage via GPIO0 (ADC1_CH0) through a 1:1 resistor divider.
// Polled at a fixed 2000 ms interval (never per-frame) with 8x oversampling,
// EMA smoothing, radio load-sag compensation, 12-point OCV LUT, charging
// detection, and hysteretic PowerTier transitions.
class BatteryMonitor {
public:
  // Hardware & algorithm tuning constants
  static constexpr uint32_t POLL_INTERVAL_MS        = 2000UL;
  static constexpr uint8_t  ADC_SAMPLE_COUNT        = 8;
  static constexpr float    EMA_ALPHA               = 0.25f;
  // [ASSUMED — verify with meter] Typical 1S LiPo internal resistance sag under
  // ESP32-C3 Wi-Fi/BLE TX burst (~150-250 mA across 300-500 mOhm cell+wiring).
  static constexpr uint16_t LOAD_SAG_COMP_MV        = 80;
  // Charging detection thresholds [ASSUMED — verify with TP4056 / charger IC]
  static constexpr uint16_t CHARGING_HIGH_MV        = 4220;
  static constexpr int16_t  CHARGING_RISE_STEP_MV   = 25;   // Rapid rise in one 2s poll
  static constexpr int16_t  CHARGING_RISE_WINDOW_MV = 45;   // Cumulative rise over 3 polls (6s)
  static constexpr int16_t  CHARGING_DROP_CLEAR_MV  = 25;   // Drop below recent peak clears suspected charge
  static constexpr uint32_t LOAD_RELEASE_GUARD_MS   = 4500UL;

  BatteryMonitor();

  void init();

  // Non-blocking periodic poll (wrap-safe millis()). Returns true when a fresh
  // ADC measurement was taken and snapshot updated.
  bool update(uint32_t nowMs);

  // Takes an immediate 8-sample calibrated ADC burst and updates state.
  void sampleNow(uint32_t nowMs);

  void setRadioLoadHint(bool highLoad);
  bool radioLoadHint() const { return highLoad_; }

  BatterySnapshot snapshot() const { return snapshot_; }
  PowerTier tier() const { return snapshot_.tier; }

  // 12-point 1S LiPo resting OCV lookup table (4200 mV = 100% .. 3300 mV = 0%).
  static uint8_t voltageToPercent(uint16_t mv);

private:
  uint16_t readRawBatteryMv() const;
  void updateChargingDetection(uint16_t rawMv, uint32_t nowMs);
  PowerTier evaluateTier(uint16_t effectiveMv, uint8_t pct, bool charging) const;

  BatterySnapshot snapshot_;
  float           filteredRawMv_;
  uint16_t        prevRawMv_;
  uint16_t        windowMvHistory_[3];
  uint8_t         historyCount_;
  uint16_t        chargePeakMv_;
  uint32_t        lastPollMs_;
  uint32_t        lastLoadReleaseMs_;
  bool            highLoad_;
  bool            initialized_;
};
