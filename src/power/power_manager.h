#pragma once

#include <stdint.h>
#include <esp_sleep.h>

#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/motion_events.h"
#include "contracts/power_api.h"
#include "contracts/renderer.h"
#include "battery_monitor.h"

// Orchestrates battery polling, power-tier transitions, FPS throttling,
// ESP32-C3 light/deep sleep entry (strictly GPIO0..5 Active-HIGH wake),
// and the low-power CRITICAL-battery clock peek boot hook.
//
// Recommended main.cpp setup() hook for CRITICAL / HIBERNATE battery:
//   power.init();
//   timekeeper.initFromRtc();
//   renderer.init();
//   if (power.tier() == PowerTier::HIBERNATE) {
//     power.enterDeepSleep(/*allowMotionWake=*/false, /*timerWakeSec=*/0);
//   }
//   if (power.wokeFromTouchInCritical() || power.tier() == PowerTier::CRITICAL) {
//     // Shows 4s dim clock + battery peek, then returns to deep sleep unless
//     // a charger is plugged in during the peek window.
//     power.handleCriticalBootPeek(&renderer, &timekeeper, CRIT_PEEK_MS);
//   }
class PowerManager : public IPowerService {
public:
  static constexpr uint8_t TARGET_FPS_CRITICAL = 10;

  PowerManager(IEventBus* bus, IMotionService* motion);

  void init() override;
  void update(uint32_t nowMs) override;
  BatterySnapshot battery() const override;
  PowerTier tier() const override;
  uint8_t targetFps() const override;
  void setRadioLoadHint(bool highLoad) override;
  void enterLightSleep(uint32_t ms) override;
  void enterDeepSleep(bool allowMotionWake, uint32_t timerWakeSec) override;

  // Boot-time wakeup inspection helpers for main.cpp
  esp_sleep_wakeup_cause_t wakeupCause() const { return wakeupCause_; }
  uint64_t gpioWakeStatus() const { return gpioWakeStatus_; }
  bool wokeFromTouch() const;
  bool wokeFromMotion() const;
  bool wokeFromTouchInCritical() const;

  // Renders a minimal dim clock + battery status frame using renderer->width()/height().
  void renderCriticalPeekScreen(IRenderer& renderer, const ITimeService* timeService) const;

  // Boot-time CRITICAL peek handler (call from setup() before radios/pet/scenes).
  // Displays time + battery for peekDurationMs using low-power light-sleep slices.
  // If battery remains CRITICAL/HIBERNATE at the end of the peek, turns OLED off,
  // powers down MPU6050, and re-enters touch-only deep sleep (does not return).
  // Returns early to caller only if charging/recovery exits CRITICAL tier.
  void handleCriticalBootPeek(IRenderer* renderer,
                              ITimeService* timeService,
                              uint32_t peekDurationMs = CRIT_PEEK_MS);

  const BatteryMonitor& monitor() const { return monitor_; }

private:
  void publishTierChanged(PowerTier newTier, PowerTier prevTier, uint32_t nowMs);

  IEventBus*               bus_;
  IMotionService*          motion_;
  BatteryMonitor           monitor_;
  PowerTier                lastPublishedTier_;
  esp_sleep_wakeup_cause_t wakeupCause_;
  uint64_t                 gpioWakeStatus_;
};
