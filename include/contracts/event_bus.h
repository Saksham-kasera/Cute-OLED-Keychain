#pragma once
#include <stdint.h>
#include "input_events.h"
#include "motion_events.h"

enum class EventType : uint8_t {
  NONE = 0,
  INPUT_GESTURE,
  MOTION_GESTURE,
  POWER_TIER_CHANGED,
  NOTIFICATION_RECEIVED,
  TIME_SYNCED,
  ALARM_TRIGGERED,
  ESPNOW_PACKET,
  BLE_STATE_CHANGED,
  PET_MOOD_CHANGED,
  SCENE_SWITCH_REQUEST,
  CUSTOM_IMAGE_UPDATED
};

struct Event {
  EventType type;
  uint32_t timestampMs;
  union {
    InputEvent  input;
    MotionEvent motion;
    uint8_t     u8[8];
    uint32_t    u32[2];
  } data;
};

using EventHandlerFn = void (*)(const Event& ev, void* ctx);

class IEventBus {
public:
  virtual ~IEventBus() = default;
  virtual bool publish(const Event& ev) = 0;
  virtual bool subscribe(EventType type, EventHandlerFn fn, void* ctx) = 0;
  virtual void dispatchPending(uint8_t maxPerTick = 16) = 0;
};
