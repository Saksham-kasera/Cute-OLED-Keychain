#include "power_manager.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <cstdio>

// ESP32-C3 deep-sleep GPIO wakeup ONLY supports RTC-capable GPIO0..GPIO5.
static_assert(PIN_TOUCH_L >= 0 && PIN_TOUCH_L <= 5,
              "PIN_TOUCH_L must be in ESP32-C3 deep-sleep wake range GPIO0..5");
static_assert(PIN_TOUCH_R >= 0 && PIN_TOUCH_R <= 5,
              "PIN_TOUCH_R must be in ESP32-C3 deep-sleep wake range GPIO0..5");
static_assert(PIN_MPU_INT >= 0 && PIN_MPU_INT <= 5,
              "PIN_MPU_INT must be in ESP32-C3 deep-sleep wake range GPIO0..5");

namespace {

constexpr uint64_t kTouchWakeMask =
    (1ULL << PIN_TOUCH_L) | (1ULL << PIN_TOUCH_R);
constexpr uint64_t kMotionWakeMask = (1ULL << PIN_MPU_INT);
constexpr uint32_t kPeekSliceMs    = 250UL;
constexpr uint8_t  kPeekBrightness = 48;

void configureActiveHighWakePin(int pin) {
  const gpio_num_t gpio = static_cast<gpio_num_t>(pin);
  gpio_set_direction(gpio, GPIO_MODE_INPUT);
  gpio_pullup_dis(gpio);
  gpio_pulldown_en(gpio);
}

} // namespace

PowerManager::PowerManager(IEventBus* bus, IMotionService* motion)
    : bus_(bus),
      motion_(motion),
      monitor_(),
      lastPublishedTier_(PowerTier::NORMAL),
      wakeupCause_(ESP_SLEEP_WAKEUP_UNDEFINED),
      gpioWakeStatus_(0) {}

void PowerManager::init() {
  wakeupCause_ = esp_sleep_get_wakeup_cause();
  gpioWakeStatus_ = (wakeupCause_ == ESP_SLEEP_WAKEUP_GPIO)
                        ? esp_sleep_get_gpio_wakeup_status()
                        : 0ULL;

  monitor_.init();
  lastPublishedTier_ = monitor_.tier();
}

void PowerManager::update(uint32_t nowMs) {
  if (!monitor_.update(nowMs)) {
    return;
  }

  const PowerTier currentTier = monitor_.tier();
  if (currentTier != lastPublishedTier_) {
    const PowerTier prevTier = lastPublishedTier_;
    lastPublishedTier_ = currentTier;
    publishTierChanged(currentTier, prevTier, nowMs);
  }
}

BatterySnapshot PowerManager::battery() const {
  return monitor_.snapshot();
}

PowerTier PowerManager::tier() const {
  return monitor_.tier();
}

uint8_t PowerManager::targetFps() const {
  switch (monitor_.tier()) {
    case PowerTier::NORMAL:
      return TARGET_FPS_NORMAL;
    case PowerTier::SAVER:
      return TARGET_FPS_SAVER;
    case PowerTier::CRITICAL:
    case PowerTier::HIBERNATE:
    default:
      return TARGET_FPS_CRITICAL;
  }
}

void PowerManager::setRadioLoadHint(bool highLoad) {
  monitor_.setRadioLoadHint(highLoad);
}

void PowerManager::enterLightSleep(uint32_t ms) {
  if (ms == 0) {
    return;
  }

  const uint64_t sleepUs = static_cast<uint64_t>(ms) * 1000ULL;
  esp_sleep_enable_timer_wakeup(sleepUs);
  esp_light_sleep_start();
  // Clear timer wakeup source after return so it does not linger unexpectedly.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
}

void PowerManager::enterDeepSleep(bool allowMotionWake, uint32_t timerWakeSec) {
  // Reset any prior wakeup configuration before arming fresh deep-sleep sources.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);

  // Prepare or power down MPU6050 before arming wake bitmask.
  if (motion_ != nullptr) {
    if (allowMotionWake) {
      motion_->prepareMotionWakeInterrupt();
    } else {
      motion_->powerOff();
    }
  }

  // Unified Active-HIGH RTC wake bitmask using ONLY confirmed GPIO0..5 pins.
  configureActiveHighWakePin(PIN_TOUCH_L);
  configureActiveHighWakePin(PIN_TOUCH_R);

  uint64_t wakeMask = kTouchWakeMask;
  if (allowMotionWake) {
    configureActiveHighWakePin(PIN_MPU_INT);
    wakeMask |= kMotionWakeMask;
  }

  // Verified ESP32-C3 API in ESP-IDF 4.4.7
  esp_deep_sleep_enable_gpio_wakeup(wakeMask, ESP_GPIO_WAKEUP_GPIO_HIGH);

  if (timerWakeSec > 0) {
    esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(timerWakeSec) * 1000000ULL);
  }

  esp_deep_sleep_start();
}

bool PowerManager::wokeFromTouch() const {
  return (wakeupCause_ == ESP_SLEEP_WAKEUP_GPIO) &&
         ((gpioWakeStatus_ & kTouchWakeMask) != 0ULL);
}

bool PowerManager::wokeFromMotion() const {
  return (wakeupCause_ == ESP_SLEEP_WAKEUP_GPIO) &&
         ((gpioWakeStatus_ & kMotionWakeMask) != 0ULL);
}

bool PowerManager::wokeFromTouchInCritical() const {
  return (monitor_.tier() == PowerTier::CRITICAL) && wokeFromTouch();
}

void PowerManager::renderCriticalPeekScreen(IRenderer& renderer,
                                            const ITimeService* timeService) const {
  const int16_t w = renderer.width();
  const int16_t h = renderer.height();
  const BatterySnapshot bat = monitor_.snapshot();

  renderer.setDisplayPower(true);
  renderer.setBrightness(kPeekBrightness);
  renderer.clear(Color::OFF);

  // Header
  renderer.drawTextCentered(2, bat.chargingSuspected ? "CHARGING..." : "LOW BATTERY", 1, Color::ON);

  // Center clock readout (scale 2 if time valid, otherwise "NEED SYNC")
  char timeBuf[16];
  if (timeService != nullptr) {
    const TimeSnapshot ts = timeService->now();
    if (ts.timeValid) {
      int64_t localSec = ts.epochSec + static_cast<int64_t>(ts.tzOffsetSec);
      int64_t secOfDay = localSec % 86400LL;
      if (secOfDay < 0) {
        secOfDay += 86400LL;
      }
      const uint8_t hh = static_cast<uint8_t>(secOfDay / 3600LL);
      const uint8_t mm = static_cast<uint8_t>((secOfDay % 3600LL) / 60LL);
      std::snprintf(timeBuf, sizeof(timeBuf), "%02u:%02u",
                    static_cast<unsigned>(hh), static_cast<unsigned>(mm));
      const int16_t clockY = static_cast<int16_t>((h / 2) - 12);
      renderer.drawTextCentered(clockY, timeBuf, 2, Color::ON);
    } else {
      const int16_t clockY = static_cast<int16_t>((h / 2) - 6);
      renderer.drawTextCentered(clockY, "NEED SYNC", 1, Color::ON);
    }
  } else {
    const int16_t clockY = static_cast<int16_t>((h / 2) - 6);
    renderer.drawTextCentered(clockY, "NEED SYNC", 1, Color::ON);
  }

  // Compact battery bar near bottom
  const int16_t barW = static_cast<int16_t>((w * 5) / 16);
  const int16_t barH = 8;
  const int16_t barX = static_cast<int16_t>((w - barW) / 2);
  const int16_t barY = static_cast<int16_t>(h - 21);
  renderer.drawRect(barX, barY, barW, barH, Color::ON);
  renderer.fillRect(static_cast<int16_t>(barX + barW),
                    static_cast<int16_t>(barY + 2), 2, 4, Color::ON);

  const int16_t innerMaxW = static_cast<int16_t>(barW - 4);
  if (innerMaxW > 0 && bat.percent > 0) {
    int16_t fillW = static_cast<int16_t>((static_cast<int32_t>(innerMaxW) * bat.percent) / 100);
    if (fillW < 1) {
      fillW = 1;
    }
    renderer.fillRect(static_cast<int16_t>(barX + 2),
                      static_cast<int16_t>(barY + 2),
                      fillW, static_cast<int16_t>(barH - 4), Color::ON);
  }

  // Voltage + percentage line at bottom
  char batBuf[24];
  const unsigned volts = bat.voltageMv / 1000U;
  const unsigned centi = (bat.voltageMv % 1000U) / 10U;
  std::snprintf(batBuf, sizeof(batBuf), "%u%%  %u.%02uV",
                static_cast<unsigned>(bat.percent), volts, centi);
  renderer.drawTextCentered(static_cast<int16_t>(h - 10), batBuf, 1, Color::ON);

  renderer.present();
}

void PowerManager::handleCriticalBootPeek(IRenderer* renderer,
                                          ITimeService* timeService,
                                          uint32_t peekDurationMs) {
  if (peekDurationMs == 0) {
    peekDurationMs = CRIT_PEEK_MS;
  }

  if (renderer != nullptr) {
    renderCriticalPeekScreen(*renderer, timeService);
  }

  uint32_t elapsedMs = 0;
  while (elapsedMs < peekDurationMs) {
    const uint32_t remaining = peekDurationMs - elapsedMs;
    const uint32_t slice = (remaining < kPeekSliceMs) ? remaining : kPeekSliceMs;
    enterLightSleep(slice);
    elapsedMs += slice;
    yield();

    // Re-sample battery periodically during the peek in case USB power was attached.
    if (monitor_.update(millis())) {
      const PowerTier currentTier = monitor_.tier();
      if (currentTier != PowerTier::CRITICAL && currentTier != PowerTier::HIBERNATE) {
        // Charger connected or battery recovered: exit peek and resume normal boot.
        if (currentTier != lastPublishedTier_) {
          const PowerTier prev = lastPublishedTier_;
          lastPublishedTier_ = currentTier;
          publishTierChanged(currentTier, prev, millis());
        }
        return;
      }
      if (renderer != nullptr) {
        renderCriticalPeekScreen(*renderer, timeService);
      }
    }
  }

  // Still CRITICAL or HIBERNATE: shut down display and return to touch-only deep sleep.
  if (renderer != nullptr) {
    renderer->clear(Color::OFF);
    renderer->present();
    renderer->setDisplayPower(false);
  }

  enterDeepSleep(/*allowMotionWake=*/false, /*timerWakeSec=*/0);
}

void PowerManager::publishTierChanged(PowerTier newTier, PowerTier prevTier, uint32_t nowMs) {
  if (bus_ == nullptr) {
    return;
  }

  const BatterySnapshot snap = monitor_.snapshot();
  Event ev{};
  ev.type = EventType::POWER_TIER_CHANGED;
  ev.timestampMs = nowMs;
  ev.data.u8[0] = static_cast<uint8_t>(newTier);
  ev.data.u8[1] = static_cast<uint8_t>(prevTier);
  ev.data.u8[2] = snap.percent;
  ev.data.u8[3] = snap.chargingSuspected ? 1 : 0;
  bus_->publish(ev);
}
