#include "input_engine.h"

#ifdef ARDUINO
#include <Arduino.h>
#endif

InputEngine::InputEngine(IEventBus* bus)
    : bus_(bus),
      chL_{false, 0, false, 0, 0},
      chR_{false, 0, false, 0, 0},
      sensitivity_(3),
      pocketLocked_(false),
      initialized_(false),
      debounceRiseMs_(30),
      debounceFallMs_(25),
      longPressMs_(600),
      doubleTapWinMs_(280),
      swipeWinMs_(330),
      holdBothMs_(2000),
      bothActive_(false),
      bothStartMs_(0),
      bothHoldFired_(false),
      bothHadConsumed_(false),
      firstDownSide_(SIDE_NONE),
      consumedL_(false),
      consumedR_(false),
      pendingTapSide_(SIDE_NONE),
      pendingTapMs_(0)
#ifndef ARDUINO
      ,
      mockLeft_(false),
      mockRight_(false)
#endif
{
  recalcTimings();
}

void InputEngine::init() {
#ifdef ARDUINO
  // TTP223 capacitive pads drive active-HIGH push-pull; plain INPUT avoids fighting internal pulls.
  pinMode(PIN_TOUCH_L, INPUT);
  pinMode(PIN_TOUCH_R, INPUT);
  const uint32_t now = millis();
  chL_.rawLast = (digitalRead(PIN_TOUCH_L) == HIGH);
  chR_.rawLast = (digitalRead(PIN_TOUCH_R) == HIGH);
  chL_.rawChangeMs = now;
  chR_.rawChangeMs = now;
  chL_.stable = false;
  chR_.stable = false;
#endif
  bothActive_ = false;
  bothHoldFired_ = false;
  bothHadConsumed_ = false;
  firstDownSide_ = SIDE_NONE;
  consumedL_ = false;
  consumedR_ = false;
  pendingTapSide_ = SIDE_NONE;
  pendingTapMs_ = 0;
  initialized_ = true;
}

void InputEngine::setPocketLocked(bool locked) {
  pocketLocked_ = locked;
  pendingTapSide_ = SIDE_NONE;
}

void InputEngine::setSensitivity(uint8_t level1To5) {
  if (level1To5 < 1) {
    level1To5 = 1;
  } else if (level1To5 > 5) {
    level1To5 = 5;
  }
  sensitivity_ = level1To5;
  recalcTimings();
}

void InputEngine::recalcTimings() {
  // Always keep debounceRiseMs_ >= 30 ms to reject <30 ms capacitive noise spikes,
  // and swipeWinMs_ < 350 ms per contract specification.
  switch (sensitivity_) {
    case 1:
      debounceRiseMs_ = 45;
      debounceFallMs_ = 30;
      longPressMs_    = 750;
      doubleTapWinMs_ = 340;
      swipeWinMs_     = 345;
      holdBothMs_     = 2200;
      break;
    case 2:
      debounceRiseMs_ = 38;
      debounceFallMs_ = 28;
      longPressMs_    = 675;
      doubleTapWinMs_ = 310;
      swipeWinMs_     = 340;
      holdBothMs_     = 2100;
      break;
    case 3:
    default:
      debounceRiseMs_ = 30;
      debounceFallMs_ = 25;
      longPressMs_    = 600;
      doubleTapWinMs_ = 280;
      swipeWinMs_     = 330;
      holdBothMs_     = 2000;
      break;
    case 4:
      debounceRiseMs_ = 30;
      debounceFallMs_ = 22;
      longPressMs_    = 520;
      doubleTapWinMs_ = 250;
      swipeWinMs_     = 315;
      holdBothMs_     = 1900;
      break;
    case 5:
      debounceRiseMs_ = 30;
      debounceFallMs_ = 20;
      longPressMs_    = 450;
      doubleTapWinMs_ = 230;
      swipeWinMs_     = 300;
      holdBothMs_     = 1800;
      break;
  }
}

void InputEngine::sampleChannel(Channel& ch, bool rawNow, uint32_t nowMs, bool& rose, bool& fell) {
  rose = false;
  fell = false;

  if (rawNow != ch.rawLast) {
    ch.rawLast = rawNow;
    ch.rawChangeMs = nowMs;
  }

  if (ch.rawLast != ch.stable) {
    const uint16_t requiredMs = ch.rawLast ? debounceRiseMs_ : debounceFallMs_;
    if (static_cast<uint32_t>(nowMs - ch.rawChangeMs) >= requiredMs) {
      ch.stable = ch.rawLast;
      if (ch.stable) {
        ch.pressMs = nowMs;
        rose = true;
      } else {
        ch.releaseMs = nowMs;
        fell = true;
      }
    }
  }
}

void InputEngine::emitGesture(InputGesture gesture, uint32_t nowMs) {
  if (gesture == InputGesture::NONE || bus_ == nullptr) {
    return;
  }
  // When pocket-locked, only HOLD_BOTH_2S is permitted through.
  if (pocketLocked_ && gesture != InputGesture::HOLD_BOTH_2S) {
    return;
  }

  Event ev{};
  ev.type = EventType::INPUT_GESTURE;
  ev.timestampMs = nowMs;
  ev.data.input.gesture = gesture;
  ev.data.input.timestampMs = nowMs;
  ev.data.input.rawLeft = chL_.stable;
  ev.data.input.rawRight = chR_.stable;
  bus_->publish(ev);
}

void InputEngine::update(uint32_t nowMs) {
  if (!initialized_) {
    init();
  }

#ifdef ARDUINO
  const bool rawL = (digitalRead(PIN_TOUCH_L) == HIGH);
  const bool rawR = (digitalRead(PIN_TOUCH_R) == HIGH);
#else
  const bool rawL = mockLeft_;
  const bool rawR = mockRight_;
#endif

  bool roseL = false;
  bool fellL = false;
  bool roseR = false;
  bool fellR = false;
  sampleChannel(chL_, rawL, nowMs, roseL, fellL);
  sampleChannel(chR_, rawR, nowMs, roseR, fellR);

  // Track first-down side and transition into simultaneous both-held state.
  if (roseL) {
    consumedL_ = false;
    if (!chR_.stable) {
      firstDownSide_ = SIDE_LEFT;
    }
  }
  if (roseR) {
    consumedR_ = false;
    if (!chL_.stable) {
      firstDownSide_ = SIDE_RIGHT;
    }
  }

  if (chL_.stable && chR_.stable) {
    if (!bothActive_) {
      bothActive_ = true;
      bothStartMs_ = nowMs;
      bothHoldFired_ = false;
      bothHadConsumed_ = (consumedL_ || consumedR_);
      pendingTapSide_ = SIDE_NONE; // Cancel any earlier single tap once chord/both starts
    }
    if (!bothHoldFired_ && static_cast<uint32_t>(nowMs - bothStartMs_) >= holdBothMs_) {
      bothHoldFired_ = true;
      consumedL_ = true;
      consumedR_ = true;
      pocketLocked_ = !pocketLocked_;
      emitGesture(InputGesture::HOLD_BOTH_2S, nowMs);
    }
    return;
  }

  // Handle release after simultaneous L+R touch.
  if (bothActive_) {
    if (!chL_.stable && !chR_.stable) {
      if (!bothHoldFired_ && !bothHadConsumed_ && !pocketLocked_) {
        const int32_t signedDiff = static_cast<int32_t>(chL_.pressMs - chR_.pressMs);
        const uint32_t pressDiff = (signedDiff < 0)
            ? static_cast<uint32_t>(-signedDiff)
            : static_cast<uint32_t>(signedDiff);

        if (pressDiff <= CHORD_SYNC_MS) {
          emitGesture(InputGesture::CHORD_BOTH, nowMs);
        } else if (pressDiff < swipeWinMs_) {
          if (firstDownSide_ == SIDE_LEFT) {
            emitGesture(InputGesture::SWIPE_L_TO_R, nowMs);
          } else if (firstDownSide_ == SIDE_RIGHT) {
            emitGesture(InputGesture::SWIPE_R_TO_L, nowMs);
          } else {
            emitGesture(InputGesture::CHORD_BOTH, nowMs);
          }
        }
      }
      bothActive_ = false;
      bothHoldFired_ = false;
      bothHadConsumed_ = false;
      firstDownSide_ = SIDE_NONE;
      consumedL_ = true;
      consumedR_ = true;
      return;
    }
    // One pad released while the other is still held: wait for both to release cleanly.
    return;
  }

  // While pocket-locked, ignore all single-button gestures completely.
  if (pocketLocked_) {
    pendingTapSide_ = SIDE_NONE;
    if (!chL_.stable && !chR_.stable) {
      firstDownSide_ = SIDE_NONE;
    }
    return;
  }

  // Single-pad long-press detection while held.
  if (chL_.stable && !chR_.stable && !consumedL_) {
    if (static_cast<uint32_t>(nowMs - chL_.pressMs) >= longPressMs_) {
      consumedL_ = true;
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::LONG_PRESS_L, nowMs);
    }
  }
  if (chR_.stable && !chL_.stable && !consumedR_) {
    if (static_cast<uint32_t>(nowMs - chR_.pressMs) >= longPressMs_) {
      consumedR_ = true;
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::LONG_PRESS_R, nowMs);
    }
  }

  // Single-pad short release: check double-tap, sequential swipe, or arm pending tap.
  if (fellL && !consumedL_) {
    if (pendingTapSide_ == SIDE_LEFT &&
        static_cast<uint32_t>(chL_.pressMs - pendingTapMs_) <= doubleTapWinMs_) {
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::DOUBLE_TAP_L, nowMs);
    } else if (pendingTapSide_ == SIDE_RIGHT &&
               static_cast<uint32_t>(chL_.pressMs - pendingTapMs_) < swipeWinMs_) {
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::SWIPE_R_TO_L, nowMs);
    } else {
      if (pendingTapSide_ == SIDE_LEFT) {
        emitGesture(InputGesture::TAP_L, nowMs);
      } else if (pendingTapSide_ == SIDE_RIGHT) {
        emitGesture(InputGesture::TAP_R, nowMs);
      }
      pendingTapSide_ = SIDE_LEFT;
      pendingTapMs_ = nowMs;
    }
  }

  if (fellR && !consumedR_) {
    if (pendingTapSide_ == SIDE_RIGHT &&
        static_cast<uint32_t>(chR_.pressMs - pendingTapMs_) <= doubleTapWinMs_) {
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::DOUBLE_TAP_R, nowMs);
    } else if (pendingTapSide_ == SIDE_LEFT &&
               static_cast<uint32_t>(chR_.pressMs - pendingTapMs_) < swipeWinMs_) {
      pendingTapSide_ = SIDE_NONE;
      emitGesture(InputGesture::SWIPE_L_TO_R, nowMs);
    } else {
      if (pendingTapSide_ == SIDE_LEFT) {
        emitGesture(InputGesture::TAP_L, nowMs);
      } else if (pendingTapSide_ == SIDE_RIGHT) {
        emitGesture(InputGesture::TAP_R, nowMs);
      }
      pendingTapSide_ = SIDE_RIGHT;
      pendingTapMs_ = nowMs;
    }
  }

  if (!chL_.stable && !chR_.stable) {
    firstDownSide_ = SIDE_NONE;
    if (pendingTapSide_ != SIDE_NONE) {
      const uint16_t resolveMs = (doubleTapWinMs_ > swipeWinMs_) ? doubleTapWinMs_ : swipeWinMs_;
      if (static_cast<uint32_t>(nowMs - pendingTapMs_) >= resolveMs) {
        const uint8_t side = pendingTapSide_;
        pendingTapSide_ = SIDE_NONE;
        emitGesture((side == SIDE_LEFT) ? InputGesture::TAP_L : InputGesture::TAP_R, nowMs);
      }
    }
  }
}
