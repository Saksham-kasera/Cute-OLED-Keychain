#include "wifi_scheduler.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "contracts/nvs_keys.h"

WifiScheduler::WifiScheduler(IEventBus* bus, IStorageService* storage,
                             ITimeService* time, IPowerService* power,
                             INotificationService* notifs)
    : bus_(bus),
      storage_(storage),
      time_(time),
      power_(power),
      notifs_(notifs),
      cloud_(storage),
      dnsServer_(),
      radioMode_(RadioMode::OFF),
      state_(WifiState::IDLE),
      syncStep_(SyncStep::NONE),
      networks_{},
      networkCount_(0),
      connectSlotIdx_(0),
      pendingWeather_(false),
      pendingNotifs_(false),
      pendingNtp_(false),
      burstStartMs_(0),
      slotStartMs_(0),
      ntpStartMs_(0),
      lastRssiPollMs_(0),
      dnsActive_(false),
      httpActive_(false),
      isApMode_(false),
      httpOnStart_(nullptr),
      httpOnTick_(nullptr),
      httpOnStop_(nullptr),
      httpCtx_(nullptr),
      ipBuf_{},
      rssiDbm_(0),
      weather_{} {}

void WifiScheduler::init() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_OFF);

  radioMode_ = RadioMode::OFF;
  state_ = WifiState::IDLE;
  syncStep_ = SyncStep::NONE;
  ipBuf_[0] = '\0';
  rssiDbm_ = 0;

  cloud_.init();
  loadSavedNetworks();
}

void WifiScheduler::setHttpServerHandler(HttpCallback onStart,
                                         HttpCallback onTick,
                                         HttpCallback onStop, void* ctx) {
  httpOnStart_ = onStart;
  httpOnTick_ = onTick;
  httpOnStop_ = onStop;
  httpCtx_ = ctx;
}

RadioMode WifiScheduler::radioMode() const {
  return radioMode_;
}

bool WifiScheduler::isPowerBlocked() const {
  if (!power_) {
    return false;
  }
  const PowerTier t = power_->tier();
  return (t == PowerTier::CRITICAL || t == PowerTier::HIBERNATE);
}

bool WifiScheduler::acquireRadio(RadioMode desired) {
  if (desired == RadioMode::OFF) {
    return false;
  }
  if (isPowerBlocked()) {
    return false;
  }
  if (radioMode_ == desired) {
    return true;
  }
  if (radioMode_ != RadioMode::OFF) {
    // Strict mutual exclusion: Wi-Fi, BLE, and ESP-NOW never overlap
    return false;
  }

  radioMode_ = desired;
  if (power_) {
    power_->setRadioLoadHint(true);
  }
  return true;
}

void WifiScheduler::releaseRadio(RadioMode current) {
  if (radioMode_ != current || current == RadioMode::OFF) {
    return;
  }
  radioMode_ = RadioMode::OFF;
  if (power_) {
    power_->setRadioLoadHint(false);
  }
}

bool WifiScheduler::requestBurstSync(bool fetchWeather, bool fetchNotifs,
                                     bool syncNtp) {
  if (!fetchWeather && !fetchNotifs && !syncNtp) {
    return false;
  }
  if (isPowerBlocked() || networkCount_ == 0) {
    return false;
  }

  // Merge into an in-flight burst
  if (state_ == WifiState::CONNECTING || state_ == WifiState::SYNCING) {
    pendingWeather_ = pendingWeather_ || fetchWeather;
    pendingNotifs_ = pendingNotifs_ || fetchNotifs;
    pendingNtp_ = pendingNtp_ || syncNtp;
    return true;
  }

  // Do not preempt an active captive portal or web dashboard session
  if (state_ == WifiState::PORTAL_ACTIVE ||
      state_ == WifiState::DASHBOARD_ACTIVE) {
    return false;
  }

  if (!acquireRadio(RadioMode::WIFI_BURST)) {
    return false;
  }

  pendingWeather_ = fetchWeather;
  pendingNotifs_ = fetchNotifs;
  pendingNtp_ = syncNtp;
  connectSlotIdx_ = 0;

  const uint32_t nowMs = millis();
  burstStartMs_ = nowMs;
  state_ = WifiState::CONNECTING;
  syncStep_ = SyncStep::NONE;
  isApMode_ = false;
  ipBuf_[0] = '\0';
  rssiDbm_ = 0;

  if (!beginConnectSlot(0, nowMs)) {
    teardownWifiRadio(true);
    return false;
  }

  return true;
}

bool WifiScheduler::startCaptivePortal() {
  if (isPowerBlocked()) {
    return false;
  }
  if (state_ == WifiState::PORTAL_ACTIVE) {
    return true;
  }

  // If Wi-Fi was active in another mode (burst or dashboard), tear down first
  if (radioMode_ == RadioMode::WIFI_BURST ||
      radioMode_ == RadioMode::DASHBOARD_AP) {
    teardownWifiRadio(true);
  }

  if (!acquireRadio(RadioMode::DASHBOARD_AP)) {
    return false;
  }

  const IPAddress apIp(192, 168, 4, 1);
  const IPAddress apGw(192, 168, 4, 1);
  const IPAddress apMask(255, 255, 255, 0);

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  // WIFI_AP_STA allows the setup portal to scan nearby SSIDs while hosting SoftAP
  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect(false);
  WiFi.softAPConfig(apIp, apGw, apMask);
  if (!WiFi.softAP(PORTAL_AP_SSID)) {
    teardownWifiRadio(true);
    return false;
  }

  applyTxPowerCap();

  IPAddress actualIp = WiFi.softAPIP();
  formatIpToBuf(actualIp[0], actualIp[1], actualIp[2], actualIp[3]);
  rssiDbm_ = 0;
  isApMode_ = true;

  dnsServer_.setErrorReplyCode(DNSReplyCode::NoError);
  dnsActive_ = dnsServer_.start(53, "*", actualIp);

  state_ = WifiState::PORTAL_ACTIVE;
  if (httpOnStart_) {
    httpOnStart_(httpCtx_);
    httpActive_ = true;
  }

  return true;
}

bool WifiScheduler::startWebDashboard() {
  if (isPowerBlocked()) {
    return false;
  }
  if (state_ == WifiState::DASHBOARD_ACTIVE) {
    return true;
  }

  // If STA is already connected from an active burst, reuse STA IP seamlessly
  if (state_ == WifiState::SYNCING && WiFi.status() == WL_CONNECTED &&
      radioMode_ == RadioMode::WIFI_BURST) {
    radioMode_ = RadioMode::DASHBOARD_AP;
    applyTxPowerCap();
    IPAddress staIp = WiFi.localIP();
    formatIpToBuf(staIp[0], staIp[1], staIp[2], staIp[3]);
    rssiDbm_ = static_cast<int8_t>(WiFi.RSSI());
    isApMode_ = false;
    state_ = WifiState::DASHBOARD_ACTIVE;
    syncStep_ = SyncStep::NONE;
    if (httpOnStart_) {
      httpOnStart_(httpCtx_);
      httpActive_ = true;
    }
    return true;
  }

  // Tear down any other active Wi-Fi state before starting Dashboard AP
  if (radioMode_ == RadioMode::WIFI_BURST ||
      radioMode_ == RadioMode::DASHBOARD_AP) {
    teardownWifiRadio(true);
  }

  if (!acquireRadio(RadioMode::DASHBOARD_AP)) {
    return false;
  }

  const IPAddress apIp(192, 168, 4, 1);
  const IPAddress apGw(192, 168, 4, 1);
  const IPAddress apMask(255, 255, 255, 0);

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect(false);
  WiFi.softAPConfig(apIp, apGw, apMask);
  if (!WiFi.softAP(DASHBOARD_AP_SSID)) {
    teardownWifiRadio(true);
    return false;
  }

  applyTxPowerCap();

  IPAddress actualIp = WiFi.softAPIP();
  formatIpToBuf(actualIp[0], actualIp[1], actualIp[2], actualIp[3]);
  rssiDbm_ = 0;
  isApMode_ = true;
  state_ = WifiState::DASHBOARD_ACTIVE;

  if (httpOnStart_) {
    httpOnStart_(httpCtx_);
    httpActive_ = true;
  }

  return true;
}

void WifiScheduler::stopWifi() {
  const bool ownsWifiRadio = (radioMode_ == RadioMode::WIFI_BURST ||
                              radioMode_ == RadioMode::DASHBOARD_AP);
  if (!ownsWifiRadio && state_ == WifiState::IDLE) {
    return;
  }
  teardownWifiRadio(ownsWifiRadio);
}

void WifiScheduler::update(uint32_t nowMs) {
  // Power safety override: kill Wi-Fi immediately on CRITICAL / HIBERNATE
  if (isPowerBlocked() && state_ != WifiState::IDLE) {
    stopWifi();
    return;
  }

  switch (state_) {
    case WifiState::IDLE:
      // Keep offline quote synchronized to current day without touching radio
      if (time_ && time_->now().timeValid) {
        cloud_.refreshDailyQuote(time_->now().epochSec, false);
      }
      break;

    case WifiState::CONNECTING:
      updateConnecting(nowMs);
      break;

    case WifiState::SYNCING:
      updateSyncing(nowMs);
      break;

    case WifiState::DISCONNECTING:
      teardownWifiRadio(true);
      break;

    case WifiState::PORTAL_ACTIVE:
      if (dnsActive_) {
        dnsServer_.processNextRequest();
      }
      if (httpActive_ && httpOnTick_) {
        httpOnTick_(httpCtx_);
      }
      break;

    case WifiState::DASHBOARD_ACTIVE:
      if (!isApMode_ && static_cast<uint32_t>(nowMs - lastRssiPollMs_) >= 2000UL) {
        lastRssiPollMs_ = nowMs;
        if (WiFi.status() == WL_CONNECTED) {
          rssiDbm_ = static_cast<int8_t>(WiFi.RSSI());
        } else {
          rssiDbm_ = 0;
        }
      }
      if (httpActive_ && httpOnTick_) {
        httpOnTick_(httpCtx_);
      }
      break;
  }
}

bool WifiScheduler::isWifiConnected() const {
  if (state_ == WifiState::SYNCING ||
      (state_ == WifiState::DASHBOARD_ACTIVE && !isApMode_)) {
    return (WiFi.status() == WL_CONNECTED);
  }
  return false;
}

int8_t WifiScheduler::rssiDbm() const {
  return rssiDbm_;
}

const char* WifiScheduler::ipAddress() const {
  return ipBuf_;
}

WeatherSnapshot WifiScheduler::weather() const {
  return weather_;
}

const char* WifiScheduler::dailyQuote() const {
  return cloud_.dailyQuote();
}

bool WifiScheduler::saveWifiNetwork(const char* ssid, const char* pass) {
  if (!ssid || ssid[0] == '\0') {
    return false;
  }

  const size_t ssidLen = strlen(ssid);
  const size_t passLen = pass ? strlen(pass) : 0;
  if (ssidLen > 32 || passLen > 64) {
    return false;
  }

  // Check if SSID already exists; if so, move it to slot 0 with updated password
  int existingIdx = -1;
  for (uint8_t i = 0; i < networkCount_; ++i) {
    if (strcmp(networks_[i].ssid, ssid) == 0) {
      existingIdx = static_cast<int>(i);
      break;
    }
  }

  if (existingIdx >= 0) {
    for (int i = existingIdx; i > 0; --i) {
      networks_[i] = networks_[i - 1];
    }
  } else {
    uint8_t limit = (networkCount_ < MAX_WIFI_NETWORKS)
                        ? networkCount_
                        : static_cast<uint8_t>(MAX_WIFI_NETWORKS - 1);
    for (int i = static_cast<int>(limit); i > 0; --i) {
      networks_[i] = networks_[i - 1];
    }
    if (networkCount_ < MAX_WIFI_NETWORKS) {
      ++networkCount_;
    }
  }

  snprintf(networks_[0].ssid, sizeof(networks_[0].ssid), "%s", ssid);
  snprintf(networks_[0].pass, sizeof(networks_[0].pass), "%s", pass ? pass : "");

  return persistSavedNetworks();
}

bool WifiScheduler::isCaptivePortalActive() const {
  return state_ == WifiState::PORTAL_ACTIVE;
}

bool WifiScheduler::isDashboardActive() const {
  return state_ == WifiState::DASHBOARD_ACTIVE;
}

bool WifiScheduler::isApMode() const {
  return isApMode_ && (state_ == WifiState::PORTAL_ACTIVE ||
                       state_ == WifiState::DASHBOARD_ACTIVE);
}

uint8_t WifiScheduler::savedNetworkCount() const {
  return networkCount_;
}

bool WifiScheduler::getSavedSsid(uint8_t idx, char* outBuf, size_t len) const {
  if (idx >= networkCount_ || !outBuf || len == 0) {
    return false;
  }
  snprintf(outBuf, len, "%s", networks_[idx].ssid);
  return true;
}

bool WifiScheduler::clearSavedNetworks() {
  networkCount_ = 0;
  memset(networks_, 0, sizeof(networks_));
  return persistSavedNetworks();
}

void WifiScheduler::loadSavedNetworks() {
  networkCount_ = 0;
  memset(networks_, 0, sizeof(networks_));

  if (!storage_) {
    return;
  }

  uint32_t savedCount = storage_->getU32(NvsNs::WIFI, "wcnt", 0);
  if (savedCount > MAX_WIFI_NETWORKS) {
    savedCount = MAX_WIFI_NETWORKS;
  }

  for (uint8_t i = 0; i < savedCount; ++i) {
    char ssidKey[8];
    char passKey[8];
    snprintf(ssidKey, sizeof(ssidKey), "ssid%u", static_cast<unsigned>(i));
    snprintf(passKey, sizeof(passKey), "pass%u", static_cast<unsigned>(i));

    char ssidBuf[33] = {0};
    char passBuf[65] = {0};
    storage_->getString(NvsNs::WIFI, ssidKey, ssidBuf, sizeof(ssidBuf), "");
    storage_->getString(NvsNs::WIFI, passKey, passBuf, sizeof(passBuf), "");

    if (ssidBuf[0] != '\0') {
      snprintf(networks_[networkCount_].ssid,
               sizeof(networks_[networkCount_].ssid), "%s", ssidBuf);
      snprintf(networks_[networkCount_].pass,
               sizeof(networks_[networkCount_].pass), "%s", passBuf);
      ++networkCount_;
    }
  }
}

bool WifiScheduler::persistSavedNetworks() {
  if (!storage_) {
    return false;
  }

  bool ok = true;
  for (uint8_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    char ssidKey[8];
    char passKey[8];
    snprintf(ssidKey, sizeof(ssidKey), "ssid%u", static_cast<unsigned>(i));
    snprintf(passKey, sizeof(passKey), "pass%u", static_cast<unsigned>(i));

    if (i < networkCount_) {
      ok = storage_->putString(NvsNs::WIFI, ssidKey, networks_[i].ssid) && ok;
      ok = storage_->putString(NvsNs::WIFI, passKey, networks_[i].pass) && ok;
    } else {
      storage_->putString(NvsNs::WIFI, ssidKey, "");
      storage_->putString(NvsNs::WIFI, passKey, "");
    }
  }
  ok = storage_->putU32(NvsNs::WIFI, "wcnt", networkCount_) && ok;
  return ok;
}

void WifiScheduler::applyTxPowerCap() {
  // Required for ESP32-C3 Super Mini RF / antenna stability (8.5 dBm cap)
  esp_wifi_set_max_tx_power(WIFI_MAX_TX_POWER_QDBM);
}

bool WifiScheduler::beginConnectSlot(uint8_t slotIdx, uint32_t nowMs) {
  if (slotIdx >= networkCount_ || networks_[slotIdx].ssid[0] == '\0') {
    return false;
  }

  connectSlotIdx_ = slotIdx;
  slotStartMs_ = nowMs;

  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(networks_[slotIdx].ssid, networks_[slotIdx].pass);
  applyTxPowerCap();
  return true;
}

WifiScheduler::SyncStep WifiScheduler::nextSyncStep(SyncStep completed) const {
  switch (completed) {
    case SyncStep::NONE:
      if (pendingNtp_) return SyncStep::NTP_START;
      [[fallthrough]];
    case SyncStep::NTP_START:
    case SyncStep::NTP_WAIT:
      if (pendingWeather_) return SyncStep::WEATHER;
      [[fallthrough]];
    case SyncStep::WEATHER:
      if (pendingWeather_ && completed == SyncStep::WEATHER) {
        return SyncStep::AQI;
      }
      [[fallthrough]];
    case SyncStep::AQI:
      if (pendingWeather_ && completed == SyncStep::AQI) {
        return SyncStep::QUOTE;
      }
      [[fallthrough]];
    case SyncStep::QUOTE:
      if (pendingNotifs_) return SyncStep::NTFY;
      [[fallthrough]];
    case SyncStep::NTFY:
      if (pendingNotifs_ && completed == SyncStep::NTFY) {
        return SyncStep::TELEGRAM;
      }
      [[fallthrough]];
    case SyncStep::TELEGRAM:
#if ENABLE_MQTT_HA
      return SyncStep::MQTT;
#else
      return SyncStep::DONE;
#endif
    case SyncStep::MQTT:
    case SyncStep::DONE:
    default:
      return SyncStep::DONE;
  }
}

void WifiScheduler::updateConnecting(uint32_t nowMs) {
  const wl_status_t st = WiFi.status();
  if (st == WL_CONNECTED) {
    applyTxPowerCap();
    IPAddress staIp = WiFi.localIP();
    formatIpToBuf(staIp[0], staIp[1], staIp[2], staIp[3]);
    rssiDbm_ = static_cast<int8_t>(WiFi.RSSI());
    state_ = WifiState::SYNCING;
    syncStep_ = nextSyncStep(SyncStep::NONE);
    return;
  }

  // Hard 12-second total connect timeout
  if (static_cast<uint32_t>(nowMs - burstStartMs_) >= CONNECT_TIMEOUT_MS) {
    state_ = WifiState::DISCONNECTING;
    return;
  }

  // Advance to next saved SSID if current one failed or hit per-slot budget
  const bool slotFailed = (st == WL_NO_SSID_AVAIL || st == WL_CONNECT_FAILED);
  const uint32_t slotBudget =
      (networkCount_ > 1) ? SLOT_CONNECT_TIMEOUT_MS : CONNECT_TIMEOUT_MS;
  const bool slotTimedOut =
      static_cast<uint32_t>(nowMs - slotStartMs_) >= slotBudget;

  if (slotFailed || slotTimedOut) {
    WiFi.disconnect(false);
    const uint8_t nextIdx = static_cast<uint8_t>(connectSlotIdx_ + 1);
    if (nextIdx < networkCount_) {
      beginConnectSlot(nextIdx, nowMs);
    } else {
      state_ = WifiState::DISCONNECTING;
    }
  }
}

void WifiScheduler::updateSyncing(uint32_t nowMs) {
  // Never allow Wi-Fi burst to stay on indefinitely
  if (WiFi.status() != WL_CONNECTED ||
      static_cast<uint32_t>(nowMs - burstStartMs_) >= MAX_BURST_DURATION_MS) {
    state_ = WifiState::DISCONNECTING;
    return;
  }

  // Execute at most ONE cloud sub-step per tick to keep loop responsive & WDT safe
  switch (syncStep_) {
    case SyncStep::NTP_START:
      cloud_.startNtpSync();
      ntpStartMs_ = nowMs;
      syncStep_ = SyncStep::NTP_WAIT;
      break;

    case SyncStep::NTP_WAIT:
      if (cloud_.pollNtpSync(time_)) {
        // RtcTimekeeper::applyNtpSync() already publishes the authoritative
        // EventType::TIME_SYNCED event when time_ is present (F-07).
        if (time_ == nullptr && bus_ != nullptr) {
          const int64_t ep = currentEpochSec();
          Event ev{};
          ev.type = EventType::TIME_SYNCED;
          ev.timestampMs = nowMs;
          ev.data.u32[0] = static_cast<uint32_t>(ep & 0xFFFFFFFFULL);
          ev.data.u32[1] = 0;
          bus_->publish(ev);
        }
        syncStep_ = nextSyncStep(SyncStep::NTP_WAIT);
      } else if (static_cast<uint32_t>(nowMs - ntpStartMs_) >= NTP_WAIT_TIMEOUT_MS) {
        syncStep_ = nextSyncStep(SyncStep::NTP_WAIT);
      }
      break;

    case SyncStep::WEATHER:
      cloud_.fetchWeather(weather_, currentEpochSec());
      syncStep_ = nextSyncStep(SyncStep::WEATHER);
      break;

    case SyncStep::AQI:
      cloud_.fetchAqi(weather_);
      syncStep_ = nextSyncStep(SyncStep::AQI);
      break;

    case SyncStep::QUOTE:
      cloud_.refreshDailyQuote(currentEpochSec(), true);
      syncStep_ = nextSyncStep(SyncStep::QUOTE);
      break;

    case SyncStep::NTFY:
      cloud_.pollNtfy(notifs_);
      syncStep_ = nextSyncStep(SyncStep::NTFY);
      break;

    case SyncStep::TELEGRAM:
      cloud_.pollTelegram(notifs_);
      syncStep_ = nextSyncStep(SyncStep::TELEGRAM);
      break;

    case SyncStep::MQTT:
#if ENABLE_MQTT_HA
      if (power_) {
        cloud_.publishMqttStatus(power_->battery(), weather_, rssiDbm_);
      }
#endif
      syncStep_ = nextSyncStep(SyncStep::MQTT);
      break;

    case SyncStep::DONE:
    case SyncStep::NONE:
    default:
      state_ = WifiState::DISCONNECTING;
      break;
  }
}

void WifiScheduler::teardownWifiRadio(bool releaseMutex) {
  if (httpActive_) {
    if (httpOnStop_) {
      httpOnStop_(httpCtx_);
    }
    httpActive_ = false;
  }

  if (dnsActive_) {
    dnsServer_.stop();
    dnsActive_ = false;
  }

  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);

  state_ = WifiState::IDLE;
  syncStep_ = SyncStep::NONE;
  pendingWeather_ = false;
  pendingNotifs_ = false;
  pendingNtp_ = false;
  isApMode_ = false;
  ipBuf_[0] = '\0';
  rssiDbm_ = 0;

  if (releaseMutex) {
    if (radioMode_ == RadioMode::WIFI_BURST) {
      releaseRadio(RadioMode::WIFI_BURST);
    } else if (radioMode_ == RadioMode::DASHBOARD_AP) {
      releaseRadio(RadioMode::DASHBOARD_AP);
    }
  }
}

void WifiScheduler::formatIpToBuf(uint8_t b0, uint8_t b1, uint8_t b2,
                                  uint8_t b3) {
  snprintf(ipBuf_, sizeof(ipBuf_), "%u.%u.%u.%u", static_cast<unsigned>(b0),
           static_cast<unsigned>(b1), static_cast<unsigned>(b2),
           static_cast<unsigned>(b3));
}

int64_t WifiScheduler::currentEpochSec() const {
  if (time_) {
    TimeSnapshot ts = time_->now();
    if (ts.timeValid) {
      return ts.epochSec;
    }
  }
  return static_cast<int64_t>(time(nullptr));
}
