#include "music_scene.h"

#include <stdio.h>
#include <string.h>

namespace {

constexpr const char* kFallbackTitle = "BLE HID Remote";
constexpr int16_t     kCharWidthPx   = 6; // Standard 5x7 font + 1px spacing at scale 1

// Deterministic upbeat equalizer wave patterns across 8 bars (0..100%)
constexpr uint8_t kEqPatterns[8][8] = {
  { 85, 60, 95, 70, 50, 90, 65, 45 },
  { 55, 90, 65, 95, 80, 55, 85, 70 },
  { 95, 75, 50, 65, 95, 70, 45, 85 },
  { 60, 85, 90, 55, 70, 95, 80, 50 },
  { 75, 50, 85, 90, 60, 75, 95, 65 },
  { 90, 80, 60, 75, 85, 50, 70, 90 },
  { 50, 95, 75, 60, 90, 85, 55, 75 },
  { 80, 65, 90, 85, 55, 65, 90, 60 }
};

} // namespace

MusicScene::MusicScene()
  : offerBleStart_(false),
    radioBlocked_(false),
    isPlaying_(true),
    animMs_(0),
    scrollAccMs_(0),
    scrollOffsetPx_(0),
    feedbackTimerMs_(0) {
  feedbackText_[0] = '\0';
  for (uint8_t i = 0; i < kEqBarCount; ++i) {
    eqLevels_[i]  = 18;
    eqTargets_[i] = 18;
  }
}

void MusicScene::onEnter(SystemContext& ctx) {
  animMs_          = 0;
  scrollAccMs_     = 0;
  scrollOffsetPx_  = 0;
  feedbackTimerMs_ = 0;
  feedbackText_[0] = '\0';
  offerBleStart_   = false;
  radioBlocked_    = false;

  if (ctx.ble && !ctx.ble->isRunning()) {
    // Auto-offer BLE start if the radio is currently OFF; if another radio
    // mode (Wi-Fi / ESP-NOW) owns the mutex, inform the user gracefully.
    if (!ctx.net || ctx.net->radioMode() == RadioMode::OFF) {
      offerBleStart_ = true;
    } else {
      offerBleStart_ = true;
      radioBlocked_  = true;
    }
  } else if (ctx.pet && isPlaying_) {
    ctx.pet->triggerExpression(PetExpression::MUSIC_DANCE, 2500);
  }
}

void MusicScene::onExit(SystemContext& /*ctx*/) {
  // Keep BLE running in the background so Android HID + GATT notifications
  // remain connected when returning to the Pet Home or App Launcher.
}

void MusicScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type == EventType::BLE_STATE_CHANGED) {
    if (ctx.ble && ctx.ble->isRunning()) {
      offerBleStart_ = false;
      radioBlocked_  = false;
    }
    return;
  }

  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  // LONG_PRESS_L always exits back to App Launcher
  if (g == InputGesture::LONG_PRESS_L) {
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_BACK);
    }
    if (ctx.scenes) {
      ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
    }
    return;
  }

  // Handle auto-offered BLE start screen
  if (offerBleStart_ || !ctx.ble || !ctx.ble->isRunning()) {
    if (g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH) {
      if (ctx.ble && ctx.ble->start()) {
        offerBleStart_ = false;
        radioBlocked_  = false;
        snprintf(feedbackText_, sizeof(feedbackText_), "BLE Started");
        feedbackTimerMs_ = 1400;
        if (ctx.audio) {
          ctx.audio->play(SoundEffect::UI_CONFIRM);
        }
        if (ctx.scenes) {
          ctx.scenes->showToast("BLE: Pair MochiPet", 1600);
        }
      } else {
        radioBlocked_ = true;
        snprintf(feedbackText_, sizeof(feedbackText_), "Radio Busy");
        feedbackTimerMs_ = 1500;
        if (ctx.audio) {
          ctx.audio->play(SoundEffect::UI_BACK);
        }
      }
    }
    return;
  }

  // 2-touch BLE HID Media Controls
  switch (g) {
    case InputGesture::TAP_L:
      dispatchMedia(ctx, MediaCommand::PREV_TRACK, "|< PREV");
      break;

    case InputGesture::TAP_R:
      dispatchMedia(ctx, MediaCommand::NEXT_TRACK, ">| NEXT");
      break;

    case InputGesture::CHORD_BOTH:
      isPlaying_ = !isPlaying_;
      dispatchMedia(ctx, MediaCommand::PLAY_PAUSE, isPlaying_ ? "> PLAY" : "|| PAUSE");
      if (ctx.pet && isPlaying_) {
        ctx.pet->triggerExpression(PetExpression::MUSIC_DANCE, 3000);
      }
      break;

    case InputGesture::LONG_PRESS_R:
    case InputGesture::DOUBLE_TAP_R:
      dispatchMedia(ctx, MediaCommand::VOL_UP, "VOL +");
      break;

    case InputGesture::DOUBLE_TAP_L:
      dispatchMedia(ctx, MediaCommand::VOL_DOWN, "VOL -");
      break;

    default:
      break;
  }
}

void MusicScene::dispatchMedia(SystemContext& ctx, MediaCommand cmd, const char* label) {
  if (ctx.audio) {
    ctx.audio->play(SoundEffect::UI_CLICK);
  }

  const bool sent = (ctx.ble && ctx.ble->sendMediaCommand(cmd));
  if (sent) {
    snprintf(feedbackText_, sizeof(feedbackText_), "%s", label);
    // Punch equalizer bars upward for tactile visual feedback
    for (uint8_t i = 0; i < kEqBarCount; ++i) {
      eqLevels_[i] = 85;
    }
  } else {
    snprintf(feedbackText_, sizeof(feedbackText_), "Pair Phone!");
  }
  feedbackTimerMs_ = kFeedbackDurationMs;
}

void MusicScene::update(SystemContext& ctx, uint32_t dtMs) {
  animMs_ += dtMs;

  if (feedbackTimerMs_ > 0) {
    feedbackTimerMs_ = (dtMs >= feedbackTimerMs_)
      ? 0
      : static_cast<uint16_t>(feedbackTimerMs_ - dtMs);
  }

  // Refresh offer state dynamically if radio became free or BLE started externally
  if (ctx.ble && ctx.ble->isRunning()) {
    offerBleStart_ = false;
    radioBlocked_  = false;
  } else if (offerBleStart_ && ctx.net) {
    radioBlocked_ = (ctx.net->radioMode() != RadioMode::OFF);
  }

  const bool bleConn = (ctx.ble && ctx.ble->isConnected());
  const bool activeGroove = (!offerBleStart_ && isPlaying_ && bleConn);

  // Update 8-bar equalizer targets on beat ticks and smoothly interpolate heights
  const uint8_t beatIdx = static_cast<uint8_t>((animMs_ / (kBeatPeriodMs / 2U)) % 8U);
  for (uint8_t i = 0; i < kEqBarCount; ++i) {
    if (activeGroove) {
      eqTargets_[i] = kEqPatterns[beatIdx][i];
    } else if (!offerBleStart_ && isPlaying_) {
      // Gentle ambient wave while advertising / waiting for phone pairing
      const uint8_t wave = static_cast<uint8_t>((beatIdx + i) % 8U);
      eqTargets_[i] = static_cast<uint8_t>(16 + (wave < 4 ? wave * 8 : (7 - wave) * 8));
    } else {
      eqTargets_[i] = 10;
    }

    if (eqLevels_[i] < eqTargets_[i]) {
      const uint8_t step = static_cast<uint8_t>(dtMs / 3U + 4U);
      const uint16_t next = static_cast<uint16_t>(eqLevels_[i]) + step;
      eqLevels_[i] = (next > eqTargets_[i]) ? eqTargets_[i] : static_cast<uint8_t>(next);
    } else if (eqLevels_[i] > eqTargets_[i]) {
      const uint8_t decay = static_cast<uint8_t>(dtMs / 5U + 2U);
      eqLevels_[i] = (eqLevels_[i] > decay + eqTargets_[i])
        ? static_cast<uint8_t>(eqLevels_[i] - decay)
        : eqTargets_[i];
    }
  }

  // Advance marquee scroll (~22 px/sec)
  scrollAccMs_ += dtMs;
  if (scrollAccMs_ >= 45U) {
    const int16_t advance = static_cast<int16_t>(scrollAccMs_ / 45U);
    scrollAccMs_ %= 45U;
    scrollOffsetPx_ = static_cast<int16_t>(scrollOffsetPx_ + advance);
    if (scrollOffsetPx_ > 4096) {
      scrollOffsetPx_ = 0;
    }
  }
}

void MusicScene::draw(SystemContext& ctx, IRenderer& r) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.clear(Color::OFF);

  const bool bleRun  = (ctx.ble && ctx.ble->isRunning());
  const bool bleConn = (ctx.ble && ctx.ble->isConnected());

  // Top Header + BLE connection badge
  r.drawText(2, 1, "MUSIC", 1, Color::ON);

  const char* badgeText = "BLE:OFF";
  if (bleConn) {
    badgeText = "BLE:OK";
  } else if (bleRun) {
    badgeText = ((animMs_ / 500U) % 2U == 0U) ? "BLE:ADV" : "BLE:..";
  }

  const int16_t badgeW = static_cast<int16_t>(strlen(badgeText) * kCharWidthPx + 4);
  const int16_t badgeX = static_cast<int16_t>(w - badgeW - 2);
  if (bleConn) {
    r.fillRoundRect(badgeX, 0, badgeW, 9, 2, Color::ON);
    r.drawText(badgeX + 2, 1, badgeText, 1, Color::OFF);
  } else {
    r.drawRoundRect(badgeX, 0, badgeW, 9, 2, Color::ON);
    r.drawText(badgeX + 2, 1, badgeText, 1, Color::ON);
  }
  r.drawLine(0, 10, w - 1, 10, Color::ON);

  // If BLE radio is OFF, show auto-offer start prompt
  if (offerBleStart_ || !bleRun) {
    drawOfferBlePrompt(ctx, r, w, h);
    return;
  }

  // Track title marquee (companionTrackTitle() or "BLE HID Remote")
  const char* rawTitle = ctx.ble ? ctx.ble->companionTrackTitle() : nullptr;
  const char* titleStr = (rawTitle && rawTitle[0] != '\0') ? rawTitle : kFallbackTitle;
  drawScrollingTitle(r, 13, w, titleStr);

  // Middle stage: Dancing pet on left (~36% width), 8-bar equalizer on right (~58% width)
  const int16_t stageTop    = 23;
  const int16_t footerLineY = static_cast<int16_t>(h - 11);
  const int16_t stageH      = static_cast<int16_t>(footerLineY - stageTop - 2);
  const int16_t petCx       = static_cast<int16_t>(w / 5 + 2);
  const int16_t petCy       = static_cast<int16_t>(stageTop + stageH / 2 + 1);
  const uint8_t beatStep    = static_cast<uint8_t>((animMs_ / kBeatPeriodMs) % 4U);

  drawDancingPet(r, petCx, petCy, (isPlaying_ && bleConn), beatStep);

  const int16_t eqX     = static_cast<int16_t>((w * 2) / 5);
  const int16_t eqAreaW = static_cast<int16_t>(w - eqX - 4);
  const int16_t eqBaseY = static_cast<int16_t>(footerLineY - 2);
  const int16_t eqMaxH  = (stageH > 6) ? static_cast<int16_t>(stageH - 2) : 12;

  drawEqualizer(r, eqX, eqBaseY, eqAreaW, eqMaxH);

  // Momentary action feedback pill overlaid cleanly in top-right of equalizer area
  if (feedbackTimerMs_ > 0 && feedbackText_[0] != '\0') {
    const int16_t pillW = static_cast<int16_t>(strlen(feedbackText_) * kCharWidthPx + 6);
    const int16_t pillX = static_cast<int16_t>(w - pillW - 3);
    const int16_t pillY = static_cast<int16_t>(stageTop + 1);
    r.fillRoundRect(pillX, pillY, pillW, 11, 2, Color::OFF);
    r.drawRoundRect(pillX, pillY, pillW, 11, 2, Color::ON);
    r.drawText(pillX + 3, pillY + 2, feedbackText_, 1, Color::ON);
  }

  // Bottom 2-touch media control bar
  r.drawLine(0, footerLineY, w - 1, footerLineY, Color::ON);
  const char* playSym = isPlaying_ ? "||" : "> ";
  char ctrlLine[28];
  snprintf(ctrlLine, sizeof(ctrlLine), "|< %s >| 2L:V- 2R:V+", playSym);
  r.drawTextCentered(footerLineY + 2, ctrlLine, 1, Color::ON);
}

void MusicScene::drawOfferBlePrompt(SystemContext& /*ctx*/, IRenderer& r,
                                    int16_t w, int16_t h) const {
  const int16_t midY = static_cast<int16_t>(h / 2);

  if (radioBlocked_) {
    r.drawTextCentered(midY - 14, "Radio Busy!", 1, Color::ON);
    r.drawTextCentered(midY - 3,  "Stop WiFi/Link first", 1, Color::ON);
  } else {
    r.drawTextCentered(midY - 14, "BLE Radio is OFF", 1, Color::ON);
    r.drawTextCentered(midY - 3,  "Start BLE Remote?", 1, Color::ON);
  }

  if (feedbackTimerMs_ > 0 && feedbackText_[0] != '\0') {
    r.drawTextCentered(midY + 9, feedbackText_, 1, Color::ON);
  } else {
    r.drawRoundRect(w / 2 - 44, midY + 7, 88, 12, 2, Color::ON);
    r.drawTextCentered(midY + 9, "R/LR: Start BLE", 1, Color::ON);
  }

  const int16_t footY = static_cast<int16_t>(h - 10);
  r.drawLine(0, footY - 2, w - 1, footY - 2, Color::ON);
  r.drawTextCentered(footY, "Hold L: Back", 1, Color::ON);
}

void MusicScene::drawEqualizer(IRenderer& r, int16_t x, int16_t baseY,
                               int16_t areaW, int16_t maxH) const {
  if (areaW < kEqBarCount * 2 || maxH < 4) {
    return;
  }
  const int16_t slotW = static_cast<int16_t>(areaW / kEqBarCount);
  const int16_t barW  = (slotW > 3) ? static_cast<int16_t>(slotW - 2) : 2;

  for (uint8_t i = 0; i < kEqBarCount; ++i) {
    const int16_t bx = static_cast<int16_t>(x + i * slotW);
    int16_t bh = static_cast<int16_t>((static_cast<int32_t>(eqLevels_[i]) * maxH) / 100);
    if (bh < 2) {
      bh = 2;
    }
    if (bh > maxH) {
      bh = maxH;
    }

    // Draw segmented equalizer bar with floating peak cap pixel
    r.fillRect(bx, static_cast<int16_t>(baseY - bh), barW, bh, Color::ON);
    for (int16_t sy = static_cast<int16_t>(baseY - 3); sy > static_cast<int16_t>(baseY - bh); sy -= 3) {
      r.drawLine(bx, sy, static_cast<int16_t>(bx + barW - 1), sy, Color::OFF);
    }
    const int16_t capY = static_cast<int16_t>(baseY - bh - 2);
    if (capY >= static_cast<int16_t>(baseY - maxH - 2)) {
      r.drawLine(bx, capY, static_cast<int16_t>(bx + barW - 1), capY, Color::ON);
    }
  }
}

void MusicScene::drawDancingPet(IRenderer& r, int16_t cx, int16_t cy,
                                bool dancing, uint8_t beatStep) const {
  const int8_t bobY  = dancing ? ((beatStep % 2U == 0U) ? -2 : 1) : 0;
  const int8_t swayX = dancing ? ((beatStep == 1U) ? -1 : ((beatStep == 3U) ? 1 : 0)) : 0;
  const int16_t x = static_cast<int16_t>(cx + swayX);
  const int16_t y = static_cast<int16_t>(cy + bobY);

  // Cute headphones band + earcups
  r.drawCircle(x, y - 1, 12, Color::ON);
  r.fillRect(x - 13, y, 27, 12, Color::OFF); // Keep upper arc only
  r.fillRoundRect(x - 14, y - 4, 3, 7, 1, Color::ON);
  r.fillRoundRect(x + 12, y - 4, 3, 7, 1, Color::ON);

  // Mochi head
  r.drawRoundRect(x - 11, y - 8, 22, 16, 4, Color::ON);

  if (dancing) {
    // Happy curved dancing eyes (^ ^)
    r.drawLine(x - 6, y - 1, x - 4, y - 3, Color::ON);
    r.drawLine(x - 4, y - 3, x - 2, y - 1, Color::ON);
    r.drawLine(x + 2, y - 1, x + 4, y - 3, Color::ON);
    r.drawLine(x + 4, y - 3, x + 6, y - 1, Color::ON);
    // Open singing mouth
    if (beatStep % 2U == 0U) {
      r.drawCircle(x, y + 3, 2, Color::ON);
    } else {
      r.drawLine(x - 2, y + 3, x + 2, y + 3, Color::ON);
    }
    // Floating eighth note next to head
    const int16_t nx = static_cast<int16_t>(x + 15);
    const int16_t ny = static_cast<int16_t>(y - 6 - (beatStep % 2U) * 2);
    r.fillCircle(nx, ny + 3, 1, Color::ON);
    r.drawLine(nx + 1, ny + 3, nx + 1, ny - 2, Color::ON);
    r.drawLine(nx + 1, ny - 2, nx + 3, ny - 1, Color::ON);
  } else {
    // Relaxed / paused face
    r.drawLine(x - 6, y - 1, x - 2, y - 1, Color::ON);
    r.drawLine(x + 2, y - 1, x + 6, y - 1, Color::ON);
    r.drawLine(x - 2, y + 3, x + 2, y + 3, Color::ON);
  }
}

void MusicScene::drawScrollingTitle(IRenderer& r, int16_t y, int16_t w,
                                    const char* text) const {
  if (!text || text[0] == '\0') {
    return;
  }

  const int16_t availW = (w > 4) ? static_cast<int16_t>(w - 4) : w;
  size_t maxChars = static_cast<size_t>(availW / kCharWidthPx);
  if (maxChars == 0) {
    return;
  }
  constexpr size_t kViewCap = 40;
  if (maxChars >= kViewCap) {
    maxChars = kViewCap - 1;
  }

  const size_t len = strlen(text);
  if (len <= maxChars) {
    r.drawTextCentered(y, text, 1, Color::ON);
    return;
  }

  // Wrap-safe character-windowed marquee with "   " gap between loops
  constexpr size_t kGapChars = 4;
  const size_t cycleLen = len + kGapChars;
  const size_t startChar = static_cast<size_t>((scrollOffsetPx_ / kCharWidthPx) %
                                               static_cast<int16_t>(cycleLen));

  char viewBuf[kViewCap];
  for (size_t i = 0; i < maxChars; ++i) {
    const size_t idx = (startChar + i) % cycleLen;
    viewBuf[i] = (idx < len) ? text[idx] : ' ';
  }
  viewBuf[maxChars] = '\0';

  r.drawText(2, y, viewBuf, 1, Color::ON);
}
