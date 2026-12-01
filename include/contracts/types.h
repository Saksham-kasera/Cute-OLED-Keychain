#pragma once
#include <stdint.h>
#include <stddef.h>

enum class StatusCode : uint8_t {
  OK = 0,
  ERR_INVALID_ARG,
  ERR_BUSY,
  ERR_TIMEOUT,
  ERR_IO,
  ERR_NO_MEM,
  ERR_UNAVAILABLE,
  ERR_NOT_FOUND
};

enum class RadioMode : uint8_t {
  OFF = 0,
  WIFI_BURST,
  DASHBOARD_AP,
  BLE_ACTIVE,
  ESPNOW_ACTIVE
};

struct Rect {
  int16_t x;
  int16_t y;
  int16_t w;
  int16_t h;
};

struct Point {
  int16_t x;
  int16_t y;
};

// Zero-cost audio hook for v2 buzzer expansion
enum class SoundEffect : uint8_t {
  NONE = 0,
  UI_CLICK, UI_CONFIRM, UI_BACK,
  PET_HAPPY, PET_SAD, PET_SLEEP, PET_SURPRISE,
  GAME_JUMP, GAME_SCORE, GAME_HIT, GAME_WIN, GAME_OVER,
  ALERT_CALL, ALERT_VIP, ALERT_NORMAL
};

class IAudioSink {
public:
  virtual ~IAudioSink() = default;
  virtual void play(SoundEffect fx) = 0;
  virtual void update(uint32_t nowMs) = 0;
};
