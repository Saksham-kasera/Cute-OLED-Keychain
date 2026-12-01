#include "web_dashboard.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Update.h>
#include <WiFi.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "contracts/config.h"
#include "contracts/nvs_keys.h"

namespace {

template <typename T>
inline T clampVal(T v, T lo, T hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

constexpr uint8_t kMaxAnimFrames = 16;
constexpr size_t kMaxImageUploadBytes = static_cast<size_t>(kMaxAnimFrames) * OLED_FB_BYTES;
constexpr size_t kVipCsvMaxLen = 192;  // Matches NotificationService::VIP_CSV_MAX_LEN
constexpr uint16_t kDefaultFrameDelayMs = 150;
constexpr uint8_t kNumGames = 16;
constexpr uint8_t kDefaultNotifMask =
    NOTIF_BIT_CALL | NOTIF_BIT_WA_VIP | NOTIF_BIT_EMAIL | NOTIF_BIT_APP;
constexpr uint32_t kRebootDelayMs = 900;

constexpr const char* kFallbackHtml =
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Pocket Pet Dashboard</title>"
    "<style>body{background:#0b0f14;color:#e6eef7;font-family:system-ui,sans-serif;"
    "padding:24px;max-width:520px;margin:auto}code{background:#18212c;padding:2px 6px;"
    "border-radius:4px}a{color:#4de8c2}</style></head><body>"
    "<h2>Pocket Pet Keychain</h2>"
    "<p>LittleFS UI file <code>/www/index.html</code> was not found.</p>"
    "<p>Upload the filesystem image using <code>pio run -t uploadfs</code>.</p>"
    "<p>REST API is active: <a href='/api/status'>/api/status</a> | "
    "<a href='/api/settings'>/api/settings</a> | <a href='/api/contacts'>/api/contacts</a></p>"
    "</body></html>";

int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

uint32_t packAlarm(uint8_t hour, uint8_t minute, bool enabled) {
  return (static_cast<uint32_t>(enabled ? 1U : 0U) << 16) |
         (static_cast<uint32_t>(hour) << 8) |
         static_cast<uint32_t>(minute);
}

void unpackAlarm(uint32_t packed, uint8_t& hour, uint8_t& minute, bool& enabled) {
  enabled = ((packed >> 16) & 0x01U) != 0;
  hour = static_cast<uint8_t>((packed >> 8) & 0xFFU);
  minute = static_cast<uint8_t>(packed & 0xFFU);
  if (hour > 23) hour = 7;
  if (minute > 59) minute = 0;
}

void trimWhitespace(char* str) {
  if (!str) return;
  char* start = str;
  while (*start && isspace(static_cast<unsigned char>(*start))) ++start;
  size_t len = strlen(start);
  while (len > 0 && isspace(static_cast<unsigned char>(start[len - 1]))) {
    --len;
  }
  if (start != str) {
    memmove(str, start, len);
  }
  str[len] = '\0';
}

}  // namespace

WebDashboard::WebDashboard(SystemContext* ctx)
    : ctx_(ctx),
      server_(80),
      running_(false),
      imgUploadBuf_(nullptr),
      imgUploadCap_(0),
      imgUploadLen_(0),
      imgUploadActive_(false),
      imgUploadOverflow_(false),
      otaInProgress_(false),
      otaOk_(false),
      otaBytesWritten_(0),
      pendingReboot_(false),
      rebootAtMs_(0) {
  otaError_[0] = '\0';
}

WebDashboard::~WebDashboard() {
  stop();
  resetImgUpload();
}

void WebDashboard::begin() {
  if (running_) return;
  pendingReboot_ = false;
  otaInProgress_ = false;
  otaOk_ = false;
  otaBytesWritten_ = 0;
  otaError_[0] = '\0';
  resetImgUpload();

  registerRoutes();
  server_.begin();
  running_ = true;
}

void WebDashboard::stop() {
  if (!running_) return;
  server_.stop();
  running_ = false;
  resetImgUpload();
}

void WebDashboard::handleClient() {
  if (!running_) return;
  server_.handleClient();

  // Wrap-safe delayed reboot so HTTP responses flush cleanly without blocking delay()
  if (pendingReboot_) {
    const uint32_t now = millis();
    if (static_cast<int32_t>(now - rebootAtMs_) >= 0) {
      pendingReboot_ = false;
      ESP.restart();
    }
  }
}

void WebDashboard::registerRoutes() {
  // Web UI & Captive Portal probes
  server_.on("/", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/index.html", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/generate_204", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/gen_204", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/hotspot-detect.html", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/library/test/success.html", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/connecttest.txt", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/ncsi.txt", HTTP_GET, [this]() { handleCaptiveRedirect(); });
  server_.on("/fwlink", HTTP_GET, [this]() { handleCaptiveRedirect(); });

  // REST API endpoints
  server_.on("/api/status", HTTP_GET, [this]() { handleGetStatus(); });
  server_.on("/api/pet", HTTP_POST, [this]() { handlePostPet(); });
  server_.on("/api/contacts", HTTP_GET, [this]() { handleGetContacts(); });
  server_.on("/api/contacts", HTTP_POST, [this]() { handlePostContacts(); });
  server_.on("/api/settings", HTTP_GET, [this]() { handleGetSettings(); });
  server_.on("/api/settings", HTTP_POST, [this]() { handlePostSettings(); });
  server_.on("/api/images", HTTP_GET, [this]() { handleGetImages(); });
  server_.on(
      "/api/images", HTTP_POST,
      [this]() { handlePostImages(); },
      [this]() { handleImagesUpload(); });
  server_.on("/api/images", HTTP_DELETE, [this]() { handleDeleteImages(); });
  server_.on(
      "/api/ota", HTTP_POST,
      [this]() { handleOtaComplete(); },
      [this]() { handleOtaUpload(); });

  server_.onNotFound([this]() { handleNotFound(); });
}

void WebDashboard::sendCorsHeaders() {
  server_.sendHeader("Access-Control-Allow-Origin", "*");
  server_.sendHeader("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");
  server_.sendHeader("Access-Control-Allow-Headers", "Content-Type");
  server_.sendHeader("Cache-Control", "no-store");
}

void WebDashboard::sendJson(int code, const char* json) {
  sendCorsHeaders();
  server_.send(code, "application/json", json);
}

void WebDashboard::sendJsonError(int code, const char* errMsg) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = errMsg ? errMsg : "error";
  char buf[192];
  serializeJson(doc, buf, sizeof(buf));
  sendJson(code, buf);
}

void WebDashboard::handleRoot() {
  if (LittleFS.exists("/www/index.html.gz")) {
    File f = LittleFS.open("/www/index.html.gz", "r");
    if (f) {
      server_.sendHeader("Content-Encoding", "gzip");
      server_.sendHeader("Cache-Control", "no-cache");
      server_.streamFile(f, "text/html");
      f.close();
      return;
    }
  }

  File f = LittleFS.open("/www/index.html", "r");
  if (!f) {
    // Non-destructive mount attempt in case FS wasn't mounted yet
    if (LittleFS.begin(false)) {
      f = LittleFS.open("/www/index.html", "r");
    }
  }
  if (f) {
    server_.sendHeader("Cache-Control", "no-cache");
    server_.streamFile(f, "text/html");
    f.close();
    return;
  }

  server_.send(200, "text/html", kFallbackHtml);
}

void WebDashboard::handleCaptiveRedirect() {
  char loc[48];
  const char* ip = nullptr;
  if (ctx_ && ctx_->net) {
    ip = ctx_->net->ipAddress();
  }
  if (ip && ip[0] != '\0' && strcmp(ip, "0.0.0.0") != 0) {
    snprintf(loc, sizeof(loc), "http://%s/", ip);
  } else {
    IPAddress apIp = WiFi.softAPIP();
    if (apIp[0] != 0) {
      snprintf(loc, sizeof(loc), "http://%u.%u.%u.%u/", apIp[0], apIp[1], apIp[2], apIp[3]);
    } else {
      snprintf(loc, sizeof(loc), "/");
    }
  }
  server_.sendHeader("Location", loc, true);
  server_.send(302, "text/plain", "");
}

void WebDashboard::handleNotFound() {
  if (server_.method() == HTTP_OPTIONS) {
    sendCorsHeaders();
    server_.send(204, "text/plain", "");
    return;
  }
  const String& uri = server_.uri();
  if (uri.startsWith("/api/")) {
    sendJsonError(404, "not_found");
    return;
  }
  handleCaptiveRedirect();
}

// ============================================================================
// GET /api/status
// ============================================================================
void WebDashboard::handleGetStatus() {
  JsonDocument doc;
  doc["ok"] = true;
  doc["uptimeMs"] = millis();
  doc["freeHeap"] = ESP.getFreeHeap();

  // Display & Scene
  JsonObject disp = doc["display"].to<JsonObject>();
  disp["width"] = (ctx_ && ctx_->renderer) ? ctx_->renderer->width() : DISPLAY_W;
  disp["height"] = (ctx_ && ctx_->renderer) ? ctx_->renderer->height() : DISPLAY_H;
  disp["brightness"] = (ctx_ && ctx_->renderer)
                           ? ctx_->renderer->brightness()
                           : (ctx_ && ctx_->storage
                                  ? static_cast<uint8_t>(
                                        ctx_->storage->getU32(NvsNs::SYS, NvsKey::BRIGHTNESS, 180))
                                  : 180);
  disp["sceneId"] = (ctx_ && ctx_->scenes) ? static_cast<uint8_t>(ctx_->scenes->currentSceneId()) : 0;

  char activeImg[MAX_CUSTOM_NAME_LEN] = {0};
  if (ctx_ && ctx_->storage) {
    ctx_->storage->getString(NvsNs::SYS, NvsKey::ACTIVE_IMG, activeImg, sizeof(activeImg), "");
  }
  disp["activeImage"] = activeImg;

  // Pet state
  JsonObject pet = doc["pet"].to<JsonObject>();
  if (ctx_ && ctx_->pet) {
    const PetState& ps = ctx_->pet->state();
    pet["name"] = ps.name;
    pet["species"] = static_cast<uint8_t>(ps.species);
    pet["hat"] = static_cast<uint8_t>(ps.hat);
    pet["expression"] = static_cast<uint8_t>(ps.expression);
    pet["hunger"] = ps.hunger;
    pet["energy"] = ps.energy;
    pet["happiness"] = ps.happiness;
    pet["coins"] = ps.coins;
    pet["xp"] = ps.xp;
    pet["level"] = ps.level;
    pet["unlockedMask"] = ps.unlockedMask;
  }

  // Battery & Power
  JsonObject bat = doc["battery"].to<JsonObject>();
  if (ctx_ && ctx_->power) {
    const BatterySnapshot bs = ctx_->power->battery();
    bat["voltageMv"] = bs.voltageMv;
    bat["percent"] = bs.percent;
    bat["chargingSuspected"] = bs.chargingSuspected;
    bat["tier"] = static_cast<uint8_t>(bs.tier);
    bat["tierName"] = powerTierName(bs.tier);
  }

  // Motion & Steps
  JsonObject motion = doc["motion"].to<JsonObject>();
  if (ctx_ && ctx_->motion) {
    const ImuSnapshot imu = ctx_->motion->getSnapshot();
    motion["steps"] = imu.stepCount;
    motion["sensorHealthy"] = imu.sensorHealthy;
    motion["isUpsideDown"] = imu.isUpsideDown;
    motion["isStill"] = imu.isStill;
    motion["pitchDeg"] = imu.pitchDeg;
    motion["rollDeg"] = imu.rollDeg;
    motion["whoAmI"] = imu.whoAmI;
  }

  // Time
  JsonObject tm = doc["time"].to<JsonObject>();
  if (ctx_ && ctx_->time) {
    const TimeSnapshot ts = ctx_->time->now();
    tm["epochSec"] = ts.epochSec;
    tm["tzOffsetSec"] = ts.tzOffsetSec;
    tm["driftPpm"] = ts.driftPpm;
    tm["timeValid"] = ts.timeValid;
    tm["isNightTime"] = ctx_->time->isNightTime();
  }

  // Network & Weather
  JsonObject wifi = doc["wifi"].to<JsonObject>();
  if (ctx_ && ctx_->net) {
    wifi["radioMode"] = static_cast<uint8_t>(ctx_->net->radioMode());
    wifi["connected"] = ctx_->net->isWifiConnected();
    wifi["ip"] = ctx_->net->ipAddress() ? ctx_->net->ipAddress() : "";
    wifi["rssiDbm"] = ctx_->net->rssiDbm();
    wifi["quote"] = ctx_->net->dailyQuote() ? ctx_->net->dailyQuote() : "";

    const WeatherSnapshot ws = ctx_->net->weather();
    JsonObject w = doc["weather"].to<JsonObject>();
    w["valid"] = ws.valid;
    w["tempC"] = ws.tempC;
    w["feelsLikeC"] = ws.feelsLikeC;
    w["weatherCode"] = ws.weatherCode;
    w["aqiUs"] = ws.aqiUs;
    w["hiTempC"] = ws.hiTempC;
    w["loTempC"] = ws.loTempC;
  }

  // 16-Game High Scores (keys "g00".."g15" in NvsNs::SCORES)
  JsonArray scores = doc["highScores"].to<JsonArray>();
  char keyBuf[8];
  for (uint8_t i = 0; i < kNumGames; ++i) {
    snprintf(keyBuf, sizeof(keyBuf), "g%02u", static_cast<unsigned>(i));
    uint32_t sc = (ctx_ && ctx_->storage) ? ctx_->storage->getU32(NvsNs::SCORES, keyBuf, 0) : 0;
    scores.add(sc);
  }

  String out;
  out.reserve(1024);
  serializeJson(doc, out);
  sendJson(200, out.c_str());
}

// ============================================================================
// POST /api/pet
// ============================================================================
void WebDashboard::handlePostPet() {
  if (!ctx_ || !ctx_->pet) {
    sendJsonError(503, "pet_service_unavailable");
    return;
  }

  JsonDocument req;
  DeserializationError err = deserializeJson(req, server_.arg("plain"));
  if (err) {
    sendJsonError(400, "invalid_json");
    return;
  }

  bool changed = false;

  if (req["name"].is<const char*>()) {
    const char* rawName = req["name"];
    if (rawName && rawName[0] != '\0') {
      char cleanName[16];
      strncpy(cleanName, rawName, sizeof(cleanName) - 1);
      cleanName[sizeof(cleanName) - 1] = '\0';
      trimWhitespace(cleanName);
      if (cleanName[0] != '\0') {
        ctx_->pet->setName(cleanName);
        changed = true;
      }
    }
  }

  if (req["species"].is<int>()) {
    const int sp = req["species"].as<int>();
    if (sp >= 0 && sp < static_cast<int>(PetSpecies::COUNT)) {
      ctx_->pet->setSpecies(static_cast<PetSpecies>(sp));
      changed = true;
    }
  }

  if (req["hat"].is<int>()) {
    const int ht = req["hat"].as<int>();
    if (ht >= 0 && ht < static_cast<int>(PetHat::COUNT)) {
      ctx_->pet->setHat(static_cast<PetHat>(ht));
      changed = true;
    }
  }

  if (req["action"].is<const char*>()) {
    const char* action = req["action"];
    if (strcmp(action, "feed") == 0) {
      const uint8_t amt = static_cast<uint8_t>(clampVal<int>(req["amount"] | 25, 1, 100));
      ctx_->pet->feed(amt);
      if (ctx_->scenes) ctx_->scenes->showToast("Yum! Fed", 1500);
      changed = true;
    } else if (strcmp(action, "pet") == 0 || strcmp(action, "gentle") == 0) {
      ctx_->pet->petTouch(true);
      if (ctx_->scenes) ctx_->scenes->showToast("Happy Pet!", 1500);
      changed = true;
    } else if (strcmp(action, "boop") == 0 || strcmp(action, "play") == 0) {
      ctx_->pet->petTouch(false);
      if (ctx_->scenes) ctx_->scenes->showToast("Boop!", 1500);
      changed = true;
    }
  }

  if (req["expression"].is<int>()) {
    const int expr = req["expression"].as<int>();
    if (expr >= 0 && expr < static_cast<int>(PetExpression::COUNT)) {
      const uint32_t durMs = static_cast<uint32_t>(clampVal<int>(req["durationMs"] | 3500, 500, 15000));
      ctx_->pet->triggerExpression(static_cast<PetExpression>(expr), durMs);
      changed = true;
    }
  }

  if (changed) {
    ctx_->pet->saveIfDirty();
    if (ctx_->bus) {
      Event ev{};
      ev.type = EventType::PET_MOOD_CHANGED;
      ev.timestampMs = millis();
      ctx_->bus->publish(ev);
    }
  }

  JsonDocument res;
  res["ok"] = true;
  const PetState& ps = ctx_->pet->state();
  JsonObject pet = res["pet"].to<JsonObject>();
  pet["name"] = ps.name;
  pet["species"] = static_cast<uint8_t>(ps.species);
  pet["hat"] = static_cast<uint8_t>(ps.hat);
  pet["expression"] = static_cast<uint8_t>(ps.expression);
  pet["hunger"] = ps.hunger;
  pet["energy"] = ps.energy;
  pet["happiness"] = ps.happiness;
  pet["coins"] = ps.coins;
  pet["xp"] = ps.xp;
  pet["level"] = ps.level;

  char out[384];
  serializeJson(res, out, sizeof(out));
  sendJson(200, out);
}

// ============================================================================
// GET /api/contacts
// ============================================================================
void WebDashboard::handleGetContacts() {
  JsonDocument doc;
  doc["ok"] = true;

  char vipCsv[kVipCsvMaxLen] = {0};
  uint8_t mask = kDefaultNotifMask;

  if (ctx_ && ctx_->notifs) {
    ctx_->notifs->getWhatsAppVipListCsv(vipCsv, sizeof(vipCsv));
    mask = ctx_->notifs->categoryMask();
  } else if (ctx_ && ctx_->storage) {
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::WA_VIP_CSV, vipCsv, sizeof(vipCsv), "");
    mask = static_cast<uint8_t>(
        ctx_->storage->getU32(NvsNs::NOTIFY, NvsKey::NOTIF_MASK, kDefaultNotifMask));
  }

  doc["waVipCsv"] = vipCsv;
  doc["vipMaxLen"] = static_cast<unsigned>(kVipCsvMaxLen - 1);
  JsonArray vipArr = doc["vipList"].to<JsonArray>();

  // Parse CSV into trimmed chip array
  char scratch[kVipCsvMaxLen];
  strncpy(scratch, vipCsv, sizeof(scratch) - 1);
  scratch[sizeof(scratch) - 1] = '\0';
  char* savePtr = nullptr;
  char* tok = strtok_r(scratch, ",", &savePtr);
  while (tok != nullptr) {
    trimWhitespace(tok);
    if (tok[0] != '\0') {
      vipArr.add(tok);
    }
    tok = strtok_r(nullptr, ",", &savePtr);
  }

  doc["mask"] = mask;
  JsonObject sw = doc["switches"].to<JsonObject>();
  sw["call"] = (mask & NOTIF_BIT_CALL) != 0;
  sw["waVip"] = (mask & NOTIF_BIT_WA_VIP) != 0;
  sw["waOther"] = (mask & NOTIF_BIT_WA_OTHER) != 0;
  sw["email"] = (mask & NOTIF_BIT_EMAIL) != 0;
  sw["app"] = (mask & NOTIF_BIT_APP) != 0;

  // Recent notification inbox history
  JsonArray hist = doc["history"].to<JsonArray>();
  if (ctx_ && ctx_->notifs) {
    const uint8_t count = ctx_->notifs->historyCount();
    const uint8_t limit = count > 10 ? 10 : count;
    for (uint8_t i = 0; i < limit; ++i) {
      const NotificationItem* item = ctx_->notifs->historyAt(i);
      if (!item) continue;
      JsonObject obj = hist.add<JsonObject>();
      obj["category"] = notifCategoryName(item->category);
      obj["priority"] = static_cast<uint8_t>(item->priority);
      obj["sender"] = item->sender;
      obj["body"] = item->body;
      obj["unread"] = item->unread;
      obj["receivedAtMs"] = item->receivedAtMs;
    }
  }

  String out;
  out.reserve(1024);
  serializeJson(doc, out);
  sendJson(200, out.c_str());
}

// ============================================================================
// POST /api/contacts
// ============================================================================
void WebDashboard::handlePostContacts() {
  JsonDocument req;
  DeserializationError err = deserializeJson(req, server_.arg("plain"));
  if (err) {
    sendJsonError(400, "invalid_json");
    return;
  }

  char vipCsv[kVipCsvMaxLen] = {0};
  bool vipUpdated = false;
  bool vipTruncated = false;

  if (req["vipList"].is<JsonArray>()) {
    size_t pos = 0;
    JsonArray arr = req["vipList"].as<JsonArray>();
    for (JsonVariant v : arr) {
      const char* item = v.as<const char*>();
      if (!item) continue;
      char clean[40];
      size_t ci = 0;
      for (size_t i = 0; item[i] != '\0' && ci + 1 < sizeof(clean); ++i) {
        char c = item[i];
        if (c == ',' || c == '\r' || c == '\n') continue;
        clean[ci++] = c;
      }
      clean[ci] = '\0';
      trimWhitespace(clean);
      if (clean[0] == '\0') continue;

      const size_t itemLen = strlen(clean);
      const size_t needed = (pos > 0 ? 1U : 0U) + itemLen;
      if (pos + needed >= sizeof(vipCsv)) {
        vipTruncated = true;
        break;
      }
      if (pos > 0) vipCsv[pos++] = ',';
      memcpy(vipCsv + pos, clean, itemLen);
      pos += itemLen;
      vipCsv[pos] = '\0';
    }
    vipUpdated = true;
  } else if (req["waVipCsv"].is<const char*>()) {
    const char* rawCsv = req["waVipCsv"];
    const char* src = rawCsv ? rawCsv : "";
    if (strlen(src) >= sizeof(vipCsv)) {
      vipTruncated = true;
    }
    strncpy(vipCsv, src, sizeof(vipCsv) - 1);
    vipCsv[sizeof(vipCsv) - 1] = '\0';
    if (vipTruncated) {
      // Avoid leaving a half-truncated trailing contact name that could over-match
      char* lastComma = strrchr(vipCsv, ',');
      if (lastComma != nullptr) {
        *lastComma = '\0';
      }
    }
    vipUpdated = true;
  }

  if (vipUpdated) {
    if (ctx_ && ctx_->notifs) {
      // NotificationService::setWhatsAppVipListCsv() already persists to NVS
      ctx_->notifs->setWhatsAppVipListCsv(vipCsv);
    } else if (ctx_ && ctx_->storage) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::WA_VIP_CSV, vipCsv);
    }
  }

  // Category switches
  uint8_t currentMask = kDefaultNotifMask;
  if (ctx_ && ctx_->notifs) {
    currentMask = ctx_->notifs->categoryMask();
  } else if (ctx_ && ctx_->storage) {
    currentMask = static_cast<uint8_t>(
        ctx_->storage->getU32(NvsNs::NOTIFY, NvsKey::NOTIF_MASK, kDefaultNotifMask));
  }

  bool maskUpdated = false;
  if (req["mask"].is<int>()) {
    currentMask = static_cast<uint8_t>(req["mask"].as<int>() & 0x1F);
    maskUpdated = true;
  }

  JsonObject sw = req["switches"].is<JsonObject>() ? req["switches"].as<JsonObject>() : req.as<JsonObject>();
  auto applyBit = [&](const char* key, uint8_t bit) {
    if (sw[key].is<bool>()) {
      if (sw[key].as<bool>()) {
        currentMask |= bit;
      } else {
        currentMask &= static_cast<uint8_t>(~bit);
      }
      maskUpdated = true;
    }
  };
  applyBit("call", NOTIF_BIT_CALL);
  applyBit("waVip", NOTIF_BIT_WA_VIP);
  applyBit("waOther", NOTIF_BIT_WA_OTHER);
  applyBit("email", NOTIF_BIT_EMAIL);
  applyBit("app", NOTIF_BIT_APP);

  if (maskUpdated) {
    if (ctx_ && ctx_->notifs) {
      // NotificationService::setCategoryMask() already persists to NVS
      ctx_->notifs->setCategoryMask(currentMask);
    } else if (ctx_ && ctx_->storage) {
      ctx_->storage->putU32(NvsNs::NOTIFY, NvsKey::NOTIF_MASK, currentMask);
    }
  }

  if ((vipUpdated || maskUpdated) && ctx_ && ctx_->scenes) {
    ctx_->scenes->showToast(vipTruncated ? "VIP List Trimmed" : "Contacts Saved", 1400);
  }

  // Optional live test notification trigger
  bool testSent = false;
  bool testAccepted = false;
  if (req["testNotif"].is<JsonObject>() || (req["test"].is<bool>() && req["test"].as<bool>())) {
    JsonObject tn = req["testNotif"].is<JsonObject>() ? req["testNotif"].as<JsonObject>()
                                                      : req.as<JsonObject>();
    NotifCategory cat = NotifCategory::WHATSAPP;
    if (tn["category"].is<const char*>()) {
      cat = parseNotifCategory(tn["category"].as<const char*>(), NotifCategory::WHATSAPP);
    } else if (tn["category"].is<int>()) {
      int ci = tn["category"].as<int>();
      if (ci >= 0 && ci <= static_cast<int>(NotifCategory::SYSTEM)) {
        cat = static_cast<NotifCategory>(ci);
      }
    }
    const char* sender = tn["sender"] | "Web Test";
    const char* body = tn["body"] | "Hello from Pocket Pet Dashboard!";
    const bool bypassVip = tn["bypassVip"] | false;

    testSent = true;
    if (ctx_ && ctx_->notifs) {
      testAccepted = ctx_->notifs->ingest(cat, sender, body, bypassVip);
    }
  }

  JsonDocument res;
  res["ok"] = true;
  res["mask"] = currentMask;
  if (vipUpdated) {
    res["waVipCsv"] = vipCsv;
    res["vipMaxLen"] = static_cast<unsigned>(kVipCsvMaxLen - 1);
    res["vipTruncated"] = vipTruncated;
    if (vipTruncated) {
      res["notice"] = "VIP list exceeded 191-byte limit and was truncated";
    }
  }
  if (testSent) {
    res["testSent"] = true;
    res["testAccepted"] = testAccepted;
  }

  char out[640];
  serializeJson(res, out, sizeof(out));
  sendJson(200, out);
}

// ============================================================================
// GET /api/settings
// ============================================================================
void WebDashboard::handleGetSettings() {
  JsonDocument doc;
  doc["ok"] = true;

  uint8_t brightness = 180;
  uint8_t touchSens = 3;
  uint8_t motionSens = 3;
  int32_t tzOffsetSec = 0;
  uint8_t alarmHour = 7;
  uint8_t alarmMinute = 30;
  bool alarmEnabled = false;

  if (ctx_ && ctx_->storage) {
    brightness = static_cast<uint8_t>(ctx_->storage->getU32(NvsNs::SYS, NvsKey::BRIGHTNESS, 180));
    touchSens = static_cast<uint8_t>(ctx_->storage->getU32(NvsNs::SYS, NvsKey::TOUCH_SENS, 3));
    motionSens = static_cast<uint8_t>(ctx_->storage->getU32(NvsNs::SYS, NvsKey::MOTION_SENS, 3));
    tzOffsetSec = ctx_->storage->getI32(NvsNs::SYS, NvsKey::TZ_OFFSET, 0);
    unpackAlarm(ctx_->storage->getU32(NvsNs::SYS, NvsKey::ALARM_PACK, packAlarm(7, 30, false)),
                alarmHour, alarmMinute, alarmEnabled);
  }
  if (ctx_ && ctx_->renderer) brightness = ctx_->renderer->brightness();
  if (ctx_ && ctx_->input) touchSens = ctx_->input->sensitivity();
  if (ctx_ && ctx_->motion) motionSens = ctx_->motion->sensitivity();
  if (ctx_ && ctx_->time) {
    tzOffsetSec = ctx_->time->now().tzOffsetSec;
    ctx_->time->getAlarm(alarmHour, alarmMinute, alarmEnabled);
  }

  doc["brightness"] = brightness;
  doc["touchSens"] = touchSens;
  doc["motionSens"] = motionSens;
  doc["tzOffsetSec"] = tzOffsetSec;
  doc["alarmHour"] = alarmHour;
  doc["alarmMinute"] = alarmMinute;
  doc["alarmEnabled"] = alarmEnabled;

  // Widgets & Cloud integrations
  int32_t latE4 = 0;
  int32_t lonE4 = 0;
  char ticker[24] = {0};
  char ntfyTopic[64] = {0};
  char tgToken[96] = {0};
  char tgChat[32] = {0};
  char discordUrl[160] = {0};
  char mqttHost[64] = {0};

  if (ctx_ && ctx_->storage) {
    latE4 = ctx_->storage->getI32(NvsNs::WIDGETS, NvsKey::LAT_E4, 0);
    lonE4 = ctx_->storage->getI32(NvsNs::WIDGETS, NvsKey::LON_E4, 0);
    ctx_->storage->getString(NvsNs::WIDGETS, NvsKey::TICKER_SYM, ticker, sizeof(ticker), "BTC-USD");
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::NTFY_TOPIC, ntfyTopic, sizeof(ntfyTopic), "");
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::TG_TOKEN, tgToken, sizeof(tgToken), "");
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::TG_CHAT, tgChat, sizeof(tgChat), "");
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::DISCORD_URL, discordUrl, sizeof(discordUrl), "");
    ctx_->storage->getString(NvsNs::NOTIFY, NvsKey::MQTT_HOST, mqttHost, sizeof(mqttHost), "");
  }

  doc["lat"] = static_cast<double>(latE4) / 10000.0;
  doc["lon"] = static_cast<double>(lonE4) / 10000.0;
  doc["ticker"] = ticker;
  doc["ntfyTopic"] = ntfyTopic;
  doc["tgToken"] = tgToken;
  doc["tgChat"] = tgChat;
  doc["discordUrl"] = discordUrl;
  doc["mqttHost"] = mqttHost;

  // Saved Wi-Fi SSIDs (passwords intentionally never exposed)
  JsonArray ssids = doc["wifiSsids"].to<JsonArray>();
  if (ctx_ && ctx_->storage) {
    char keyBuf[10];
    char ssidBuf[36];
    for (uint32_t i = 0; i < 4; ++i) {
      snprintf(keyBuf, sizeof(keyBuf), "ssid%u", static_cast<unsigned>(i));
      ssidBuf[0] = '\0';
      ctx_->storage->getString(NvsNs::WIFI, keyBuf, ssidBuf, sizeof(ssidBuf), "");
      if (ssidBuf[0] != '\0') {
        ssids.add(ssidBuf);
      }
    }
  }

  String out;
  out.reserve(1024);
  serializeJson(doc, out);
  sendJson(200, out.c_str());
}

// ============================================================================
// POST /api/settings
// ============================================================================
void WebDashboard::handlePostSettings() {
  JsonDocument req;
  DeserializationError err = deserializeJson(req, server_.arg("plain"));
  if (err) {
    sendJsonError(400, "invalid_json");
    return;
  }

  // Factory reset (requires explicit confirm: "RESET")
  if (req["factoryReset"].is<bool>() && req["factoryReset"].as<bool>()) {
    const char* confirm = req["confirm"] | "";
    if (strcmp(confirm, "RESET") != 0) {
      sendJsonError(400, "confirm_reset_required");
      return;
    }
    bool resetOk = false;
    if (ctx_ && ctx_->storage) {
      resetOk = ctx_->storage->factoryReset();
    }
    if (!resetOk) {
      sendJsonError(500, "factory_reset_failed");
      return;
    }
    if (ctx_ && ctx_->scenes) {
      ctx_->scenes->showToast("Factory Reset!", 1200);
    }
    pendingReboot_ = true;
    rebootAtMs_ = millis() + kRebootDelayMs;
    sendJson(200, "{\"ok\":true,\"rebooting\":true,\"message\":\"Factory reset complete. Rebooting...\"}");
    return;
  }

  JsonDocument res;
  res["ok"] = true;

  // Brightness
  if (req["brightness"].is<int>()) {
    const uint8_t b = static_cast<uint8_t>(clampVal<int>(req["brightness"].as<int>(), 0, 255));
    if (ctx_ && ctx_->renderer) ctx_->renderer->setBrightness(b);
    if (ctx_ && ctx_->storage) ctx_->storage->putU32(NvsNs::SYS, NvsKey::BRIGHTNESS, b);
  }

  // Touch sensitivity (1..5)
  if (req["touchSens"].is<int>()) {
    const uint8_t ts = static_cast<uint8_t>(clampVal<int>(req["touchSens"].as<int>(), 1, 5));
    if (ctx_ && ctx_->input) ctx_->input->setSensitivity(ts);
    if (ctx_ && ctx_->storage) ctx_->storage->putU32(NvsNs::SYS, NvsKey::TOUCH_SENS, ts);
  }

  // Motion sensitivity (1..5)
  if (req["motionSens"].is<int>()) {
    const uint8_t ms = static_cast<uint8_t>(clampVal<int>(req["motionSens"].as<int>(), 1, 5));
    if (ctx_ && ctx_->motion) ctx_->motion->setSensitivity(ms);
    if (ctx_ && ctx_->storage) ctx_->storage->putU32(NvsNs::SYS, NvsKey::MOTION_SENS, ms);
  }

  // Timezone offset (seconds)
  if (req["tzOffsetSec"].is<int32_t>() || req["tzOffsetSec"].is<long>()) {
    const int32_t tz = clampVal<int32_t>(req["tzOffsetSec"].as<int32_t>(), -43200, 50400);
    if (ctx_ && ctx_->time) ctx_->time->setTimezoneOffset(tz);
    if (ctx_ && ctx_->storage) ctx_->storage->putI32(NvsNs::SYS, NvsKey::TZ_OFFSET, tz);
  }

  // Direct time sync from browser clock (super handy offline on SoftAP)
  if (req["syncTimeEpoch"].is<int64_t>() || req["syncTimeEpoch"].is<long long>() ||
      req["syncTimeEpoch"].is<double>()) {
    const int64_t epoch = static_cast<int64_t>(req["syncTimeEpoch"].as<double>());
    if (epoch > 1700000000LL && ctx_ && ctx_->time) {
      ctx_->time->applyNtpSync(epoch);
      res["timeSynced"] = true;
    }
  }

  // Alarm H:M / enabled
  if (req["alarmHour"].is<int>() || req["alarmMinute"].is<int>() || req["alarmEnabled"].is<bool>()) {
    uint8_t h = 7;
    uint8_t m = 30;
    bool en = false;
    if (ctx_ && ctx_->time) {
      ctx_->time->getAlarm(h, m, en);
    } else if (ctx_ && ctx_->storage) {
      unpackAlarm(ctx_->storage->getU32(NvsNs::SYS, NvsKey::ALARM_PACK, packAlarm(7, 30, false)),
                  h, m, en);
    }
    if (req["alarmHour"].is<int>()) h = static_cast<uint8_t>(clampVal<int>(req["alarmHour"].as<int>(), 0, 23));
    if (req["alarmMinute"].is<int>()) m = static_cast<uint8_t>(clampVal<int>(req["alarmMinute"].as<int>(), 0, 59));
    if (req["alarmEnabled"].is<bool>()) en = req["alarmEnabled"].as<bool>();

    if (ctx_ && ctx_->time) ctx_->time->setAlarm(h, m, en);
    if (ctx_ && ctx_->storage) {
      ctx_->storage->putU32(NvsNs::SYS, NvsKey::ALARM_PACK, packAlarm(h, m, en));
    }
  }

  // Weather coordinates & ticker
  if (ctx_ && ctx_->storage) {
    if (req["lat"].is<double>() || req["lat"].is<float>() || req["lat"].is<int>()) {
      const double lat = clampVal<double>(req["lat"].as<double>(), -90.0, 90.0);
      ctx_->storage->putI32(NvsNs::WIDGETS, NvsKey::LAT_E4, static_cast<int32_t>(lround(lat * 10000.0)));
    }
    if (req["lon"].is<double>() || req["lon"].is<float>() || req["lon"].is<int>()) {
      const double lon = clampVal<double>(req["lon"].as<double>(), -180.0, 180.0);
      ctx_->storage->putI32(NvsNs::WIDGETS, NvsKey::LON_E4, static_cast<int32_t>(lround(lon * 10000.0)));
    }
    if (req["ticker"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::WIDGETS, NvsKey::TICKER_SYM, req["ticker"].as<const char*>());
    }
    if (req["ntfyTopic"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::NTFY_TOPIC, req["ntfyTopic"].as<const char*>());
    }
    if (req["tgToken"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::TG_TOKEN, req["tgToken"].as<const char*>());
    }
    if (req["tgChat"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::TG_CHAT, req["tgChat"].as<const char*>());
    }
    if (req["discordUrl"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::DISCORD_URL, req["discordUrl"].as<const char*>());
    }
    if (req["mqttHost"].is<const char*>()) {
      ctx_->storage->putString(NvsNs::NOTIFY, NvsKey::MQTT_HOST, req["mqttHost"].as<const char*>());
    }
  }

  // Add/update Wi-Fi network
  if (req["wifiSsid"].is<const char*>()) {
    const char* ssid = req["wifiSsid"];
    const char* pass = req["wifiPass"] | "";
    if (ssid && ssid[0] != '\0') {
      bool saved = false;
      if (ctx_ && ctx_->net) {
        saved = ctx_->net->saveWifiNetwork(ssid, pass);
      }
      res["wifiSaved"] = saved;
    }
  }

  // IMU Calibration
  if (req["calibrateImu"].is<bool>() && req["calibrateImu"].as<bool>()) {
    bool calOk = false;
    if (ctx_ && ctx_->motion) {
      calOk = ctx_->motion->calibrate();
    }
    res["imuCalibrated"] = calOk;
  }

  // Reset daily steps
  if (req["resetSteps"].is<bool>() && req["resetSteps"].as<bool>()) {
    if (ctx_ && ctx_->motion) {
      ctx_->motion->resetDailySteps();
      res["stepsReset"] = true;
    }
  }

  if (ctx_ && ctx_->scenes) {
    ctx_->scenes->showToast("Settings Saved", 1400);
  }

  char out[256];
  serializeJson(res, out, sizeof(out));
  sendJson(200, out);
}

// ============================================================================
// GET /api/images
// ============================================================================
void WebDashboard::handleGetImages() {
  if (!ctx_ || !ctx_->storage) {
    sendJsonError(503, "storage_unavailable");
    return;
  }

  // Optional single-frame preview fetch: GET /api/images?preview=<name>&frame=<idx>
  if (server_.hasArg("preview")) {
    char cleanName[MAX_CUSTOM_NAME_LEN];
    if (!sanitizeImageName(server_.arg("preview").c_str(), cleanName, sizeof(cleanName))) {
      sendJsonError(400, "invalid_image_name");
      return;
    }
    const uint8_t frameIdx = static_cast<uint8_t>(
        clampVal<int>(server_.arg("frame").toInt(), 0, static_cast<int>(kMaxAnimFrames) - 1));
    uint8_t frameBuf[OLED_FB_BYTES];
    uint8_t totalFrames = 1;
    uint16_t delayMs = kDefaultFrameDelayMs;
    if (!ctx_->storage->loadCustomImageFrame(cleanName, frameIdx, frameBuf, &totalFrames, &delayMs)) {
      sendJsonError(404, "image_not_found");
      return;
    }

    char* hexBuf = static_cast<char*>(malloc(OLED_FB_BYTES * 2 + 1));
    if (!hexBuf) {
      sendJsonError(500, "out_of_memory");
      return;
    }
    encodeBytesToHex(frameBuf, OLED_FB_BYTES, hexBuf);

    JsonDocument doc;
    doc["ok"] = true;
    doc["name"] = cleanName;
    doc["frame"] = frameIdx;
    doc["frames"] = totalFrames;
    doc["delayMs"] = delayMs;
    doc["width"] = DISPLAY_W;
    doc["height"] = DISPLAY_H;
    doc["dataHex"] = hexBuf;

    String out;
    out.reserve(OLED_FB_BYTES * 2 + 160);
    serializeJson(doc, out);
    free(hexBuf);
    sendJson(200, out.c_str());
    return;
  }

  CustomImageMeta list[MAX_CUSTOM_IMAGES];
  const uint8_t count = ctx_->storage->listCustomImages(list, MAX_CUSTOM_IMAGES);

  char activeImg[MAX_CUSTOM_NAME_LEN] = {0};
  ctx_->storage->getString(NvsNs::SYS, NvsKey::ACTIVE_IMG, activeImg, sizeof(activeImg), "");

  JsonDocument doc;
  doc["ok"] = true;
  doc["maxImages"] = MAX_CUSTOM_IMAGES;
  doc["displayW"] = DISPLAY_W;
  doc["displayH"] = DISPLAY_H;
  doc["active"] = activeImg;

  JsonArray arr = doc["images"].to<JsonArray>();
  for (uint8_t i = 0; i < count; ++i) {
    JsonObject obj = arr.add<JsonObject>();
    obj["name"] = list[i].name;
    obj["frames"] = list[i].frames;
    obj["delayMs"] = list[i].frameDelayMs;
    obj["active"] = (strcmp(list[i].name, activeImg) == 0);
  }

  String out;
  out.reserve(768);
  serializeJson(doc, out);
  sendJson(200, out.c_str());
}

// ============================================================================
// POST /api/images (Supports multipart raw binary AND JSON dataHex AND activateOnly)
// ============================================================================
void WebDashboard::resetImgUpload() {
  if (imgUploadBuf_) {
    free(imgUploadBuf_);
    imgUploadBuf_ = nullptr;
  }
  imgUploadCap_ = 0;
  imgUploadLen_ = 0;
  imgUploadActive_ = false;
  imgUploadOverflow_ = false;
}

void WebDashboard::handleImagesUpload() {
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    resetImgUpload();
    imgUploadActive_ = true;

    // Allocate dynamically based on requested frames (default 1 frame = OLED_FB_BYTES)
    // rather than blindly reserving 16 KB for every 1 KB static image upload.
    size_t initCap = OLED_FB_BYTES;
    if (server_.hasArg("frames")) {
      const int reqFrames = server_.arg("frames").toInt();
      if (reqFrames >= 1 && reqFrames <= static_cast<int>(kMaxAnimFrames)) {
        initCap = static_cast<size_t>(reqFrames) * OLED_FB_BYTES;
      }
    }

    imgUploadBuf_ = static_cast<uint8_t*>(malloc(initCap));
    if (!imgUploadBuf_) {
      imgUploadCap_ = 0;
      imgUploadOverflow_ = true;
    } else {
      imgUploadCap_ = initCap;
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!imgUploadActive_ || imgUploadOverflow_ || upload.currentSize == 0) return;

    if (upload.currentSize > kMaxImageUploadBytes ||
        imgUploadLen_ > kMaxImageUploadBytes - upload.currentSize) {
      // Free buffer immediately on oversized upload while preserving overflow status for POST handler
      resetImgUpload();
      imgUploadActive_ = true;
      imgUploadOverflow_ = true;
      return;
    }

    const size_t needed = imgUploadLen_ + upload.currentSize;
    if (!imgUploadBuf_ || needed > imgUploadCap_) {
      // Grow in whole-frame (OLED_FB_BYTES) increments up to kMaxImageUploadBytes
      size_t newCap = ((needed + OLED_FB_BYTES - 1U) / OLED_FB_BYTES) * OLED_FB_BYTES;
      if (newCap < imgUploadCap_ + OLED_FB_BYTES) {
        newCap = imgUploadCap_ + OLED_FB_BYTES;
      }
      if (newCap > kMaxImageUploadBytes) {
        newCap = kMaxImageUploadBytes;
      }

      uint8_t* grown = static_cast<uint8_t*>(realloc(imgUploadBuf_, newCap));
      if (!grown) {
        // realloc failure leaves original imgUploadBuf_ intact; free cleanly via resetImgUpload()
        resetImgUpload();
        imgUploadActive_ = true;
        imgUploadOverflow_ = true;
        return;
      }
      imgUploadBuf_ = grown;
      imgUploadCap_ = newCap;
    }

    memcpy(imgUploadBuf_ + imgUploadLen_, upload.buf, upload.currentSize);
    imgUploadLen_ += upload.currentSize;
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    resetImgUpload();
  }
}

void WebDashboard::handlePostImages() {
  if (!ctx_ || !ctx_->storage) {
    resetImgUpload();
    sendJsonError(503, "storage_unavailable");
    return;
  }

  char cleanName[MAX_CUSTOM_NAME_LEN] = {0};
  uint8_t frames = 1;
  uint16_t delayMs = kDefaultFrameDelayMs;
  bool activate = true;

  // Path 1: Multipart raw binary upload (lossless for 0x00 bytes, low RAM)
  if (imgUploadActive_) {
    if (imgUploadOverflow_ || !imgUploadBuf_) {
      resetImgUpload();
      sendJsonError(413, "image_too_large_or_oom");
      return;
    }

    const String rawName = server_.hasArg("name") ? server_.arg("name") : String("custom");
    if (!sanitizeImageName(rawName.c_str(), cleanName, sizeof(cleanName))) {
      resetImgUpload();
      sendJsonError(400, "invalid_image_name");
      return;
    }

    if (imgUploadLen_ == 0 || (imgUploadLen_ % OLED_FB_BYTES) != 0) {
      resetImgUpload();
      sendJsonError(400, "invalid_frame_byte_length");
      return;
    }

    const size_t calcFrames = imgUploadLen_ / OLED_FB_BYTES;
    if (calcFrames == 0 || calcFrames > kMaxAnimFrames) {
      resetImgUpload();
      sendJsonError(400, "invalid_frame_count");
      return;
    }
    frames = static_cast<uint8_t>(calcFrames);
    if (server_.hasArg("delayMs")) {
      delayMs = static_cast<uint16_t>(clampVal<int>(server_.arg("delayMs").toInt(), 30, 5000));
    }
    if (server_.hasArg("activate")) {
      const String actArg = server_.arg("activate");
      activate = (actArg != "0" && actArg != "false");
    }

    const bool saved = ctx_->storage->saveCustomImage(cleanName, frames, delayMs, imgUploadBuf_, imgUploadLen_);
    resetImgUpload();

    if (!saved) {
      sendJsonError(500, "save_image_failed");
      return;
    }
  } else {
    // Path 2: JSON body (supports activateOnly OR dataHex upload)
    const String& body = server_.arg("plain");
    if (body.length() == 0) {
      sendJsonError(400, "empty_body");
      return;
    }

    JsonDocument req;
    DeserializationError err = deserializeJson(req, body);
    if (err) {
      sendJsonError(400, "invalid_json");
      return;
    }

    const char* rawName = req["name"] | "";
    if (!sanitizeImageName(rawName, cleanName, sizeof(cleanName))) {
      sendJsonError(400, "invalid_image_name");
      return;
    }

    activate = req["activate"] | true;

    // Activate existing image on OLED without re-uploading
    if (req["activateOnly"].is<bool>() && req["activateOnly"].as<bool>()) {
      ctx_->storage->putString(NvsNs::SYS, NvsKey::ACTIVE_IMG, cleanName);
      if (ctx_->bus) {
        Event ev{};
        ev.type = EventType::CUSTOM_IMAGE_UPDATED;
        ev.timestampMs = millis();
        ctx_->bus->publish(ev);
      }
      if (activate && ctx_->scenes) {
        ctx_->scenes->switchTo(SceneId::CUSTOM_GALLERY);
        ctx_->scenes->showToast(cleanName, 1400);
      }
      JsonDocument res;
      res["ok"] = true;
      res["active"] = cleanName;
      char out[160];
      serializeJson(res, out, sizeof(out));
      sendJson(200, out);
      return;
    }

    frames = static_cast<uint8_t>(clampVal<int>(req["frames"] | 1, 1, static_cast<int>(kMaxAnimFrames)));
    delayMs = static_cast<uint16_t>(clampVal<int>(req["delayMs"] | static_cast<int>(kDefaultFrameDelayMs), 30, 5000));

    const char* hexStr = req["dataHex"];
    if (!hexStr) {
      sendJsonError(400, "missing_dataHex");
      return;
    }

    const size_t expectedBytes = static_cast<size_t>(frames) * OLED_FB_BYTES;
    uint8_t* rawBuf = static_cast<uint8_t*>(malloc(expectedBytes));
    if (!rawBuf) {
      sendJsonError(500, "out_of_memory");
      return;
    }

    if (!decodeHexToBytes(hexStr, rawBuf, expectedBytes)) {
      free(rawBuf);
      sendJsonError(400, "invalid_hex_payload");
      return;
    }

    const bool saved = ctx_->storage->saveCustomImage(cleanName, frames, delayMs, rawBuf, expectedBytes);
    free(rawBuf);

    if (!saved) {
      sendJsonError(500, "save_image_failed");
      return;
    }
  }

  // Activate & switch keychain display to CUSTOM_GALLERY if requested
  if (activate) {
    ctx_->storage->putString(NvsNs::SYS, NvsKey::ACTIVE_IMG, cleanName);
    if (ctx_->scenes) {
      ctx_->scenes->switchTo(SceneId::CUSTOM_GALLERY);
      ctx_->scenes->showToast("Image Loaded!", 1500);
    }
  }

  if (ctx_->bus) {
    Event ev{};
    ev.type = EventType::CUSTOM_IMAGE_UPDATED;
    ev.timestampMs = millis();
    ctx_->bus->publish(ev);
  }

  JsonDocument res;
  res["ok"] = true;
  res["name"] = cleanName;
  res["frames"] = frames;
  res["delayMs"] = delayMs;
  res["activated"] = activate;

  char out[224];
  serializeJson(res, out, sizeof(out));
  sendJson(200, out);
}

// ============================================================================
// DELETE /api/images?name=...
// ============================================================================
void WebDashboard::handleDeleteImages() {
  if (!ctx_ || !ctx_->storage) {
    sendJsonError(503, "storage_unavailable");
    return;
  }

  char cleanName[MAX_CUSTOM_NAME_LEN];
  String rawName = server_.arg("name");
  if (rawName.length() == 0 && server_.hasArg("plain")) {
    JsonDocument req;
    if (deserializeJson(req, server_.arg("plain")) == DeserializationError::Ok &&
        req["name"].is<const char*>()) {
      rawName = req["name"].as<const char*>();
    }
  }

  if (!sanitizeImageName(rawName.c_str(), cleanName, sizeof(cleanName))) {
    sendJsonError(400, "invalid_image_name");
    return;
  }

  if (!ctx_->storage->deleteCustomImage(cleanName)) {
    sendJsonError(404, "delete_failed_or_not_found");
    return;
  }

  // Clear active image if it was the deleted one
  char activeImg[MAX_CUSTOM_NAME_LEN] = {0};
  ctx_->storage->getString(NvsNs::SYS, NvsKey::ACTIVE_IMG, activeImg, sizeof(activeImg), "");
  if (strcmp(activeImg, cleanName) == 0) {
    CustomImageMeta rem[MAX_CUSTOM_IMAGES];
    uint8_t remCount = ctx_->storage->listCustomImages(rem, MAX_CUSTOM_IMAGES);
    ctx_->storage->putString(NvsNs::SYS, NvsKey::ACTIVE_IMG, remCount > 0 ? rem[0].name : "");
  }

  if (ctx_->bus) {
    Event ev{};
    ev.type = EventType::CUSTOM_IMAGE_UPDATED;
    ev.timestampMs = millis();
    ctx_->bus->publish(ev);
  }

  JsonDocument res;
  res["ok"] = true;
  res["deleted"] = cleanName;
  char out[160];
  serializeJson(res, out, sizeof(out));
  sendJson(200, out);
}

// ============================================================================
// POST /api/ota (Streaming ESP32 Update)
// ============================================================================
void WebDashboard::handleOtaUpload() {
  HTTPUpload& upload = server_.upload();

  if (upload.status == UPLOAD_FILE_START) {
    otaInProgress_ = true;
    otaOk_ = false;
    otaBytesWritten_ = 0;
    otaError_[0] = '\0';

    if (ctx_ && ctx_->scenes) {
      ctx_->scenes->showToast("OTA Updating...", 5000);
    }

    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      snprintf(otaError_, sizeof(otaError_), "%s", Update.errorString());
      otaInProgress_ = false;
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (otaInProgress_ && Update.isRunning()) {
      const size_t written = Update.write(upload.buf, upload.currentSize);
      if (written != upload.currentSize) {
        snprintf(otaError_, sizeof(otaError_), "%s", Update.errorString());
        Update.abort();
        otaInProgress_ = false;
      } else {
        otaBytesWritten_ += written;
      }
      yield();
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (otaInProgress_) {
      if (Update.end(true)) {
        otaOk_ = true;
      } else {
        snprintf(otaError_, sizeof(otaError_), "%s", Update.errorString());
        otaOk_ = false;
      }
      otaInProgress_ = false;
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    otaInProgress_ = false;
    otaOk_ = false;
    snprintf(otaError_, sizeof(otaError_), "upload_aborted");
  }
}

void WebDashboard::handleOtaComplete() {
  if (otaOk_) {
    if (ctx_ && ctx_->scenes) {
      ctx_->scenes->showToast("OTA Done! Reboot", 1500);
    }
    JsonDocument res;
    res["ok"] = true;
    res["bytes"] = otaBytesWritten_;
    res["rebooting"] = true;
    res["message"] = "Firmware updated successfully. Rebooting keychain...";
    char out[224];
    serializeJson(res, out, sizeof(out));
    sendJson(200, out);

    pendingReboot_ = true;
    rebootAtMs_ = millis() + kRebootDelayMs;
  } else {
    sendJsonError(400, otaError_[0] ? otaError_ : "ota_failed");
  }
}

// ============================================================================
// Static Helpers
// ============================================================================
bool WebDashboard::sanitizeImageName(const char* raw, char* out, size_t outSize) {
  if (!raw || !out || outSize < 2) return false;
  size_t j = 0;
  for (size_t i = 0; raw[i] != '\0' && j + 1 < outSize; ++i) {
    const unsigned char c = static_cast<unsigned char>(raw[i]);
    if (isalnum(c) || c == '_' || c == '-') {
      out[j++] = static_cast<char>(c);
    } else if (c == ' ') {
      out[j++] = '_';
    }
  }
  out[j] = '\0';
  return j > 0;
}

bool WebDashboard::decodeHexToBytes(const char* hex, uint8_t* out, size_t expectedBytes) {
  if (!hex || !out) return false;
  size_t outIdx = 0;
  const char* p = hex;
  while (outIdx < expectedBytes) {
    while (*p && isspace(static_cast<unsigned char>(*p))) ++p;
    if (!p[0] || !p[1]) return false;
    const int hi = hexNibble(p[0]);
    const int lo = hexNibble(p[1]);
    if (hi < 0 || lo < 0) return false;
    out[outIdx++] = static_cast<uint8_t>((hi << 4) | lo);
    p += 2;
  }
  return outIdx == expectedBytes;
}

void WebDashboard::encodeBytesToHex(const uint8_t* in, size_t len, char* out) {
  static constexpr char kHex[] = "0123456789abcdef";
  for (size_t i = 0; i < len; ++i) {
    out[i * 2] = kHex[(in[i] >> 4) & 0x0F];
    out[i * 2 + 1] = kHex[in[i] & 0x0F];
  }
  out[len * 2] = '\0';
}

const char* WebDashboard::powerTierName(PowerTier tier) {
  switch (tier) {
    case PowerTier::NORMAL: return "NORMAL";
    case PowerTier::SAVER: return "SAVER";
    case PowerTier::CRITICAL: return "CRITICAL";
    case PowerTier::HIBERNATE: return "HIBERNATE";
    default: return "UNKNOWN";
  }
}

NotifCategory WebDashboard::parseNotifCategory(const char* s, NotifCategory fallback) {
  if (!s) return fallback;
  if (strcasecmp(s, "call") == 0) return NotifCategory::CALL;
  if (strcasecmp(s, "whatsapp") == 0 || strcasecmp(s, "wa") == 0) return NotifCategory::WHATSAPP;
  if (strcasecmp(s, "email") == 0) return NotifCategory::EMAIL;
  if (strcasecmp(s, "app") == 0) return NotifCategory::APP;
  if (strcasecmp(s, "telegram") == 0) return NotifCategory::TELEGRAM_CMD;
  if (strcasecmp(s, "system") == 0) return NotifCategory::SYSTEM;
  return fallback;
}

const char* WebDashboard::notifCategoryName(NotifCategory c) {
  switch (c) {
    case NotifCategory::CALL: return "call";
    case NotifCategory::WHATSAPP: return "whatsapp";
    case NotifCategory::EMAIL: return "email";
    case NotifCategory::APP: return "app";
    case NotifCategory::TELEGRAM_CMD: return "telegram";
    case NotifCategory::SYSTEM: return "system";
    default: return "app";
  }
}
