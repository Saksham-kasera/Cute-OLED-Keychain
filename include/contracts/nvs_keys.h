#pragma once
// Master NVS Namespace & Key Map (Max key length: 15 chars per ESP-IDF NVS limit)
namespace NvsNs {
  constexpr const char* SYS     = "pet_sys";
  constexpr const char* PET     = "pet_state";
  constexpr const char* SCORES  = "pet_scores";
  constexpr const char* WIFI    = "pet_wifi";
  constexpr const char* NOTIFY  = "pet_notify";
  constexpr const char* IMU     = "pet_imu";
  constexpr const char* WIDGETS = "pet_widgets";
}
namespace NvsKey {
  // SYS
  constexpr const char* BRIGHTNESS  = "bright";
  constexpr const char* TOUCH_SENS  = "tsens";
  constexpr const char* MOTION_SENS = "msens";
  constexpr const char* TZ_OFFSET   = "tz_sec";
  constexpr const char* DRIFT_PPM   = "drift_ppm";
  constexpr const char* ALARM_PACK  = "alarm";
  constexpr const char* ACTIVE_IMG  = "act_img";
  // PET
  constexpr const char* PET_BLOB    = "blob_v1";
  // SCORES (keys "g00".."g15" for gameId 0..15)
  // WIFI (keys "ssid0".."ssid3", "pass0".."pass3", "wcnt")
  // NOTIFY
  constexpr const char* NTFY_TOPIC  = "ntfy_top";
  constexpr const char* TG_TOKEN    = "tg_tok";
  constexpr const char* TG_CHAT     = "tg_chat";
  constexpr const char* DISCORD_URL = "disc_url";
  constexpr const char* WA_VIP_CSV  = "wa_vip";   // Comma-separated VIP WhatsApp chat names
  constexpr const char* NOTIF_MASK  = "n_mask";   // Bitmask: bit0=Call,1=WA_VIP,2=WA_Other,3=Email,4=App
  constexpr const char* MQTT_HOST   = "mqtt_h";
  // IMU
  constexpr const char* IMU_CAL     = "cal_v1";
  // WIDGETS
  constexpr const char* LAT_E4      = "lat_e4";
  constexpr const char* LON_E4      = "lon_e4";
  constexpr const char* STREAKS     = "streaks";
  constexpr const char* STEPS_HIST  = "steps7d";
  constexpr const char* TICKER_SYM  = "ticker";
}
