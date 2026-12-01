#include <Arduino.h>
#include <Wire.h>
#include <esp_task_wdt.h>
#include <stdio.h>

#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include "contracts/scene.h"

// Core services & scenes
#include "core/custom_gallery_scene.h"
#include "core/event_bus.h"
#include "core/input_engine.h"
#include "core/renderer_sh1106.h"
#include "core/scene_manager.h"
#include "core/settings_scene.h"
#include "core/storage_nvs.h"

// Motion
#include "motion/motion_engine.h"

// Pet
#include "pet/pet_scene.h"
#include "pet/pet_state.h"

// Games
#include "games/game_hub_scene.h"
#include "games/game_registry.h"

// Widgets
#include "widgets/clock_scene.h"
#include "widgets/motion_widgets.h"
#include "widgets/utility_widgets.h"
#include "widgets/weather_widget.h"

// Power & Time
#include "power/power_manager.h"
#include "power/rtc_timekeeper.h"

// Networking & Notifications
#include "net/notification_service.h"
#include "net/wifi_scheduler.h"

// Social & BLE
#include "social/ble_hub.h"
#include "social/espnow_social.h"
#include "social/music_scene.h"

// Web Dashboard
#include "web/web_dashboard.h"

namespace {

// ============================================================================
// Constants & Tuning
// ============================================================================
constexpr const char* kFirmwareVersion       = "MochiPet v1.0";
constexpr uint16_t    kUsbBenchVoltageMaxMv  = 2600U;    // <2600 mV => floating/unwired VBAT divider (USB bench)
constexpr uint8_t     kDefaultBrightness     = 207U;
constexpr uint8_t     kDefaultTouchSens      = 3U;
constexpr uint8_t     kDefaultMotionSens     = 3U;
constexpr uint8_t     kSaverMaxBrightness    = 96U;
constexpr uint8_t     kDimMaxBrightness      = 36U;
constexpr uint8_t     kMinBrightness         = 16U;
constexpr uint32_t    kAutoDimTimeoutMs      = 30000UL;  // Dim after 30 s idle (when battery <= 60%)
constexpr uint32_t    kInactivitySleepMs     = 90000UL;  // Sleep after 90 s idle (when battery <= 60%)
constexpr uint8_t     kAlwaysOnMinBatPct     = 60U;      // Never time out screen when battery > 60%
constexpr uint32_t    kPocketLockSleepMs     = 5000UL;   // Sleep 5 s after pocket lock toast
constexpr uint32_t    kShutdownBannerMs      = 1600UL;   // Non-blocking goodbye banner
constexpr uint32_t    kMaxFrameDtMs          = 150UL;

// ============================================================================
// Zero-cost Audio Sink (ENABLE_BUZZER == 0 in v1)
// ============================================================================
class NullAudioSink final : public IAudioSink {
public:
  void play(SoundEffect fx) override { (void)fx; }
  void update(uint32_t nowMs) override { (void)nowMs; }
};

// ============================================================================
// USB-Bench-Safe IPowerService Proxy
// Passes through 100% verbatim on real LiPo battery (>= 500 mV).
// When voltageMv < 500 mV (USB bench without VBAT divider wired), reports
// NORMAL tier / 100% / chargingSuspected so Wi-Fi, BLE, ESP-NOW, Pet mood,
// and 30 FPS rendering stay usable during USB bench testing.
// ============================================================================
class BenchSafePowerProxy final : public IPowerService {
public:
  explicit BenchSafePowerProxy(PowerManager* raw) : raw_(raw) {}

  bool isUsbBench() const {
    return raw_ != nullptr && raw_->battery().voltageMv < kUsbBenchVoltageMaxMv;
  }

  void init() override {
    if (raw_) raw_->init();
  }

  void update(uint32_t nowMs) override {
    if (raw_) raw_->update(nowMs);
  }

  BatterySnapshot battery() const override {
    if (!raw_) {
      return BatterySnapshot{0, 100, true, PowerTier::NORMAL};
    }
    BatterySnapshot snap = raw_->battery();
    if (snap.voltageMv < kUsbBenchVoltageMaxMv) {
      snap.percent = 100;
      snap.chargingSuspected = true;
      snap.tier = PowerTier::NORMAL;
    }
    return snap;
  }

  PowerTier tier() const override {
    if (!raw_ || isUsbBench()) {
      return PowerTier::NORMAL;
    }
    return raw_->tier();
  }

  uint8_t targetFps() const override {
    if (!raw_ || isUsbBench()) {
      return TARGET_FPS_NORMAL;
    }
    return raw_->targetFps();
  }

  void setRadioLoadHint(bool highLoad) override {
    if (raw_) raw_->setRadioLoadHint(highLoad);
  }

  void enterLightSleep(uint32_t ms) override {
    if (raw_) raw_->enterLightSleep(ms);
  }

  void enterDeepSleep(bool allowMotionWake, uint32_t timerWakeSec) override {
    if (raw_) raw_->enterDeepSleep(allowMotionWake, timerWakeSec);
  }

private:
  PowerManager* raw_;
};

// ============================================================================
// Concrete Services & Scene Instances
// ============================================================================
NullAudioSink        g_audio;
EventBus             g_bus;
StorageNvs           g_storage;
RendererSH1106       g_renderer(OLED_I2C_ADDR);
InputEngine          g_input(&g_bus);
MotionEngine         g_motion(&g_bus, &g_storage, &Wire);
PetStateStore        g_pet(&g_storage);
PowerManager         g_powerRaw(&g_bus, &g_motion);
BenchSafePowerProxy  g_power(&g_powerRaw);
RtcTimekeeper        g_timekeeper(&g_bus, &g_storage);
NotificationService  g_notifs(&g_bus, &g_storage, &g_pet);
WifiScheduler        g_wifi(&g_bus, &g_storage, &g_timekeeper, &g_power, &g_notifs);
BleHub               g_ble(&g_bus, &g_wifi, &g_notifs);
EspNowSocial         g_espnow(&g_bus, &g_wifi);
SceneManager         g_sceneManager; // Built-in: APP_LAUNCHER + NOTIFICATIONS_INBOX
GameRegistry         g_gameRegistry;

SystemContext        g_ctx{};
WebDashboard         g_webDashboard(&g_ctx);

// Remaining 11 scenes (total 13 SceneId slots)
PetScene             g_petScene;
ActiveGameScene      g_activeGameScene(&g_gameRegistry);
GameHubScene         g_gameHubScene(&g_gameRegistry, &g_activeGameScene);
ClockScene           g_clockScene;
WeatherScene         g_weatherScene;
UtilityWidgetsScene  g_utilityScene;
MotionWidgetsScene   g_motionScene;
MusicScene           g_musicScene;
SocialEspNowScene    g_socialScene;
CustomGalleryScene   g_galleryScene;
SettingsScene        g_settingsScene;

// ============================================================================
// Runtime Power / Display / Idle State
// ============================================================================
enum class ShutdownMode : uint8_t {
  NONE = 0,
  CRITICAL_SLEEP,
  HIBERNATE_SLEEP
};

uint8_t      g_userBrightness   = kDefaultBrightness;
PowerTier    g_appliedTier      = PowerTier::NORMAL;
bool         g_displayAwake     = true;
bool         g_displayDimmed    = false;
uint32_t     g_lastActivityMs   = 0;
uint32_t     g_lastFrameMs      = 0;
ShutdownMode g_shutdownMode     = ShutdownMode::NONE;
uint32_t     g_shutdownStartMs  = 0;

// ============================================================================
// WifiScheduler -> WebDashboard HTTP Server Callbacks
// ============================================================================
void webHttpStart(void* ctx) {
  if (ctx != nullptr) {
    static_cast<WebDashboard*>(ctx)->begin();
  }
}

void webHttpTick(void* ctx) {
  if (ctx != nullptr) {
    static_cast<WebDashboard*>(ctx)->handleClient();
  }
}

void webHttpStop(void* ctx) {
  if (ctx != nullptr) {
    static_cast<WebDashboard*>(ctx)->stop();
  }
}

// ============================================================================
// Power, Radio & Display Helpers
// ============================================================================
uint8_t effectiveActiveBrightness() {
  uint8_t target = g_userBrightness;
  if (g_appliedTier == PowerTier::SAVER && target > kSaverMaxBrightness) {
    target = kSaverMaxBrightness;
  }
  if (target < kMinBrightness) {
    target = kMinBrightness;
  }
  return target;
}

uint8_t dimmedBrightness() {
  uint8_t target = static_cast<uint8_t>(g_userBrightness / 4U);
  if (target > kDimMaxBrightness) {
    target = kDimMaxBrightness;
  }
  if (target < kMinBrightness) {
    target = kMinBrightness;
  }
  return target;
}

void stopAllRadios() {
  if (g_ble.isRunning()) {
    g_ble.stop();
  }
  if (g_espnow.isRunning()) {
    g_espnow.stop();
  }
  g_wifi.stopWifi();
}

void wakeDisplayAndResetIdle(uint32_t nowMs) {
  g_lastActivityMs = nowMs;
  if (!g_displayAwake) {
    g_renderer.setDisplayPower(true);
    g_displayAwake = true;
  }
  if (g_displayDimmed) {
    g_displayDimmed = false;
    g_renderer.setBrightness(effectiveActiveBrightness());
  }
}

bool isSleepInhibited() {
  const RadioMode rm = g_wifi.radioMode();
  if (rm == RadioMode::DASHBOARD_AP || rm == RadioMode::WIFI_BURST) {
    return true;
  }
  if (g_sceneManager.currentSceneId() == SceneId::ACTIVE_GAME) {
    return true;
  }
  if (g_ble.isConnected() || g_espnow.isRunning()) {
    return true;
  }
  if (g_notifs.hasActivePopup()) {
    return true;
  }
  return false;
}

void beginLowBatteryShutdown(ShutdownMode mode, uint32_t nowMs) {
  if (g_shutdownMode != ShutdownMode::NONE) {
    return;
  }
  g_shutdownMode = mode;
  g_shutdownStartMs = nowMs;

  stopAllRadios();
  g_pet.saveIfDirty();

  g_renderer.setDisplayPower(true);
  g_renderer.setBrightness(64);
  g_renderer.clear(Color::OFF);
  const int16_t h = g_renderer.height();
  if (mode == ShutdownMode::HIBERNATE_SLEEP) {
    g_renderer.drawTextCentered(static_cast<int16_t>(h / 2 - 14), "BATTERY EMPTY", 1, Color::ON);
    g_renderer.drawTextCentered(static_cast<int16_t>(h / 2 - 2),  "Saved. Goodbye!", 1, Color::ON);
    g_renderer.drawTextCentered(static_cast<int16_t>(h / 2 + 10), "Charge to wake", 1, Color::ON);
  } else {
    g_renderer.drawTextCentered(static_cast<int16_t>(h / 2 - 10), "LOW BATTERY", 1, Color::ON);
    g_renderer.drawTextCentered(static_cast<int16_t>(h / 2 + 4),  "Touch for clock", 1, Color::ON);
  }
  g_renderer.present();
}

void applyPowerTierPolicy(uint32_t nowMs) {
  // Never hibernate or enter critical deep sleep on USB bench (no divider wired)
  if (g_power.isUsbBench()) {
    if (g_appliedTier != PowerTier::NORMAL) {
      g_appliedTier = PowerTier::NORMAL;
      g_motion.setLowPowerMode(false);
      if (g_displayAwake && !g_displayDimmed) {
        g_renderer.setBrightness(effectiveActiveBrightness());
      }
    }
    return;
  }

  const BatterySnapshot rawBat = g_powerRaw.battery();
  const PowerTier tier = rawBat.tier;

  if (tier == PowerTier::HIBERNATE && !rawBat.chargingSuspected) {
    beginLowBatteryShutdown(ShutdownMode::HIBERNATE_SLEEP, nowMs);
    return;
  }

  if (tier == PowerTier::CRITICAL && !rawBat.chargingSuspected) {
    beginLowBatteryShutdown(ShutdownMode::CRITICAL_SLEEP, nowMs);
    return;
  }

  if (tier != g_appliedTier) {
    g_appliedTier = tier;
    if (tier == PowerTier::SAVER) {
      g_motion.setLowPowerMode(true);
      if (g_displayAwake && !g_displayDimmed) {
        g_renderer.setBrightness(effectiveActiveBrightness());
      }
      g_sceneManager.showToast("POWER SAVER", 1600);
    } else if (tier == PowerTier::NORMAL) {
      g_motion.setLowPowerMode(false);
      if (g_displayAwake && !g_displayDimmed) {
        g_renderer.setBrightness(effectiveActiveBrightness());
      }
    }
  }
}

void updateIdleAndSleep(uint32_t nowMs) {
  if (g_shutdownMode != ShutdownMode::NONE) {
    return;
  }

  // Track user brightness changes from SettingsScene / WebDashboard when active & undimmed
  if (g_displayAwake && !g_displayDimmed && g_appliedTier == PowerTier::NORMAL) {
    g_userBrightness = g_renderer.brightness();
  }

  const bool pocketLocked = g_input.isPocketLocked();
  const bool keepAlwaysOn = (!pocketLocked && g_power.battery().percent > kAlwaysOnMinBatPct);

  if (isSleepInhibited() || keepAlwaysOn) {
    g_lastActivityMs = nowMs;
    if (!g_displayAwake) {
      g_renderer.setDisplayPower(true);
      g_displayAwake = true;
    }
    if (g_displayDimmed) {
      g_displayDimmed = false;
      g_renderer.setBrightness(effectiveActiveBrightness());
    }
    return;
  }

  const uint32_t idleMs = static_cast<uint32_t>(nowMs - g_lastActivityMs);
  const uint32_t dimAfterMs = pocketLocked ? 2200UL : kAutoDimTimeoutMs;
  const uint32_t sleepAfterMs = pocketLocked ? kPocketLockSleepMs : kInactivitySleepMs;

  if (g_displayAwake && !g_displayDimmed && idleMs >= dimAfterMs) {
    g_displayDimmed = true;
    g_renderer.setBrightness(dimmedBrightness());
  }

  if (idleMs >= sleepAfterMs) {
    if (g_power.isUsbBench()) {
      // On USB bench, turn off OLED to save burn-in while keeping USB CDC Serial alive
      if (g_displayAwake) {
        g_renderer.setDisplayPower(false);
        g_displayAwake = false;
      }
    } else {
      // On battery, enter true ESP32-C3 deep sleep with RTC GPIO wake
      stopAllRadios();
      g_pet.saveIfDirty();
      g_renderer.clear(Color::OFF);
      g_renderer.present();
      g_renderer.setDisplayPower(false);
      const bool allowMotionWake = !pocketLocked;
      g_powerRaw.enterDeepSleep(allowMotionWake, 0);
    }
  }
}

// ============================================================================
// System-Level EventBus Subscriber (Activity, Pocket Lock, 2P Game Handoff)
// ============================================================================
void systemEventHandler(const Event& ev, void* ctx) {
  (void)ctx;
  const uint32_t nowMs = millis();

  switch (ev.type) {
    case EventType::INPUT_GESTURE:
      wakeDisplayAndResetIdle(nowMs);
      if (ev.data.input.gesture == InputGesture::HOLD_BOTH_2S) {
        if (!g_input.isPocketLocked()) {
          // Just unlocked: ensure full active brightness
          g_displayDimmed = false;
          g_renderer.setBrightness(effectiveActiveBrightness());
        }
      }
      break;

    case EventType::MOTION_GESTURE: {
      const MotionGesture mg = ev.data.motion.gesture;
      if (!g_input.isPocketLocked() &&
          mg != MotionGesture::NONE &&
          mg != MotionGesture::LONG_STILLNESS &&
          mg != MotionGesture::PUT_DOWN &&
          mg != MotionGesture::STEP_INCREMENT) {
        wakeDisplayAndResetIdle(nowMs);
      }
      break;
    }

    case EventType::NOTIFICATION_RECEIVED:
    case EventType::ALARM_TRIGGERED:
    case EventType::BLE_STATE_CHANGED:
    case EventType::CUSTOM_IMAGE_UPDATED:
      wakeDisplayAndResetIdle(nowMs);
      break;

    case EventType::SCENE_SWITCH_REQUEST:
      // Support direct 2P game handoff from SocialEspNowScene (u8[0]=GAME_HUB, u8[1]=gameId, u8[2]=1)
      if (ev.data.u8[0] == static_cast<uint8_t>(SceneId::GAME_HUB) && ev.data.u8[2] == 1U) {
        g_activeGameScene.launchGame(ev.data.u8[1], true);
        g_sceneManager.switchTo(SceneId::ACTIVE_GAME);
      }
      break;

    default:
      break;
  }
}

} // namespace

// ============================================================================
// Arduino Entry Points
// ============================================================================
void setup() {
  // Non-blocking Serial initialization (never while(!Serial) on USB CDC)
  Serial.begin(115200);

  // Shared I2C bus (OLED SH1106 + MPU6050)
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);

  // Hardware Task Watchdog (8 s)
  esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
  esp_task_wdt_add(NULL);

  // Core storage, display, RTC, battery, and IMU init
  // (IMU initialized before CRITICAL/HIBERNATE check so enterDeepSleep can put MPU6050 to 5 uA SLEEP)
  g_storage.init();
  g_renderer.init();
  g_timekeeper.initFromRtc();
  g_powerRaw.init();
  g_motion.init();

  // Apply persisted display brightness early
  const uint32_t savedBright = g_storage.getU32(NvsNs::SYS, NvsKey::BRIGHTNESS, kDefaultBrightness);
  g_userBrightness = static_cast<uint8_t>(
      (savedBright < kMinBrightness) ? kMinBrightness : (savedBright > 255UL ? 255UL : savedBright));
  g_renderer.setBrightness(g_userBrightness);

  // Battery safety & CRITICAL deep-sleep touch peek (skipped in USB-bench mode < 500 mV)
  const BatterySnapshot bootBat = g_powerRaw.battery();
  const bool usbBench = (bootBat.voltageMv < kUsbBenchVoltageMaxMv);
  if (!usbBench && !bootBat.chargingSuspected) {
    if (bootBat.tier == PowerTier::HIBERNATE) {
      g_renderer.clear(Color::OFF);
      g_renderer.drawTextCentered(static_cast<int16_t>(g_renderer.height() / 2 - 4),
                                  "CHARGE BATTERY", 1, Color::ON);
      g_renderer.present();
      g_powerRaw.enterLightSleep(1200);
      g_renderer.clear(Color::OFF);
      g_renderer.present();
      g_renderer.setDisplayPower(false);
      g_powerRaw.enterDeepSleep(/*allowMotionWake=*/false, /*timerWakeSec=*/0);
    }
    if (g_powerRaw.wokeFromTouchInCritical() || bootBat.tier == PowerTier::CRITICAL) {
      esp_task_wdt_reset();
      g_powerRaw.handleCriticalBootPeek(&g_renderer, &g_timekeeper, CRIT_PEEK_MS);
      esp_task_wdt_reset();
      // If handleCriticalBootPeek returned, charging/recovery exited CRITICAL tier
      g_renderer.setBrightness(g_userBrightness);
    }
  }

  // Remaining subsystem initialization
  g_pet.init();
  g_notifs.init();
  g_wifi.init();
  g_input.init();

  // Apply persisted sensitivity settings
  const uint8_t savedTouchSens = static_cast<uint8_t>(
      g_storage.getU32(NvsNs::SYS, NvsKey::TOUCH_SENS, kDefaultTouchSens));
  const uint8_t savedMotionSens = static_cast<uint8_t>(
      g_storage.getU32(NvsNs::SYS, NvsKey::MOTION_SENS, kDefaultMotionSens));
  g_input.setSensitivity(savedTouchSens);
  g_motion.setSensitivity(savedMotionSens);

  // Sync local pet name into ESP-NOW lobby metadata
  g_espnow.setLocalPetName(g_pet.state().name);

  // Wire SystemContext with all 14 non-null service pointers
  g_ctx.bus      = &g_bus;
  g_ctx.renderer = &g_renderer;
  g_ctx.input    = &g_input;
  g_ctx.motion   = &g_motion;
  g_ctx.pet      = &g_pet;
  g_ctx.power    = &g_power;
  g_ctx.time     = &g_timekeeper;
  g_ctx.storage  = &g_storage;
  g_ctx.net      = &g_wifi;
  g_ctx.notifs   = &g_notifs;
  g_ctx.ble      = &g_ble;
  g_ctx.espnow   = &g_espnow;
  g_ctx.audio    = &g_audio;
  g_ctx.scenes   = &g_sceneManager;

  // Wire WifiScheduler HTTP lifecycle callbacks to WebDashboard
  g_wifi.setHttpServerHandler(&webHttpStart, &webHttpTick, &webHttpStop, &g_webDashboard);

  // Register all scenes (APP_LAUNCHER & NOTIFICATIONS_INBOX are auto-registered by SceneManager)
  g_sceneManager.registerScene(&g_petScene);
  g_sceneManager.registerScene(&g_gameHubScene);
  g_sceneManager.registerScene(&g_activeGameScene);
  g_sceneManager.registerScene(&g_clockScene);
  g_sceneManager.registerScene(&g_weatherScene);
  g_sceneManager.registerScene(&g_utilityScene);
  g_sceneManager.registerScene(&g_motionScene);
  g_sceneManager.registerScene(&g_musicScene);
  g_sceneManager.registerScene(&g_socialScene);
  g_sceneManager.registerScene(&g_galleryScene);
  g_sceneManager.registerScene(&g_settingsScene);

  // Attach context, connect EventBus subscribers, and start on PET_HOME
  g_sceneManager.setContext(&g_ctx);
  g_bus.subscribe(EventType::NONE, &SceneManager::busAdapter, &g_sceneManager);
  g_bus.subscribe(EventType::NONE, &systemEventHandler, nullptr);
  if (g_sceneManager.currentSceneId() != SceneId::PET_HOME) {
    g_sceneManager.switchTo(SceneId::PET_HOME);
  }

  const uint32_t now = millis();
  g_lastActivityMs = now;
  g_lastFrameMs = now;

  // Apply initial power tier policy (e.g. SAVER if booted at 16..30%)
  applyPowerTierPolicy(now);

  // Boot diagnostic banner
  const ImuSnapshot imuSnap = g_motion.getSnapshot();
  Serial.printf("\n=== %s ===\n", kFirmwareVersion);
  Serial.printf("Flash: %u KB | Free Heap: %u B | OLED: 0x%02X | IMU WHO_AM_I: 0x%02X (%s)\n",
                static_cast<unsigned>(ESP.getFlashChipSize() / 1024UL),
                static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(g_renderer.detectedAddress()),
                static_cast<unsigned>(imuSnap.whoAmI),
                imuSnap.sensorHealthy ? "OK" : "ERR");
  Serial.printf("Battery: %u mV (%u%%) | Mode: %s\n",
                static_cast<unsigned>(bootBat.voltageMv),
                static_cast<unsigned>(bootBat.percent),
                usbBench ? "USB-BENCH" : "LIPO");

  esp_task_wdt_reset();
}

void loop() {
  esp_task_wdt_reset();

  const uint32_t now = millis();

  // Handle non-blocking low-battery shutdown countdown if triggered
  if (g_shutdownMode != ShutdownMode::NONE) {
    if (static_cast<uint32_t>(now - g_shutdownStartMs) >= kShutdownBannerMs) {
      g_renderer.clear(Color::OFF);
      g_renderer.present();
      g_renderer.setDisplayPower(false);
      g_motion.powerOff();
      g_powerRaw.enterDeepSleep(/*allowMotionWake=*/false, /*timerWakeSec=*/0);
    }
    delay(1);
    return;
  }

  // Strictly non-blocking service ticks
  g_input.update(now);
  g_motion.update(now);
  g_powerRaw.update(now);
  g_timekeeper.update(now);
  g_wifi.update(now);
  g_ble.update(now);
  g_espnow.update(now);
  g_audio.update(now);

  // Dispatch queued cross-module events
  g_bus.dispatchPending();

  // Enforce battery tier policy & idle auto-dim / sleep
  applyPowerTierPolicy(now);
  updateIdleAndSleep(now);

  // Frame-paced pet needs, scene update, and dirty-page OLED flush
  const uint8_t fps = g_power.targetFps();
  const uint32_t frameIntervalMs = (fps > 0U) ? (1000UL / fps) : 33UL;
  const uint32_t elapsedFrameMs = static_cast<uint32_t>(now - g_lastFrameMs);

  if (elapsedFrameMs >= frameIntervalMs) {
    g_lastFrameMs = now;
    const uint32_t dtMs = (elapsedFrameMs > kMaxFrameDtMs) ? kMaxFrameDtMs : elapsedFrameMs;

    const PowerTier effTier = g_power.tier();
    const bool lowBattery = (effTier == PowerTier::SAVER || effTier == PowerTier::CRITICAL);
    g_pet.tickNeeds(dtMs, g_timekeeper.isNightTime(), lowBattery);

    g_sceneManager.update(dtMs);

    if (g_displayAwake) {
      g_renderer.clear(Color::OFF);
      g_sceneManager.draw(g_renderer);
      g_renderer.present();
    }
  } else {
    // Yield briefly (<= 1 ms) so FreeRTOS IDLE/Wi-Fi/BLE tasks run cleanly
    delay(1);
  }
}
