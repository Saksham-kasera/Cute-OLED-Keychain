#pragma once

#include <stdint.h>
#include <WebServer.h>
#include "contracts/scene.h"

class WebDashboard {
public:
  explicit WebDashboard(SystemContext* ctx);
  ~WebDashboard();

  // Registers all REST API routes, captive portal redirects, and LittleFS UI
  void begin();

  // Cleanly stops the HTTP server
  void stop();

  // Strictly non-blocking; call in loop() when RadioMode::DASHBOARD_AP
  void handleClient();

  bool isRunning() const { return running_; }

private:
  // Route registration
  void registerRoutes();

  // Static UI & Captive Portal
  void handleRoot();
  void handleCaptiveRedirect();
  void handleNotFound();
  void sendCorsHeaders();
  void sendJson(int code, const char* json);
  void sendJsonError(int code, const char* errMsg);

  // REST API handlers
  void handleGetStatus();
  void handlePostPet();
  void handleGetContacts();
  void handlePostContacts();
  void handleGetSettings();
  void handlePostSettings();
  void handleGetImages();
  void handlePostImages();
  void handleImagesUpload();
  void handleDeleteImages();
  void handleOtaComplete();
  void handleOtaUpload();

  // Helpers
  void resetImgUpload();
  static bool sanitizeImageName(const char* raw, char* out, size_t outSize);
  static bool decodeHexToBytes(const char* hex, uint8_t* out, size_t expectedBytes);
  static void encodeBytesToHex(const uint8_t* in, size_t len, char* out);
  static const char* powerTierName(PowerTier tier);
  static NotifCategory parseNotifCategory(const char* s, NotifCategory fallback);
  static const char* notifCategoryName(NotifCategory c);

  SystemContext* ctx_;
  WebServer server_;
  bool running_;

  // Streaming raw binary image upload buffer (multipart/form-data)
  uint8_t* imgUploadBuf_;
  size_t imgUploadCap_;
  size_t imgUploadLen_;
  bool imgUploadActive_;
  bool imgUploadOverflow_;

  // OTA upload tracking
  bool otaInProgress_;
  bool otaOk_;
  size_t otaBytesWritten_;
  char otaError_[64];

  // Non-blocking delayed reboot after OTA / factory reset
  bool pendingReboot_;
  uint32_t rebootAtMs_;
};
