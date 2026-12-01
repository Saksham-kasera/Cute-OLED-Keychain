#pragma once

#include <DNSServer.h>
#include <stddef.h>
#include <stdint.h>

#include "cloud_services.h"
#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/net_api.h"
#include "contracts/power_api.h"
#include "contracts/storage_api.h"

class WifiScheduler : public INetService {
public:
  static constexpr uint8_t MAX_WIFI_NETWORKS = 4;
  static constexpr uint32_t CONNECT_TIMEOUT_MS = 12000UL;
  static constexpr uint32_t SLOT_CONNECT_TIMEOUT_MS = 4500UL;
  static constexpr uint32_t NTP_WAIT_TIMEOUT_MS = 2500UL;
  static constexpr uint32_t MAX_BURST_DURATION_MS = 25000UL;

  static constexpr const char* PORTAL_AP_SSID = "MochiPet-Setup";
  static constexpr const char* DASHBOARD_AP_SSID = "MochiPet-Dash";

  using HttpCallback = void (*)(void* ctx);

  WifiScheduler(IEventBus* bus, IStorageService* storage, ITimeService* time,
                IPowerService* power, INotificationService* notifs);

  // INetService
  void init() override;
  void update(uint32_t nowMs) override;
  RadioMode radioMode() const override;
  bool acquireRadio(RadioMode desired) override;
  void releaseRadio(RadioMode current) override;
  bool requestBurstSync(bool fetchWeather, bool fetchNotifs, bool syncNtp) override;
  bool startCaptivePortal() override;
  bool startWebDashboard() override;
  void stopWifi() override;
  bool isWifiConnected() const override;
  int8_t rssiDbm() const override;
  const char* ipAddress() const override;
  WeatherSnapshot weather() const override;
  const char* dailyQuote() const override;
  bool saveWifiNetwork(const char* ssid, const char* pass) override;

  // Hooks for Web Dashboard / Captive Portal HTTP server owner
  void setHttpServerHandler(HttpCallback onStart, HttpCallback onTick,
                            HttpCallback onStop, void* ctx);
  bool isCaptivePortalActive() const;
  bool isDashboardActive() const;
  bool isApMode() const;

  // Saved multi-SSID inspection & cloud accessors
  uint8_t savedNetworkCount() const;
  bool getSavedSsid(uint8_t idx, char* outBuf, size_t len) const;
  bool clearSavedNetworks();
  CloudServices& cloud() { return cloud_; }

private:
  enum class WifiState : uint8_t {
    IDLE = 0,
    CONNECTING,
    SYNCING,
    DISCONNECTING,
    PORTAL_ACTIVE,
    DASHBOARD_ACTIVE
  };

  enum class SyncStep : uint8_t {
    NONE = 0,
    NTP_START,
    NTP_WAIT,
    WEATHER,
    AQI,
    QUOTE,
    NTFY,
    TELEGRAM,
    MQTT,
    DONE
  };

  struct WifiCredential {
    char ssid[33];
    char pass[65];
  };

  bool isPowerBlocked() const;
  void loadSavedNetworks();
  bool persistSavedNetworks();
  void applyTxPowerCap();
  bool beginConnectSlot(uint8_t slotIdx, uint32_t nowMs);
  SyncStep nextSyncStep(SyncStep completed) const;
  void updateConnecting(uint32_t nowMs);
  void updateSyncing(uint32_t nowMs);
  void teardownWifiRadio(bool releaseMutex);
  void formatIpToBuf(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3);
  int64_t currentEpochSec() const;

  IEventBus* bus_;
  IStorageService* storage_;
  ITimeService* time_;
  IPowerService* power_;
  INotificationService* notifs_;

  CloudServices cloud_;
  DNSServer dnsServer_;

  RadioMode radioMode_;
  WifiState state_;
  SyncStep syncStep_;

  WifiCredential networks_[MAX_WIFI_NETWORKS];
  uint8_t networkCount_;
  uint8_t connectSlotIdx_;

  bool pendingWeather_;
  bool pendingNotifs_;
  bool pendingNtp_;

  uint32_t burstStartMs_;
  uint32_t slotStartMs_;
  uint32_t ntpStartMs_;
  uint32_t lastRssiPollMs_;

  bool dnsActive_;
  bool httpActive_;
  bool isApMode_;

  HttpCallback httpOnStart_;
  HttpCallback httpOnTick_;
  HttpCallback httpOnStop_;
  void* httpCtx_;

  char ipBuf_[20];
  int8_t rssiDbm_;
  WeatherSnapshot weather_;
};
