#pragma once
#include <stdint.h>
#include "renderer.h"
#include "event_bus.h"
#include "input_events.h"
#include "motion_events.h"
#include "pet_api.h"
#include "power_api.h"
#include "storage_api.h"
#include "net_api.h"
#include "social_ble_api.h"

enum class SceneId : uint8_t {
  PET_HOME = 0,
  APP_LAUNCHER,
  GAME_HUB,
  ACTIVE_GAME,
  CLOCK,
  WEATHER,
  UTILITY_WIDGETS,
  MOTION_WIDGETS,
  MUSIC_REMOTE,
  SOCIAL_ESPNOW,
  NOTIFICATIONS_INBOX,
  CUSTOM_GALLERY,   // Displays user-uploaded 128x64 images & animations from Web Dashboard
  SETTINGS,
  COUNT
};

// Control scheme bitmask declared by every Game
enum ControlSchemeBits : uint8_t {
  CTRL_TOUCH_2BTN  = 0x01,
  CTRL_TILT_X      = 0x02,
  CTRL_TILT_XY     = 0x04,
  CTRL_SHAKE_SWING = 0x08,
  CTRL_ESPNOW_2P   = 0x10
};

struct GameScoreResult {
  uint32_t score;
  uint16_t coinsEarned;
  bool isNewHighScore;
};

class ISceneManager {
public:
  virtual ~ISceneManager() = default;
  virtual void switchTo(SceneId id) = 0;
  virtual SceneId currentSceneId() const = 0;
  virtual void showToast(const char* text, uint16_t durationMs = 1800) = 0;
};

struct SystemContext {
  IEventBus*            bus;
  IRenderer*            renderer;
  IInputService*        input;
  IMotionService*       motion;
  IPetService*          pet;
  IPowerService*        power;
  ITimeService*         time;
  IStorageService*      storage;
  INetService*          net;
  INotificationService* notifs;
  IBleHubService*       ble;
  IEspNowService*       espnow;
  IAudioSink*           audio;
  ISceneManager*        scenes;
};

class IScene {
public:
  virtual ~IScene() = default;
  virtual SceneId id() const = 0;
  virtual const char* title() const = 0;
  virtual void onEnter(SystemContext& ctx) = 0;
  virtual void onEvent(SystemContext& ctx, const Event& ev) = 0;
  virtual void update(SystemContext& ctx, uint32_t dtMs) = 0;
  virtual void draw(SystemContext& ctx, IRenderer& r) = 0;
  virtual void onExit(SystemContext& ctx) = 0;
};

class IGame {
public:
  virtual ~IGame() = default;
  virtual uint8_t gameId() const = 0;
  virtual const char* name() const = 0;
  virtual uint8_t controlSchemes() const = 0;     // ControlSchemeBits mask
  virtual const char* controlHint() const = 0;    // Short 1-line hint e.g. "L/R:Move Tilt:Steer"
  virtual void init(SystemContext& ctx, bool twoPlayerMode) = 0;
  virtual void onEvent(SystemContext& ctx, const Event& ev) = 0;
  virtual void update(SystemContext& ctx, uint32_t dtMs) = 0;
  virtual void draw(SystemContext& ctx, IRenderer& r) = 0;
  virtual void exit(SystemContext& ctx) = 0;
  virtual bool isFinished() const = 0;
  virtual GameScoreResult result() const = 0;
};
