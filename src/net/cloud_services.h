#pragma once

#include <stddef.h>
#include <stdint.h>

#include "contracts/config.h"
#include "contracts/net_api.h"
#include "contracts/power_api.h"
#include "contracts/storage_api.h"

class CloudServices {
public:
  static constexpr uint16_t HTTP_TIMEOUT_MS = 2500;
  static constexpr uint8_t TLS_HANDSHAKE_TIMEOUT_S = 3;
  static constexpr size_t QUOTE_MAX_LEN = 96;
  static constexpr uint8_t NTFY_DEDUP_SLOTS = 8;

  explicit CloudServices(IStorageService* storage);

  void init();

  // Non-blocking two-phase NTP sync (pool.ntp.org, time.google.com)
  void startNtpSync();
  bool pollNtpSync(ITimeService* timeService);

  // Keyless Open-Meteo Weather + Daily Hi/Lo + Sunrise/Sunset + AQI
  bool fetchWeather(WeatherSnapshot& outWeather, int64_t epochSec);
  bool fetchAqi(WeatherSnapshot& outWeather);

  // Mathematical Moon Phase from Unix epoch (synodic period 29.53058867 days)
  // Returns 0..100 cycle percent (0 = New, 25 = First Qtr, 50 = Full, 75 = Last Qtr)
  static uint8_t computeMoonPhasePct(int64_t unixEpochSec);

  // Daily wholesome quote (built-in 16-quote offline pool + optional online fetch)
  void refreshDailyQuote(int64_t epochSec, bool allowNetwork);
  const char* dailyQuote() const { return quoteBuf_; }

  // Wi-Fi notification polling & webhook helper
  uint8_t pollNtfy(INotificationService* notifs);
  uint8_t pollTelegram(INotificationService* notifs);
  bool sendDiscordPing(const char* message);

#if ENABLE_MQTT_HA
  // Lightweight raw TCP MQTT v3.1.1 CONNECT + PUBLISH (no PubSubClient dependency)
  bool publishMqttStatus(const BatterySnapshot& bat,
                         const WeatherSnapshot& weather,
                         int8_t rssiDbm);
#endif

private:
  void getCoordinates(float& outLat, float& outLon) const;
  bool isNtfyIdSeen(const char* id) const;
  void rememberNtfyId(const char* id);
  static uint16_t parseIsoTimeMinutes(const char* isoStr);
  static bool containsWordInsensitive(const char* str, const char* word);
  static void sanitizeUrlToken(const char* src, char* dst, size_t dstLen);
  void selectOfflineQuote(int64_t epochSec);

  IStorageService* storage_;

  char quoteBuf_[QUOTE_MAX_LEN];
  int32_t lastQuoteDay_;
  uint8_t offlineQuoteIdx_;

  char seenNtfyIds_[NTFY_DEDUP_SLOTS][16];
  uint8_t seenNtfyHead_;

  int64_t lastTgUpdateId_;
};
