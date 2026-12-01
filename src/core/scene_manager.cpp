#include "scene_manager.h"

#include <stdio.h>
#include <string.h>

namespace {

const char* notifCategoryTag(const NotificationItem& item) {
  switch (item.category) {
    case NotifCategory::CALL:
      return "CALL";
    case NotifCategory::WHATSAPP:
      return (item.priority == NotifPriority::HIGH_PRI) ? "WA VIP" : "WA";
    case NotifCategory::EMAIL:
      return "EMAIL";
    case NotifCategory::TELEGRAM_CMD:
      return "TG";
    case NotifCategory::SYSTEM:
      return "SYS";
    case NotifCategory::APP:
    default:
      return "APP";
  }
}

void drawWrappedText(IRenderer& r, int16_t x, int16_t y, int16_t maxW, uint8_t maxLines,
                     const char* text, Color c) {
  if (text == nullptr || maxW < 6 || maxLines == 0) {
    return;
  }
  const uint8_t charsPerLine = static_cast<uint8_t>(maxW / 6);
  if (charsPerLine == 0) {
    return;
  }

  char lineBuf[36];
  const uint8_t cap = (charsPerLine < (sizeof(lineBuf) - 1U))
      ? charsPerLine
      : static_cast<uint8_t>(sizeof(lineBuf) - 1U);

  const char* p = text;
  for (uint8_t line = 0; line < maxLines && *p != '\0'; ++line) {
    while (*p == ' ') {
      ++p;
    }
    if (*p == '\0') {
      break;
    }
    uint8_t len = 0;
    uint8_t lastSpace = 0;
    while (p[len] != '\0' && p[len] != '\n' && len < cap) {
      if (p[len] == ' ') {
        lastSpace = len;
      }
      ++len;
    }
    if (p[len] != '\0' && p[len] != '\n' && lastSpace > 0 && line < (maxLines - 1U)) {
      len = lastSpace;
    }
    memcpy(lineBuf, p, len);
    lineBuf[len] = '\0';
    // Ellipsis on final line if truncated
    if (line == (maxLines - 1U) && p[len] != '\0' && p[len] != '\n' && len >= 3) {
      lineBuf[len - 1] = '.';
      lineBuf[len - 2] = '.';
    }
    r.drawText(x, static_cast<int16_t>(y + line * 9), lineBuf, 1, c);
    p += len;
    if (*p == '\n') {
      ++p;
    }
  }
}

} // namespace

// ============================================================================
// AppLauncherScene
// ============================================================================

const AppLauncherScene::MenuEntry AppLauncherScene::kEntries[AppLauncherScene::MENU_COUNT] = {
  {"Pet Home",       SceneId::PET_HOME},
  {"Mini Games",     SceneId::GAME_HUB},
  {"Clock & Alarm",  SceneId::CLOCK},
  {"Weather",        SceneId::WEATHER},
  {"Widgets",        SceneId::UTILITY_WIDGETS},
  {"Motion Tools",   SceneId::MOTION_WIDGETS},
  {"Music Remote",   SceneId::MUSIC_REMOTE},
  {"Social ESP-NOW", SceneId::SOCIAL_ESPNOW},
  {"Notifications",  SceneId::NOTIFICATIONS_INBOX},
  {"Custom Gallery", SceneId::CUSTOM_GALLERY},
  {"Settings",       SceneId::SETTINGS}
};

AppLauncherScene::AppLauncherScene()
    : selected_(0), scrollTop_(0) {}

void AppLauncherScene::onEnter(SystemContext& ctx) {
  (void)ctx;
}

void AppLauncherScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  switch (ev.data.input.gesture) {
    case InputGesture::TAP_L:
    case InputGesture::SWIPE_R_TO_L:
      selected_ = (selected_ == 0) ? static_cast<uint8_t>(MENU_COUNT - 1U) : static_cast<uint8_t>(selected_ - 1U);
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::UI_CLICK);
      }
      break;

    case InputGesture::TAP_R:
    case InputGesture::SWIPE_L_TO_R:
      selected_ = static_cast<uint8_t>((selected_ + 1U) % MENU_COUNT);
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::UI_CLICK);
      }
      break;

    case InputGesture::LONG_PRESS_R:
    case InputGesture::CHORD_BOTH:
    case InputGesture::DOUBLE_TAP_R:
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::UI_CONFIRM);
      }
      if (ctx.scenes) {
        ctx.scenes->switchTo(kEntries[selected_].target);
      }
      break;

    case InputGesture::LONG_PRESS_L:
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::UI_BACK);
      }
      if (ctx.scenes) {
        ctx.scenes->switchTo(SceneId::PET_HOME);
      }
      break;

    default:
      break;
  }
}

void AppLauncherScene::update(SystemContext& ctx, uint32_t dtMs) {
  (void)ctx;
  (void)dtMs;
}

void AppLauncherScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);

  const int16_t w = r.width();
  const int16_t h = r.height();

  // Top header bar
  r.drawText(2, 1, "APPS", 1, Color::ON);

  char statusBuf[20];
  int16_t rightX = static_cast<int16_t>(w - 2);
  if (ctx.power) {
    const BatterySnapshot bat = ctx.power->battery();
    snprintf(statusBuf, sizeof(statusBuf), "%u%%", static_cast<unsigned>(bat.percent));
    const int16_t sw = static_cast<int16_t>(strlen(statusBuf) * 6U);
    rightX = static_cast<int16_t>(rightX - sw);
    r.drawText(rightX, 1, statusBuf, 1, Color::ON);
    rightX = static_cast<int16_t>(rightX - 4);
  }
  if (ctx.net) {
    const RadioMode rm = ctx.net->radioMode();
    const char* tag = nullptr;
    if (rm == RadioMode::DASHBOARD_AP) tag = "AP";
    else if (rm == RadioMode::WIFI_BURST) tag = "WF";
    else if (rm == RadioMode::BLE_ACTIVE) tag = "BT";
    else if (rm == RadioMode::ESPNOW_ACTIVE) tag = "EN";
    if (tag != nullptr) {
      const int16_t tw = static_cast<int16_t>(strlen(tag) * 6U);
      rightX = static_cast<int16_t>(rightX - tw);
      r.drawText(rightX, 1, tag, 1, Color::ON);
    }
  }
  r.drawLine(0, 10, static_cast<int16_t>(w - 1), 10, Color::ON);

  // Compute visible rows dynamically from screen height
  const int16_t listTop = 12;
  const int16_t footerH = 9;
  const int16_t rowH = 11;
  const int16_t availH = static_cast<int16_t>(h - listTop - footerH);
  uint8_t visibleRows = (availH >= rowH) ? static_cast<uint8_t>(availH / rowH) : 1;
  if (visibleRows > MENU_COUNT) {
    visibleRows = MENU_COUNT;
  }

  if (selected_ < scrollTop_) {
    scrollTop_ = selected_;
  } else if (selected_ >= static_cast<uint8_t>(scrollTop_ + visibleRows)) {
    scrollTop_ = static_cast<uint8_t>(selected_ - visibleRows + 1U);
  }

  // Count unread notifications for badge display
  uint8_t unreadCount = 0;
  if (ctx.notifs) {
    const uint8_t histCount = ctx.notifs->historyCount();
    for (uint8_t i = 0; i < histCount; ++i) {
      const NotificationItem* item = ctx.notifs->historyAt(i);
      if (item && item->unread) {
        ++unreadCount;
      }
    }
  }

  const int16_t contentW = static_cast<int16_t>(w - 6);
  for (uint8_t row = 0; row < visibleRows; ++row) {
    const uint8_t idx = static_cast<uint8_t>(scrollTop_ + row);
    if (idx >= MENU_COUNT) {
      break;
    }
    const int16_t y = static_cast<int16_t>(listTop + row * rowH);
    const bool isSel = (idx == selected_);
    const Color fg = isSel ? Color::OFF : Color::ON;

    if (isSel) {
      r.fillRoundRect(1, y, static_cast<int16_t>(contentW - 1), static_cast<int16_t>(rowH - 1), 2, Color::ON);
    }

    char rowText[28];
    if (kEntries[idx].target == SceneId::NOTIFICATIONS_INBOX && unreadCount > 0) {
      snprintf(rowText, sizeof(rowText), "%s (%u)", kEntries[idx].label, static_cast<unsigned>(unreadCount));
    } else {
      snprintf(rowText, sizeof(rowText), "%s", kEntries[idx].label);
    }
    r.drawText(4, static_cast<int16_t>(y + 2), rowText, 1, fg);
  }

  // Right-edge scrollbar
  const int16_t sbX = static_cast<int16_t>(w - 3);
  const int16_t sbH = static_cast<int16_t>(visibleRows * rowH - 2);
  r.drawLine(sbX, listTop, sbX, static_cast<int16_t>(listTop + sbH), Color::ON);
  if (MENU_COUNT > visibleRows && sbH > 6) {
    const int16_t thumbH = static_cast<int16_t>((sbH * visibleRows) / MENU_COUNT);
    const int16_t maxThumbTravel = static_cast<int16_t>(sbH - thumbH);
    const int16_t thumbY = static_cast<int16_t>(
        listTop + (maxThumbTravel * scrollTop_) / (MENU_COUNT - visibleRows));
    r.fillRect(static_cast<int16_t>(sbX - 1), thumbY, 3, (thumbH < 4) ? 4 : thumbH, Color::ON);
  }

  // Footer navigation hint
  r.drawText(2, static_cast<int16_t>(h - 8), "L/R:Nav  R-Hold:Open", 1, Color::ON);
}

void AppLauncherScene::onExit(SystemContext& ctx) {
  (void)ctx;
}

// ============================================================================
// NotifInboxScene
// ============================================================================

NotifInboxScene::NotifInboxScene()
    : selectedIdx_(0) {}

void NotifInboxScene::onEnter(SystemContext& ctx) {
  selectedIdx_ = 0;
  if (ctx.notifs && ctx.notifs->hasActivePopup()) {
    ctx.notifs->dismissActivePopup();
  }
}

void NotifInboxScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const uint8_t count = ctx.notifs ? ctx.notifs->historyCount() : 0;
  switch (ev.data.input.gesture) {
    case InputGesture::TAP_L:
    case InputGesture::SWIPE_R_TO_L:
      if (count > 0) {
        selectedIdx_ = (selectedIdx_ == 0) ? static_cast<uint8_t>(count - 1U) : static_cast<uint8_t>(selectedIdx_ - 1U);
        if (ctx.audio) {
          ctx.audio->play(SoundEffect::UI_CLICK);
        }
      }
      break;

    case InputGesture::TAP_R:
    case InputGesture::SWIPE_L_TO_R:
      if (count > 0) {
        selectedIdx_ = static_cast<uint8_t>((selectedIdx_ + 1U) % count);
        if (ctx.audio) {
          ctx.audio->play(SoundEffect::UI_CLICK);
        }
      }
      break;

    case InputGesture::CHORD_BOTH:
    case InputGesture::LONG_PRESS_R:
      if (ctx.notifs && ctx.notifs->hasActivePopup()) {
        ctx.notifs->dismissActivePopup();
        if (ctx.scenes) {
          ctx.scenes->showToast("Dismissed", 1200);
        }
      }
      break;

    case InputGesture::LONG_PRESS_L:
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::UI_BACK);
      }
      if (ctx.scenes) {
        ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      }
      break;

    default:
      break;
  }
}

void NotifInboxScene::update(SystemContext& ctx, uint32_t dtMs) {
  (void)dtMs;
  if (ctx.notifs) {
    const uint8_t count = ctx.notifs->historyCount();
    if (count == 0) {
      selectedIdx_ = 0;
    } else if (selectedIdx_ >= count) {
      selectedIdx_ = static_cast<uint8_t>(count - 1U);
    }
  }
}

void NotifInboxScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);

  const int16_t w = r.width();
  const int16_t h = r.height();
  const uint8_t count = ctx.notifs ? ctx.notifs->historyCount() : 0;

  char hdrBuf[24];
  if (count > 0) {
    snprintf(hdrBuf, sizeof(hdrBuf), "INBOX %u/%u",
             static_cast<unsigned>(selectedIdx_ + 1U),
             static_cast<unsigned>(count));
  } else {
    snprintf(hdrBuf, sizeof(hdrBuf), "INBOX");
  }
  r.drawText(2, 1, hdrBuf, 1, Color::ON);
  r.drawLine(0, 10, static_cast<int16_t>(w - 1), 10, Color::ON);

  if (count == 0 || ctx.notifs == nullptr) {
    r.drawTextCentered(static_cast<int16_t>(h / 2 - 8), "No notifications", 1, Color::ON);
    r.drawTextCentered(static_cast<int16_t>(h / 2 + 4), "Use BLE or Wi-Fi", 1, Color::ON);
    r.drawText(2, static_cast<int16_t>(h - 8), "L-Hold:Back", 1, Color::ON);
    return;
  }

  const NotificationItem* item = ctx.notifs->historyAt(selectedIdx_);
  if (item == nullptr) {
    r.drawTextCentered(static_cast<int16_t>(h / 2 - 4), "Empty entry", 1, Color::ON);
    return;
  }

  // Category badge + sender line
  const char* tag = notifCategoryTag(*item);
  const int16_t tagW = static_cast<int16_t>(strlen(tag) * 6U + 4U);
  r.fillRoundRect(2, 12, tagW, 9, 1, Color::ON);
  r.drawText(4, 13, tag, 1, Color::OFF);

  char senderLine[20];
  snprintf(senderLine, sizeof(senderLine), "%.15s", item->sender);
  r.drawText(static_cast<int16_t>(tagW + 5), 13, senderLine, 1, Color::ON);

  // Message body wrapped across up to 3 lines
  drawWrappedText(r, 2, 24, static_cast<int16_t>(w - 4), 3, item->body, Color::ON);

  r.drawLine(0, static_cast<int16_t>(h - 10), static_cast<int16_t>(w - 1), static_cast<int16_t>(h - 10), Color::ON);
  r.drawText(2, static_cast<int16_t>(h - 8), "L/R:Browse  L-Hold:Back", 1, Color::ON);
}

void NotifInboxScene::onExit(SystemContext& ctx) {
  (void)ctx;
}

// ============================================================================
// SceneManager
// ============================================================================

SceneManager::SceneManager()
    : ctx_(nullptr),
      currentId_(SceneId::PET_HOME),
      currentEntered_(false),
      toastRemainingMs_(0),
      popupTracking_(false),
      popupTrackedRecvMs_(0),
      popupElapsedMs_(0),
      burnInAccumMs_(0),
      burnInStep_(0) {
  memset(scenes_, 0, sizeof(scenes_));
  toastText_[0] = '\0';

  // Auto-register built-in core scenes (can be overridden via registerScene if desired).
  registerScene(&launcherScene_);
  registerScene(&notifInboxScene_);
}

void SceneManager::registerScene(IScene* scene) {
  if (scene == nullptr) {
    return;
  }
  const size_t idx = static_cast<size_t>(scene->id());
  if (idx < SCENE_SLOTS) {
    scenes_[idx] = scene;
  }
}

void SceneManager::setContext(SystemContext* ctx) {
  ctx_ = ctx;
  if (ctx_ != nullptr && !currentEntered_) {
    IScene* cur = scenes_[static_cast<size_t>(currentId_)];
    if (cur == nullptr) {
      currentId_ = SceneId::APP_LAUNCHER;
      cur = scenes_[static_cast<size_t>(currentId_)];
    }
    if (cur != nullptr) {
      cur->onEnter(*ctx_);
      currentEntered_ = true;
    }
  }
}

void SceneManager::switchTo(SceneId id) {
  const size_t nextIdx = static_cast<size_t>(id);
  if (nextIdx >= SCENE_SLOTS) {
    return;
  }
  IScene* nextScene = scenes_[nextIdx];
  if (nextScene == nullptr) {
    showToast("Scene unavailable", 1400);
    return;
  }

  if (ctx_ != nullptr && currentEntered_) {
    IScene* prevScene = scenes_[static_cast<size_t>(currentId_)];
    if (prevScene != nullptr) {
      prevScene->onExit(*ctx_);
    }
  }

  currentId_ = id;
  currentEntered_ = false;

  if (ctx_ != nullptr) {
    nextScene->onEnter(*ctx_);
    currentEntered_ = true;
  }
}

void SceneManager::showToast(const char* text, uint16_t durationMs) {
  if (text == nullptr || text[0] == '\0') {
    toastRemainingMs_ = 0;
    toastText_[0] = '\0';
    return;
  }
  snprintf(toastText_, sizeof(toastText_), "%s", text);
  toastRemainingMs_ = durationMs;
}

void SceneManager::busAdapter(const Event& ev, void* ctx) {
  if (ctx != nullptr) {
    static_cast<SceneManager*>(ctx)->onEvent(ev);
  }
}

void SceneManager::onEvent(const Event& ev) {
  if (ctx_ == nullptr) {
    return;
  }

  // Handle cross-subsystem scene switch requests
  if (ev.type == EventType::SCENE_SWITCH_REQUEST) {
    const uint8_t targetRaw = ev.data.u8[0];
    if (targetRaw < static_cast<uint8_t>(SceneId::COUNT)) {
      switchTo(static_cast<SceneId>(targetRaw));
    }
    return;
  }

  // Handle notification arrival cues
  if (ev.type == EventType::NOTIFICATION_RECEIVED) {
    if (ctx_->notifs && ctx_->notifs->hasActivePopup()) {
      const NotificationItem* item = ctx_->notifs->activePopup();
      if (item != nullptr) {
        if (ctx_->audio) {
          if (item->category == NotifCategory::CALL || item->priority == NotifPriority::URGENT) {
            ctx_->audio->play(SoundEffect::ALERT_CALL);
          } else if (item->priority == NotifPriority::HIGH_PRI) {
            ctx_->audio->play(SoundEffect::ALERT_VIP);
          } else {
            ctx_->audio->play(SoundEffect::ALERT_NORMAL);
          }
        }
        if (ctx_->pet) {
          ctx_->pet->triggerExpression(PetExpression::NOTIFICATION_ALERT, 3000);
        }
      }
    }
  }

  // Handle global pocket-lock toggle feedback
  if (ev.type == EventType::INPUT_GESTURE &&
      ev.data.input.gesture == InputGesture::HOLD_BOTH_2S) {
    if (ctx_->audio) {
      ctx_->audio->play(SoundEffect::UI_CLICK);
    }
    if (ctx_->input && ctx_->input->isPocketLocked()) {
      showToast("POCKET LOCKED", 1600);
    } else {
      showToast("UNLOCKED", 1400);
    }
    return;
  }

  // Tap dismisses any active incoming notification popup banner before reaching active scene
  if (ev.type == EventType::INPUT_GESTURE &&
      ctx_->notifs && ctx_->notifs->hasActivePopup()) {
    const InputGesture g = ev.data.input.gesture;
    if (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH) {
      ctx_->notifs->dismissActivePopup();
      popupTracking_ = false;
      popupElapsedMs_ = 0;
      if (ctx_->audio) {
        ctx_->audio->play(SoundEffect::UI_BACK);
      }
      return;
    }
  }

  IScene* cur = scenes_[static_cast<size_t>(currentId_)];
  if (cur != nullptr) {
    if (!currentEntered_) {
      cur->onEnter(*ctx_);
      currentEntered_ = true;
    }
    cur->onEvent(*ctx_, ev);
  }
}

void SceneManager::update(uint32_t dtMs) {
  if (ctx_ == nullptr) {
    return;
  }

  // Update toast countdown
  if (toastRemainingMs_ > 0) {
    if (dtMs >= toastRemainingMs_) {
      toastRemainingMs_ = 0;
    } else {
      toastRemainingMs_ -= dtMs;
    }
  }

  // Periodic OLED burn-in pixel shift (1 px every 60 seconds)
  burnInAccumMs_ += dtMs;
  if (burnInAccumMs_ >= BURN_IN_SHIFT_INTERVAL_MS) {
    burnInAccumMs_ %= BURN_IN_SHIFT_INTERVAL_MS;
    static const int8_t kShiftPattern[8][2] = {
      { 0,  0},
      { 1,  0},
      { 1,  1},
      { 0,  1},
      {-1,  1},
      {-1,  0},
      {-1, -1},
      { 0, -1}
    };
    burnInStep_ = static_cast<uint8_t>((burnInStep_ + 1U) & 0x07U);
    if (ctx_->renderer) {
      ctx_->renderer->applyBurnInShift(kShiftPattern[burnInStep_][0], kShiftPattern[burnInStep_][1]);
    }
  }

  // Track active notification popup auto-dismiss (CALL / URGENT stays persistent until tapped)
  if (ctx_->notifs && ctx_->notifs->hasActivePopup()) {
    const NotificationItem* item = ctx_->notifs->activePopup();
    if (item != nullptr) {
      if (!popupTracking_ || popupTrackedRecvMs_ != item->receivedAtMs) {
        popupTracking_ = true;
        popupTrackedRecvMs_ = item->receivedAtMs;
        popupElapsedMs_ = 0;
      } else {
        popupElapsedMs_ += dtMs;
      }

      const bool isUrgentCall = (item->category == NotifCategory::CALL || item->priority == NotifPriority::URGENT);
      if (!isUrgentCall) {
        const uint32_t timeoutMs = (item->priority == NotifPriority::HIGH_PRI)
            ? POPUP_AUTO_DISMISS_VIP_MS
            : POPUP_AUTO_DISMISS_STD_MS;
        if (popupElapsedMs_ >= timeoutMs) {
          ctx_->notifs->dismissActivePopup();
          popupTracking_ = false;
          popupElapsedMs_ = 0;
        }
      }
    }
  } else {
    popupTracking_ = false;
    popupElapsedMs_ = 0;
  }

  IScene* cur = scenes_[static_cast<size_t>(currentId_)];
  if (cur != nullptr) {
    if (!currentEntered_) {
      cur->onEnter(*ctx_);
      currentEntered_ = true;
    }
    cur->update(*ctx_, dtMs);
  }
}

void SceneManager::drawNotificationOverlay(IRenderer& r, const NotificationItem& item) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  const bool isUrgentCall = (item.category == NotifCategory::CALL || item.priority == NotifPriority::URGENT);
  const bool isVipWa = (item.category == NotifCategory::WHATSAPP && item.priority == NotifPriority::HIGH_PRI);

  const int16_t boxX = 4;
  const int16_t boxW = static_cast<int16_t>(w - 8);
  const int16_t boxH = isUrgentCall ? 44 : 38;
  const int16_t boxY = static_cast<int16_t>((h - boxH) / 2);

  const bool flashInvert = isUrgentCall && (((popupElapsedMs_ / CALL_FLASH_PERIOD_MS) & 1U) != 0U);
  const Color bg = flashInvert ? Color::ON : Color::OFF;
  const Color fg = flashInvert ? Color::OFF : Color::ON;

  // Clear backdrop behind modal banner
  r.fillRoundRect(static_cast<int16_t>(boxX - 1), static_cast<int16_t>(boxY - 1),
                  static_cast<int16_t>(boxW + 2), static_cast<int16_t>(boxH + 2), 4, Color::OFF);
  r.fillRoundRect(boxX, boxY, boxW, boxH, 3, bg);
  r.drawRoundRect(boxX, boxY, boxW, boxH, 3, fg);

  // Double highlighted frame for VIP WhatsApp & Urgent Call
  if (isVipWa || isUrgentCall) {
    r.drawRoundRect(static_cast<int16_t>(boxX + 2), static_cast<int16_t>(boxY + 2),
                    static_cast<int16_t>(boxW - 4), static_cast<int16_t>(boxH - 4), 2, fg);
  }

  // Header strip inside popup
  char titleBuf[26];
  if (isUrgentCall) {
    snprintf(titleBuf, sizeof(titleBuf), "!! CALL: %.13s", item.sender);
  } else if (isVipWa) {
    snprintf(titleBuf, sizeof(titleBuf), "[VIP] %.15s", item.sender);
  } else {
    snprintf(titleBuf, sizeof(titleBuf), "[%s] %.14s", notifCategoryTag(item), item.sender);
  }

  r.drawText(static_cast<int16_t>(boxX + 5), static_cast<int16_t>(boxY + 5), titleBuf, 1, fg);
  r.drawLine(static_cast<int16_t>(boxX + 4), static_cast<int16_t>(boxY + 14),
             static_cast<int16_t>(boxX + boxW - 5), static_cast<int16_t>(boxY + 14), fg);

  drawWrappedText(r, static_cast<int16_t>(boxX + 5), static_cast<int16_t>(boxY + 17),
                  static_cast<int16_t>(boxW - 10), 2, item.body, fg);

  if (isUrgentCall) {
    r.drawTextCentered(static_cast<int16_t>(boxY + boxH - 10), "Tap to dismiss", 1, fg);
  }
}

void SceneManager::drawPocketLockIcon(IRenderer& r) {
  const int16_t x = static_cast<int16_t>(r.width() - 12);
  const int16_t y = 1;
  // Crisp miniature padlock with clean dark halo
  r.fillRect(static_cast<int16_t>(x - 1), y, 11, 11, Color::OFF);
  r.drawRoundRect(static_cast<int16_t>(x + 2), static_cast<int16_t>(y + 1), 5, 5, 2, Color::ON);
  r.fillRect(static_cast<int16_t>(x + 1), static_cast<int16_t>(y + 4), 7, 6, Color::ON);
  r.drawPixel(static_cast<int16_t>(x + 4), static_cast<int16_t>(y + 6), Color::OFF);
  r.drawPixel(static_cast<int16_t>(x + 4), static_cast<int16_t>(y + 7), Color::OFF);
}

void SceneManager::drawToastOverlay(IRenderer& r) {
  const size_t len = strlen(toastText_);
  if (len == 0) {
    return;
  }
  const int16_t w = r.width();
  const int16_t h = r.height();

  int16_t pillW = static_cast<int16_t>(len * 6U + 10U);
  if (pillW > static_cast<int16_t>(w - 6)) {
    pillW = static_cast<int16_t>(w - 6);
  }
  const int16_t pillH = 13;
  const int16_t pillX = static_cast<int16_t>((w - pillW) / 2);
  const int16_t pillY = static_cast<int16_t>(h - pillH - 2);

  r.fillRoundRect(pillX, pillY, pillW, pillH, 3, Color::OFF);
  r.drawRoundRect(pillX, pillY, pillW, pillH, 3, Color::ON);
  r.drawTextCentered(static_cast<int16_t>(pillY + 3), toastText_, 1, Color::ON);
}

void SceneManager::draw(IRenderer& r) {
  if (ctx_ == nullptr) {
    r.clear(Color::OFF);
    r.drawTextCentered(static_cast<int16_t>(r.height() / 2 - 4), "NO CONTEXT", 1, Color::ON);
    return;
  }

  IScene* cur = scenes_[static_cast<size_t>(currentId_)];
  if (cur != nullptr) {
    cur->draw(*ctx_, r);
  } else {
    r.clear(Color::OFF);
    r.drawTextCentered(static_cast<int16_t>(r.height() / 2 - 4), "NO SCENE", 1, Color::ON);
  }

  // Global overlay 1: Incoming notification pop-up banner
  if (ctx_->notifs && ctx_->notifs->hasActivePopup()) {
    const NotificationItem* item = ctx_->notifs->activePopup();
    if (item != nullptr) {
      drawNotificationOverlay(r, *item);
    }
  }

  // Global overlay 2: Pocket-lock icon
  if (ctx_->input && ctx_->input->isPocketLocked()) {
    drawPocketLockIcon(r);
  }

  // Global overlay 3: Toast message
  if (toastRemainingMs_ > 0 && toastText_[0] != '\0') {
    drawToastOverlay(r);
  }
}
