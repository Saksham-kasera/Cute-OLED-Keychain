#include "cloud_services.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "contracts/nvs_keys.h"

namespace {

// Compact offline pool of 16 wholesome quotes (<= 64 chars each for clean OLED wrap)
constexpr uint8_t kOfflineQuoteCount = 16;
const char* const kOfflineQuotes[kOfflineQuoteCount] = {
    "Small steps every day build big dreams.",
    "Drink some water and unclench your jaw!",
    "You are doing better than you think.",
    "Curiosity turns ordinary days into adventures.",
    "Rest is part of the work, not a reward.",
    "Kindness costs nothing and means everything.",
    "Progress beats perfection every single time.",
    "Take a deep breath. You have got this.",
    "Good things grow quietly before they bloom.",
    "Even tiny sparks light up a dark room.",
    "Be proud of how far you have already come.",
    "One focused hour can change your whole day.",
    "Smile at something small today.",
    "Your pace is the right pace for you.",
    "Stay cozy, stay curious, keep going.",
    "Every sunrise is a fresh save point."
};

// Default coordinates if NVS LAT_E4 & LON_E4 are both unset (0, 0): New York City
constexpr float kDefaultLat = 40.7128f;
constexpr float kDefaultLon = -74.0060f;

// Valid Unix epoch floor (Nov 2023) to verify SNTP completion
constexpr int64_t kMinValidEpoch = 1700000000LL;

// Reference New Moon epoch: 2000-01-06 18:14:00 UTC
constexpr int64_t kRefNewMoonEpoch = 947182440LL;
constexpr double kSynodicMonthSec = 29.53058867 * 86400.0;

void configureTlsClient(WiFiClientSecure& client) {
  // KNOWN LIMITATION: This ESP32-C3 keychain lacks an updatable root CA trust store
  // in flash, so TLS certificate verification is disabled via setInsecure().
  // Do not transmit high-sensitivity secrets over untrusted Wi-Fi networks.
  client.setInsecure();
  client.setHandshakeTimeout(CloudServices::TLS_HANDSHAKE_TIMEOUT_S);
}

void configureHttpClient(HTTPClient& http) {
  http.setConnectTimeout(CloudServices::HTTP_TIMEOUT_MS);
  http.setTimeout(CloudServices::HTTP_TIMEOUT_MS);
  http.setReuse(false);
  http.useHTTP10(true);
}

int8_t clampInt8Temp(float t) {
  long rounded = lroundf(t);
  if (rounded < -100) return -100;
  if (rounded > 100) return 100;
  return static_cast<int8_t>(rounded);
}

bool readLineWithDeadline(WiFiClient* stream, char* buf, size_t bufLen,
                          uint32_t deadlineMs, bool& outGotLine) {
  outGotLine = false;
  if (!stream || !buf || bufLen < 2) {
    return false;
  }

  size_t idx = 0;
  while (static_cast<int32_t>(deadlineMs - millis()) > 0) {
    if (stream->available() > 0) {
      int ch = stream->read();
      if (ch < 0) {
        break;
      }
      if (ch == '\r') {
        continue;
      }
      if (ch == '\n') {
        buf[idx] = '\0';
        outGotLine = true;
        return true;
      }
      if (idx + 1 < bufLen) {
        buf[idx++] = static_cast<char>(ch);
      }
    } else if (!stream->connected()) {
      break;
    } else {
      yield();
    }
  }

  buf[idx] = '\0';
  if (idx > 0) {
    outGotLine = true;
    return true;
  }
  return false;
}

#if ENABLE_MQTT_HA
size_t encodeMqttRemainingLength(uint8_t* out, size_t len) {
  size_t pos = 0;
  do {
    uint8_t encoded = static_cast<uint8_t>(len & 0x7Fu);
    len >>= 7;
    if (len > 0) {
      encoded |= 0x80u;
    }
    out[pos++] = encoded;
  } while (len > 0 && pos < 4);
  return pos;
}

void appendMqttString(uint8_t* buf, size_t& pos, size_t maxLen, const char* s) {
  const size_t slen = s ? strlen(s) : 0;
  if (pos + 2 + slen > maxLen) {
    return;
  }
  buf[pos++] = static_cast<uint8_t>((slen >> 8) & 0xFFu);
  buf[pos++] = static_cast<uint8_t>(slen & 0xFFu);
  if (slen > 0) {
    memcpy(buf + pos, s, slen);
    pos += slen;
  }
}
#endif

}  // namespace

CloudServices::CloudServices(IStorageService* storage)
    : storage_(storage),
      quoteBuf_{},
      lastQuoteDay_(-1),
      offlineQuoteIdx_(0),
      seenNtfyIds_{},
      seenNtfyHead_(0),
      lastTgUpdateId_(0) {
  snprintf(quoteBuf_, sizeof(quoteBuf_), "%s", kOfflineQuotes[0]);
}

void CloudServices::init() {
  selectOfflineQuote(0);
}

void CloudServices::startNtpSync() {
  configTime(0, 0, "pool.ntp.org", "time.google.com");
}

bool CloudServices::pollNtpSync(ITimeService* timeService) {
  time_t nowSec = time(nullptr);
  if (static_cast<int64_t>(nowSec) < kMinValidEpoch) {
    return false;
  }
  if (timeService) {
    timeService->applyNtpSync(static_cast<int64_t>(nowSec));
  }
  return true;
}

void CloudServices::getCoordinates(float& outLat, float& outLon) const {
  if (!storage_) {
    outLat = kDefaultLat;
    outLon = kDefaultLon;
    return;
  }

  int32_t latE4 = storage_->getI32(NvsNs::WIDGETS, NvsKey::LAT_E4, 0);
  int32_t lonE4 = storage_->getI32(NvsNs::WIDGETS, NvsKey::LON_E4, 0);
  if (latE4 == 0 && lonE4 == 0) {
    outLat = kDefaultLat;
    outLon = kDefaultLon;
    return;
  }

  outLat = static_cast<float>(latE4) / 10000.0f;
  outLon = static_cast<float>(lonE4) / 10000.0f;
}

uint8_t CloudServices::computeMoonPhasePct(int64_t unixEpochSec) {
  if (unixEpochSec < kRefNewMoonEpoch) {
    return 0;
  }
  double elapsedSec = static_cast<double>(unixEpochSec - kRefNewMoonEpoch);
  double cycleSec = fmod(elapsedSec, kSynodicMonthSec);
  if (cycleSec < 0.0) {
    cycleSec += kSynodicMonthSec;
  }
  long pct = lround((cycleSec / kSynodicMonthSec) * 100.0);
  if (pct < 0) pct = 0;
  if (pct >= 100) pct = 0;
  return static_cast<uint8_t>(pct);
}

bool CloudServices::fetchWeather(WeatherSnapshot& outWeather, int64_t epochSec) {
  float lat = kDefaultLat;
  float lon = kDefaultLon;
  getCoordinates(lat, lon);

  char url[256];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?"
           "latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,apparent_temperature,weather_code"
           "&daily=temperature_2m_max,temperature_2m_min,sunrise,sunset"
           "&timezone=auto&forecast_days=1",
           static_cast<double>(lat), static_cast<double>(lon));

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, url)) {
    return false;
  }

  const int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    http.end();
    return false;
  }

  JsonDocument filter;
  filter["current"]["temperature_2m"] = true;
  filter["current"]["apparent_temperature"] = true;
  filter["current"]["weather_code"] = true;
  filter["daily"]["temperature_2m_max"][0] = true;
  filter["daily"]["temperature_2m_min"][0] = true;
  filter["daily"]["sunrise"][0] = true;
  filter["daily"]["sunset"][0] = true;

  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();

  if (err) {
    return false;
  }

  JsonObject cur = doc["current"].as<JsonObject>();
  if (cur.isNull()) {
    return false;
  }

  outWeather.tempC = cur["temperature_2m"] | 0.0f;
  outWeather.feelsLikeC = cur["apparent_temperature"] | outWeather.tempC;
  outWeather.weatherCode = static_cast<uint8_t>(cur["weather_code"] | 0);

  JsonObject daily = doc["daily"].as<JsonObject>();
  if (!daily.isNull()) {
    outWeather.hiTempC =
        clampInt8Temp(daily["temperature_2m_max"][0] | outWeather.tempC);
    outWeather.loTempC =
        clampInt8Temp(daily["temperature_2m_min"][0] | outWeather.tempC);
    outWeather.sunriseMin = parseIsoTimeMinutes(daily["sunrise"][0] | "");
    outWeather.sunsetMin = parseIsoTimeMinutes(daily["sunset"][0] | "");
  }

  int64_t moonEpoch = epochSec;
  if (moonEpoch < kMinValidEpoch) {
    moonEpoch = static_cast<int64_t>(time(nullptr));
  }
  outWeather.moonPhasePct = computeMoonPhasePct(moonEpoch);
  outWeather.valid = true;
  return true;
}

bool CloudServices::fetchAqi(WeatherSnapshot& outWeather) {
  float lat = kDefaultLat;
  float lon = kDefaultLon;
  getCoordinates(lat, lon);

  char url[192];
  snprintf(url, sizeof(url),
           "https://air-quality-api.open-meteo.com/v1/air-quality?"
           "latitude=%.4f&longitude=%.4f&current=us_aqi",
           static_cast<double>(lat), static_cast<double>(lon));

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, url)) {
    return false;
  }

  const int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    http.end();
    return false;
  }

  JsonDocument filter;
  filter["current"]["us_aqi"] = true;

  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();

  if (err) {
    return false;
  }

  int aqi = doc["current"]["us_aqi"] | -1;
  if (aqi < 0) {
    return false;
  }
  outWeather.aqiUs = static_cast<uint16_t>(aqi > 500 ? 500 : aqi);
  return true;
}

void CloudServices::selectOfflineQuote(int64_t epochSec) {
  uint8_t idx = 0;
  if (epochSec >= kMinValidEpoch) {
    idx = static_cast<uint8_t>((epochSec / 86400LL) % kOfflineQuoteCount);
  } else {
    idx = offlineQuoteIdx_ % kOfflineQuoteCount;
    offlineQuoteIdx_ = static_cast<uint8_t>((offlineQuoteIdx_ + 1) % kOfflineQuoteCount);
  }
  snprintf(quoteBuf_, sizeof(quoteBuf_), "%s", kOfflineQuotes[idx]);
}

void CloudServices::refreshDailyQuote(int64_t epochSec, bool allowNetwork) {
  const int32_t dayNum =
      (epochSec >= kMinValidEpoch) ? static_cast<int32_t>(epochSec / 86400LL) : -1;

  if (dayNum >= 0 && dayNum == lastQuoteDay_) {
    return;
  }

  // Always guarantee a fresh offline quote even if network fetch fails
  selectOfflineQuote(epochSec);

  if (!allowNetwork) {
    if (dayNum >= 0) {
      lastQuoteDay_ = dayNum;
    }
    return;
  }

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, "https://zenquotes.io/api/today")) {
    return;
  }

  const int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    JsonDocument filter;
    filter[0]["q"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, http.getStream(),
                         DeserializationOption::Filter(filter))) {
      const char* q = doc[0]["q"] | "";
      if (q[0] != '\0' && strlen(q) < sizeof(quoteBuf_)) {
        snprintf(quoteBuf_, sizeof(quoteBuf_), "%s", q);
      }
    }
  }
  http.end();

  if (dayNum >= 0) {
    lastQuoteDay_ = dayNum;
  }
}

uint8_t CloudServices::pollNtfy(INotificationService* notifs) {
  if (!storage_ || !notifs) {
    return 0;
  }

  char rawTopic[64];
  rawTopic[0] = '\0';
  storage_->getString(NvsNs::NOTIFY, NvsKey::NTFY_TOPIC, rawTopic,
                      sizeof(rawTopic), "");
  if (rawTopic[0] == '\0') {
    return 0;
  }

  char safeTopic[64];
  sanitizeUrlToken(rawTopic, safeTopic, sizeof(safeTopic));
  if (safeTopic[0] == '\0') {
    return 0;
  }

  char url[160];
  snprintf(url, sizeof(url), "https://ntfy.sh/%s/json?poll=1&since=10m",
           safeTopic);

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, url)) {
    return 0;
  }

  const int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    http.end();
    return 0;
  }

  WiFiClient* stream = http.getStreamPtr();
  const uint32_t deadlineMs = millis() + HTTP_TIMEOUT_MS;
  uint8_t ingestedCount = 0;
  uint8_t linesProcessed = 0;

  char lineBuf[640];
  bool gotLine = false;
  while (linesProcessed < 12 &&
         readLineWithDeadline(stream, lineBuf, sizeof(lineBuf), deadlineMs,
                              gotLine)) {
    if (!gotLine || lineBuf[0] != '{') {
      continue;
    }
    ++linesProcessed;

    JsonDocument doc;
    if (deserializeJson(doc, lineBuf)) {
      continue;
    }

    const char* event = doc["event"] | "";
    if (strcmp(event, "message") != 0) {
      continue;
    }

    const char* id = doc["id"] | "";
    if (id[0] != '\0' && isNtfyIdSeen(id)) {
      continue;
    }
    if (id[0] != '\0') {
      rememberNtfyId(id);
    }

    const char* title = doc["title"] | "";
    const char* message = doc["message"] | "";
    const int ntfyPriority = doc["priority"] | 3;

    NotifCategory cat = NotifCategory::APP;
    bool tagMatched = false;

    JsonArray tags = doc["tags"].as<JsonArray>();
    if (!tags.isNull()) {
      for (JsonVariant v : tags) {
        const char* tag = v.as<const char*>();
        if (!tag) continue;
        if (containsWordInsensitive(tag, "call") ||
            containsWordInsensitive(tag, "phone") ||
            containsWordInsensitive(tag, "telephone")) {
          cat = NotifCategory::CALL;
          tagMatched = true;
          break;
        }
        if (containsWordInsensitive(tag, "whatsapp") ||
            strcasecmp(tag, "wa") == 0 ||
            containsWordInsensitive(tag, "speech_balloon")) {
          cat = NotifCategory::WHATSAPP;
          tagMatched = true;
        } else if (!tagMatched &&
                   (containsWordInsensitive(tag, "email") ||
                    containsWordInsensitive(tag, "mail") ||
                    containsWordInsensitive(tag, "envelope") ||
                    containsWordInsensitive(tag, "gmail"))) {
          cat = NotifCategory::EMAIL;
          tagMatched = true;
        }
      }
    }

    if (!tagMatched) {
      if (ntfyPriority >= 5) {
        cat = NotifCategory::CALL;
      } else if (strncasecmp(title, "WA:", 3) == 0 ||
                 strncasecmp(title, "WhatsApp:", 9) == 0) {
        cat = NotifCategory::WHATSAPP;
      } else if (strncasecmp(title, "Email:", 6) == 0 ||
                 strncasecmp(title, "Mail:", 5) == 0) {
        cat = NotifCategory::EMAIL;
      }
    }

    // Strip optional "WA:" / "WhatsApp:" prefix so VIP chat matching sees contact name
    const char* sender = title;
    if (cat == NotifCategory::WHATSAPP) {
      if (strncasecmp(sender, "WA:", 3) == 0) {
        sender += 3;
      } else if (strncasecmp(sender, "WhatsApp:", 9) == 0) {
        sender += 9;
      }
      while (*sender == ' ') {
        ++sender;
      }
    }

    if (notifs->ingest(cat, sender, message, false)) {
      ++ingestedCount;
    }
  }

  http.end();
  return ingestedCount;
}

uint8_t CloudServices::pollTelegram(INotificationService* notifs) {
  if (!storage_ || !notifs) {
    return 0;
  }

  char token[72];
  token[0] = '\0';
  storage_->getString(NvsNs::NOTIFY, NvsKey::TG_TOKEN, token, sizeof(token), "");
  if (token[0] == '\0') {
    return 0;
  }

  char allowedChat[32];
  allowedChat[0] = '\0';
  storage_->getString(NvsNs::NOTIFY, NvsKey::TG_CHAT, allowedChat,
                      sizeof(allowedChat), "");

  char url[192];
  if (lastTgUpdateId_ > 0) {
    snprintf(url, sizeof(url),
             "https://api.telegram.org/bot%s/getUpdates?offset=%lld&limit=4&timeout=0",
             token, static_cast<long long>(lastTgUpdateId_));
  } else {
    snprintf(url, sizeof(url),
             "https://api.telegram.org/bot%s/getUpdates?limit=4&timeout=0",
             token);
  }

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, url)) {
    return 0;
  }

  const int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    http.end();
    return 0;
  }

  JsonDocument filter;
  filter["ok"] = true;
  filter["result"][0]["update_id"] = true;
  filter["result"][0]["message"]["chat"]["id"] = true;
  filter["result"][0]["message"]["from"]["first_name"] = true;
  filter["result"][0]["message"]["text"] = true;

  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();

  if (err || !(doc["ok"] | false)) {
    return 0;
  }

  uint8_t ingestedCount = 0;
  JsonArray results = doc["result"].as<JsonArray>();
  for (JsonVariant item : results) {
    const int64_t updateId = item["update_id"] | 0LL;
    if (updateId >= lastTgUpdateId_) {
      lastTgUpdateId_ = updateId + 1;
    }

    JsonObject msg = item["message"].as<JsonObject>();
    if (msg.isNull()) {
      continue;
    }

    // If owner configured TG_CHAT, ignore messages from other chat IDs
    if (allowedChat[0] != '\0') {
      const int64_t chatId = msg["chat"]["id"] | 0LL;
      char chatIdStr[24];
      snprintf(chatIdStr, sizeof(chatIdStr), "%lld",
               static_cast<long long>(chatId));
      if (strcmp(chatIdStr, allowedChat) != 0) {
        continue;
      }
    }

    const char* text = msg["text"] | "";
    if (text[0] == '\0') {
      continue;
    }

    const char* sender = msg["from"]["first_name"] | "Telegram";
    if (notifs->ingest(NotifCategory::TELEGRAM_CMD, sender, text, true)) {
      ++ingestedCount;
    }
  }

  return ingestedCount;
}

bool CloudServices::sendDiscordPing(const char* message) {
  if (!storage_ || !message || message[0] == '\0') {
    return false;
  }

  char webhookUrl[192];
  webhookUrl[0] = '\0';
  storage_->getString(NvsNs::NOTIFY, NvsKey::DISCORD_URL, webhookUrl,
                      sizeof(webhookUrl), "");
  if (webhookUrl[0] == '\0' || strncmp(webhookUrl, "https://", 8) != 0) {
    return false;
  }

  JsonDocument doc;
  doc["content"] = message;
  char payload[256];
  size_t payloadLen = serializeJson(doc, payload, sizeof(payload));
  if (payloadLen == 0) {
    return false;
  }

  WiFiClientSecure client;
  configureTlsClient(client);

  HTTPClient http;
  configureHttpClient(http);
  if (!http.begin(client, webhookUrl)) {
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  const int httpCode = http.POST(reinterpret_cast<uint8_t*>(payload), payloadLen);
  http.end();

  return (httpCode >= 200 && httpCode < 300);
}

#if ENABLE_MQTT_HA
bool CloudServices::publishMqttStatus(const BatterySnapshot& bat,
                                      const WeatherSnapshot& weather,
                                      int8_t rssiDbm) {
  if (!storage_) {
    return false;
  }

  char rawHost[96];
  rawHost[0] = '\0';
  storage_->getString(NvsNs::NOTIFY, NvsKey::MQTT_HOST, rawHost, sizeof(rawHost),
                      "");
  if (rawHost[0] == '\0') {
    // Runtime off by default until MQTT broker host is configured
    return false;
  }

  // Parse optional "user:pass@host:port" or "host:port" or "host"
  char user[32] = {0};
  char pass[32] = {0};
  char host[64] = {0};
  uint16_t port = 1883;

  const char* hostStart = rawHost;
  const char* atSign = strchr(rawHost, '@');
  if (atSign) {
    const char* colon = strchr(rawHost, ':');
    if (colon && colon < atSign) {
      size_t uLen = static_cast<size_t>(colon - rawHost);
      if (uLen >= sizeof(user)) uLen = sizeof(user) - 1;
      memcpy(user, rawHost, uLen);
      user[uLen] = '\0';

      size_t pLen = static_cast<size_t>(atSign - (colon + 1));
      if (pLen >= sizeof(pass)) pLen = sizeof(pass) - 1;
      memcpy(pass, colon + 1, pLen);
      pass[pLen] = '\0';
    } else {
      size_t uLen = static_cast<size_t>(atSign - rawHost);
      if (uLen >= sizeof(user)) uLen = sizeof(user) - 1;
      memcpy(user, rawHost, uLen);
      user[uLen] = '\0';
    }
    hostStart = atSign + 1;
  }

  const char* portColon = strchr(hostStart, ':');
  if (portColon) {
    size_t hLen = static_cast<size_t>(portColon - hostStart);
    if (hLen >= sizeof(host)) hLen = sizeof(host) - 1;
    memcpy(host, hostStart, hLen);
    host[hLen] = '\0';
    long parsedPort = strtol(portColon + 1, nullptr, 10);
    if (parsedPort > 0 && parsedPort <= 65535) {
      port = static_cast<uint16_t>(parsedPort);
    }
  } else {
    snprintf(host, sizeof(host), "%s", hostStart);
  }

  if (host[0] == '\0') {
    return false;
  }

  WiFiClient tcp;
  if (!tcp.connect(host, port, 2000)) {
    return false;
  }

  // Build MQTT v3.1.1 CONNECT packet
  static constexpr const char* kClientId = "mochipet-c3";
  const bool hasUser = (user[0] != '\0');
  const bool hasPass = (hasUser && pass[0] != '\0');
  uint8_t connectFlags = 0x02;  // Clean session
  if (hasUser) connectFlags |= 0x80;
  if (hasPass) connectFlags |= 0x40;

  uint8_t body[160];
  size_t bodyLen = 0;
  // Protocol Name "MQTT", Level 4 (v3.1.1), Flags, KeepAlive 30s
  body[bodyLen++] = 0x00;
  body[bodyLen++] = 0x04;
  body[bodyLen++] = 'M';
  body[bodyLen++] = 'Q';
  body[bodyLen++] = 'T';
  body[bodyLen++] = 'T';
  body[bodyLen++] = 0x04;
  body[bodyLen++] = connectFlags;
  body[bodyLen++] = 0x00;
  body[bodyLen++] = 30;
  appendMqttString(body, bodyLen, sizeof(body), kClientId);
  if (hasUser) {
    appendMqttString(body, bodyLen, sizeof(body), user);
  }
  if (hasPass) {
    appendMqttString(body, bodyLen, sizeof(body), pass);
  }

  uint8_t hdr[5];
  hdr[0] = 0x10;  // CONNECT
  size_t remLenBytes = encodeMqttRemainingLength(hdr + 1, bodyLen);
  tcp.write(hdr, 1 + remLenBytes);
  tcp.write(body, bodyLen);

  // Non-blocking wait for 4-byte CONNACK (max 1500 ms)
  const uint32_t ackDeadline = millis() + 1500UL;
  while (tcp.available() < 4 &&
         static_cast<int32_t>(ackDeadline - millis()) > 0 && tcp.connected()) {
    yield();
  }

  uint8_t connack[4] = {0};
  if (tcp.available() < 4 || tcp.read(connack, 4) != 4 || connack[0] != 0x20 ||
      connack[1] != 0x02 || connack[3] != 0x00) {
    tcp.stop();
    return false;
  }

  // Build compact JSON status payload
  static constexpr const char* kTopic = "mochipet/status";
  char jsonPayload[128];
  int jsonLen = 0;
  if (weather.valid) {
    jsonLen = snprintf(
        jsonPayload, sizeof(jsonPayload),
        "{\"bat\":%u,\"mv\":%u,\"tier\":%u,\"chg\":%u,\"rssi\":%d,\"temp\":%.1f,\"aqi\":%u}",
        static_cast<unsigned>(bat.percent),
        static_cast<unsigned>(bat.voltageMv),
        static_cast<unsigned>(bat.tier),
        bat.chargingSuspected ? 1u : 0u,
        static_cast<int>(rssiDbm),
        static_cast<double>(weather.tempC),
        static_cast<unsigned>(weather.aqiUs));
  } else {
    jsonLen = snprintf(
        jsonPayload, sizeof(jsonPayload),
        "{\"bat\":%u,\"mv\":%u,\"tier\":%u,\"chg\":%u,\"rssi\":%d}",
        static_cast<unsigned>(bat.percent),
        static_cast<unsigned>(bat.voltageMv),
        static_cast<unsigned>(bat.tier),
        bat.chargingSuspected ? 1u : 0u,
        static_cast<int>(rssiDbm));
  }

  if (jsonLen <= 0 || static_cast<size_t>(jsonLen) >= sizeof(jsonPayload)) {
    tcp.stop();
    return false;
  }

  // Build MQTT v3.1.1 PUBLISH packet (QoS 0, Retain = 1 => 0x31)
  const size_t topicLen = strlen(kTopic);
  const size_t pubRemLen = 2 + topicLen + static_cast<size_t>(jsonLen);
  uint8_t pubHdr[5];
  pubHdr[0] = 0x31;
  size_t pubRemBytes = encodeMqttRemainingLength(pubHdr + 1, pubRemLen);
  uint8_t topicLenBe[2] = {
      static_cast<uint8_t>((topicLen >> 8) & 0xFFu),
      static_cast<uint8_t>(topicLen & 0xFFu)};

  tcp.write(pubHdr, 1 + pubRemBytes);
  tcp.write(topicLenBe, 2);
  tcp.write(reinterpret_cast<const uint8_t*>(kTopic), topicLen);
  tcp.write(reinterpret_cast<const uint8_t*>(jsonPayload),
            static_cast<size_t>(jsonLen));

  // Send MQTT DISCONNECT
  const uint8_t disconnectPkt[2] = {0xE0, 0x00};
  tcp.write(disconnectPkt, sizeof(disconnectPkt));
  tcp.flush();
  tcp.stop();
  return true;
}
#endif

bool CloudServices::isNtfyIdSeen(const char* id) const {
  if (!id || id[0] == '\0') {
    return false;
  }
  for (uint8_t i = 0; i < NTFY_DEDUP_SLOTS; ++i) {
    if (seenNtfyIds_[i][0] != '\0' && strcmp(seenNtfyIds_[i], id) == 0) {
      return true;
    }
  }
  return false;
}

void CloudServices::rememberNtfyId(const char* id) {
  if (!id || id[0] == '\0') {
    return;
  }
  snprintf(seenNtfyIds_[seenNtfyHead_], sizeof(seenNtfyIds_[seenNtfyHead_]),
           "%s", id);
  seenNtfyHead_ = static_cast<uint8_t>((seenNtfyHead_ + 1) % NTFY_DEDUP_SLOTS);
}

uint16_t CloudServices::parseIsoTimeMinutes(const char* isoStr) {
  if (!isoStr) {
    return 0;
  }
  const char* tPos = strchr(isoStr, 'T');
  if (!tPos || strlen(tPos) < 6 || tPos[3] != ':') {
    return 0;
  }
  if (!isdigit(static_cast<unsigned char>(tPos[1])) ||
      !isdigit(static_cast<unsigned char>(tPos[2])) ||
      !isdigit(static_cast<unsigned char>(tPos[4])) ||
      !isdigit(static_cast<unsigned char>(tPos[5]))) {
    return 0;
  }
  uint16_t hh = static_cast<uint16_t>((tPos[1] - '0') * 10 + (tPos[2] - '0'));
  uint16_t mm = static_cast<uint16_t>((tPos[4] - '0') * 10 + (tPos[5] - '0'));
  if (hh > 23 || mm > 59) {
    return 0;
  }
  return static_cast<uint16_t>(hh * 60 + mm);
}

bool CloudServices::containsWordInsensitive(const char* str, const char* word) {
  if (!str || !word || word[0] == '\0') {
    return false;
  }
  const size_t wLen = strlen(word);
  const size_t sLen = strlen(str);
  if (wLen > sLen) {
    return false;
  }
  for (size_t i = 0; i <= sLen - wLen; ++i) {
    bool ok = true;
    for (size_t j = 0; j < wLen; ++j) {
      if (tolower(static_cast<unsigned char>(str[i + j])) !=
          tolower(static_cast<unsigned char>(word[j]))) {
        ok = false;
        break;
      }
    }
    if (ok) {
      return true;
    }
  }
  return false;
}

void CloudServices::sanitizeUrlToken(const char* src, char* dst, size_t dstLen) {
  if (!dst || dstLen == 0) {
    return;
  }
  size_t outIdx = 0;
  if (src) {
    for (size_t i = 0; src[i] != '\0' && outIdx + 1 < dstLen; ++i) {
      unsigned char c = static_cast<unsigned char>(src[i]);
      if (isalnum(c) || c == '-' || c == '_' || c == '.') {
        dst[outIdx++] = static_cast<char>(c);
      }
    }
  }
  dst[outIdx] = '\0';
}
