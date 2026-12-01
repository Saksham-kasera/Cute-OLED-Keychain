#pragma once
#include <stdint.h>
#include <stddef.h>
#include "types.h"

// Priority order per User Wave 0a Q8: CALL > WHATSAPP_VIP > EMAIL > APP
enum class NotifCategory : uint8_t {
  APP = 0,
  EMAIL,
  WHATSAPP,
  CALL,
  TELEGRAM_CMD,
  SYSTEM
};

enum class NotifPriority : uint8_t {
  LOW_PRI    = 0,
  NORMAL     = 1,   // General Apps
  MEDIUM     = 2,   // Email
  HIGH_PRI   = 3,   // Specific VIP WhatsApp chats (avoids Arduino #define HIGH macro)
  URGENT     = 4    // Incoming Call (persistent banner until dismissed)
};

// Bitmask for enabled notification categories (stored in NvsKey::NOTIF_MASK)
enum NotifEnableBits : uint8_t {
  NOTIF_BIT_CALL     = 0x01,
  NOTIF_BIT_WA_VIP   = 0x02,
  NOTIF_BIT_WA_OTHER = 0x04, // Default OFF so only specific VIP WhatsApp chats notify
  NOTIF_BIT_EMAIL    = 0x08,
  NOTIF_BIT_APP      = 0x10
};

struct NotificationItem {
  NotifCategory category;
  NotifPriority priority;
  char sender[28];   // Contact / WhatsApp chat name / App name
  char body[96];     // Short preview text
  uint32_t receivedAtMs;
  bool unread;
};

struct WeatherSnapshot {
  float tempC;
  float feelsLikeC;
  uint8_t weatherCode;   // WMO code (Open-Meteo)
  uint16_t aqiUs;
  int8_t hiTempC;
  int8_t loTempC;
  uint16_t sunriseMin;   // Minutes since midnight
  uint16_t sunsetMin;
  uint8_t moonPhasePct;  // 0..100
  bool valid;
};

class INetService {
public:
  virtual ~INetService() = default;
  virtual void init() = 0;
  virtual void update(uint32_t nowMs) = 0; // Strictly non-blocking state machine
  virtual RadioMode radioMode() const = 0;
  virtual bool acquireRadio(RadioMode desired) = 0;
  virtual void releaseRadio(RadioMode current) = 0;
  virtual bool requestBurstSync(bool fetchWeather, bool fetchNotifs, bool syncNtp) = 0;
  virtual bool startCaptivePortal() = 0;
  virtual bool startWebDashboard() = 0;
  virtual void stopWifi() = 0;
  virtual bool isWifiConnected() const = 0;
  virtual int8_t rssiDbm() const = 0;
  virtual const char* ipAddress() const = 0;
  virtual WeatherSnapshot weather() const = 0;
  virtual const char* dailyQuote() const = 0;
  virtual bool saveWifiNetwork(const char* ssid, const char* pass) = 0;
};

class INotificationService {
public:
  virtual ~INotificationService() = default;
  // Ingested from EITHER Android BLE GATT bridge OR Wi-Fi ntfy/Telegram
  virtual bool ingest(NotifCategory cat, const char* sender, const char* body, bool bypassVipFilter = false) = 0;
  virtual bool isWhatsAppVip(const char* chatName) const = 0;
  virtual void setWhatsAppVipListCsv(const char* csv) = 0;
  virtual void getWhatsAppVipListCsv(char* outBuf, size_t len) const = 0;
  virtual void setCategoryMask(uint8_t mask) = 0;
  virtual uint8_t categoryMask() const = 0;
  virtual bool hasActivePopup() const = 0;
  virtual const NotificationItem* activePopup() const = 0;
  virtual void dismissActivePopup() = 0;
  virtual uint8_t historyCount() const = 0;
  virtual const NotificationItem* historyAt(uint8_t idx) const = 0;
};
