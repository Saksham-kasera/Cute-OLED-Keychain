#include "event_bus.h"
#include <string.h>

EventBus::EventBus()
    : head_(0), tail_(0), count_(0), dropped_(0), subCount_(0) {
  memset(queue_, 0, sizeof(queue_));
  memset(subs_, 0, sizeof(subs_));
}

bool EventBus::publish(const Event& ev) {
  if (ev.type == EventType::NONE) {
    return false;
  }
  if (count_ >= QUEUE_CAPACITY) {
    ++dropped_;
    return false;
  }
  queue_[tail_] = ev;
  tail_ = static_cast<uint8_t>((tail_ + 1U) % QUEUE_CAPACITY);
  ++count_;
  return true;
}

bool EventBus::subscribe(EventType type, EventHandlerFn fn, void* ctx) {
  if (fn == nullptr) {
    return false;
  }
  // Avoid duplicate registrations of the exact same (type, fn, ctx) triple.
  for (uint8_t i = 0; i < MAX_SUBSCRIBERS; ++i) {
    if (subs_[i].active && subs_[i].type == type && subs_[i].fn == fn && subs_[i].ctx == ctx) {
      return true;
    }
  }
  for (uint8_t i = 0; i < MAX_SUBSCRIBERS; ++i) {
    if (!subs_[i].active) {
      subs_[i].type = type;
      subs_[i].fn = fn;
      subs_[i].ctx = ctx;
      subs_[i].active = true;
      ++subCount_;
      return true;
    }
  }
  return false;
}

bool EventBus::unsubscribe(EventType type, EventHandlerFn fn, void* ctx) {
  for (uint8_t i = 0; i < MAX_SUBSCRIBERS; ++i) {
    if (subs_[i].active && subs_[i].type == type && subs_[i].fn == fn && subs_[i].ctx == ctx) {
      subs_[i].active = false;
      subs_[i].fn = nullptr;
      subs_[i].ctx = nullptr;
      if (subCount_ > 0) {
        --subCount_;
      }
      return true;
    }
  }
  return false;
}

void EventBus::dispatchPending(uint8_t maxPerTick) {
  uint8_t processed = 0;
  while (count_ > 0 && processed < maxPerTick) {
    // Copy and advance head before invoking handlers so re-entrant publish() is safe.
    const Event ev = queue_[head_];
    head_ = static_cast<uint8_t>((head_ + 1U) % QUEUE_CAPACITY);
    --count_;
    ++processed;

    for (uint8_t i = 0; i < MAX_SUBSCRIBERS; ++i) {
      if (!subs_[i].active || subs_[i].fn == nullptr) {
        continue;
      }
      if (subs_[i].type == ev.type || subs_[i].type == EventType::NONE) {
        subs_[i].fn(ev, subs_[i].ctx);
      }
    }
  }
}

void EventBus::clear() {
  head_ = 0;
  tail_ = 0;
  count_ = 0;
}
