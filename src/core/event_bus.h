#pragma once

#include <stdint.h>
#include "contracts/event_bus.h"

class EventBus final : public IEventBus {
public:
  static constexpr uint8_t QUEUE_CAPACITY = 32;
  static constexpr uint8_t MAX_SUBSCRIBERS = 24;

  EventBus();

  bool publish(const Event& ev) override;
  // Subscribe to a specific EventType, or EventType::NONE to receive all published events.
  bool subscribe(EventType type, EventHandlerFn fn, void* ctx) override;
  void dispatchPending(uint8_t maxPerTick = 16) override;

  bool unsubscribe(EventType type, EventHandlerFn fn, void* ctx);
  void clear();
  uint8_t pendingCount() const { return count_; }
  uint32_t droppedCount() const { return dropped_; }
  uint8_t subscriberCount() const { return subCount_; }

private:
  struct Subscription {
    EventType type;
    EventHandlerFn fn;
    void* ctx;
    bool active;
  };

  Event queue_[QUEUE_CAPACITY];
  uint8_t head_;
  uint8_t tail_;
  uint8_t count_;
  uint32_t dropped_;

  Subscription subs_[MAX_SUBSCRIBERS];
  uint8_t subCount_;
};
