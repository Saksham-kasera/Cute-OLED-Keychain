#pragma once

#include <stddef.h>
#include <stdint.h>
#include "contracts/scene.h"

class AppLauncherScene final : public IScene {
public:
  AppLauncherScene();

  SceneId id() const override { return SceneId::APP_LAUNCHER; }
  const char* title() const override { return "Apps"; }
  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  struct MenuEntry {
    const char* label;
    SceneId target;
  };

  static constexpr uint8_t MENU_COUNT = 11;
  static const MenuEntry kEntries[MENU_COUNT];

  uint8_t selected_;
  uint8_t scrollTop_;
};

class NotifInboxScene final : public IScene {
public:
  NotifInboxScene();

  SceneId id() const override { return SceneId::NOTIFICATIONS_INBOX; }
  const char* title() const override { return "Inbox"; }
  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  uint8_t selectedIdx_;
};

class SceneManager final : public ISceneManager {
public:
  static constexpr size_t SCENE_SLOTS = static_cast<size_t>(SceneId::COUNT);

  SceneManager();

  void registerScene(IScene* scene);
  void setContext(SystemContext* ctx);

  void switchTo(SceneId id) override;
  SceneId currentSceneId() const override { return currentId_; }
  void showToast(const char* text, uint16_t durationMs = 1800) override;

  void onEvent(const Event& ev);
  void update(uint32_t dtMs);
  void draw(IRenderer& r);

  // Static adapter suitable for EventBus::subscribe(EventType::NONE, &SceneManager::busAdapter, &sceneMgr)
  static void busAdapter(const Event& ev, void* ctx);

private:
  static constexpr uint32_t BURN_IN_SHIFT_INTERVAL_MS = 60000UL;
  static constexpr uint32_t POPUP_AUTO_DISMISS_STD_MS = 4500UL;
  static constexpr uint32_t POPUP_AUTO_DISMISS_VIP_MS = 7000UL;
  static constexpr uint32_t CALL_FLASH_PERIOD_MS = 350UL;

  void drawNotificationOverlay(IRenderer& r, const NotificationItem& item);
  void drawPocketLockIcon(IRenderer& r);
  void drawToastOverlay(IRenderer& r);

  IScene* scenes_[SCENE_SLOTS];
  SystemContext* ctx_;
  SceneId currentId_;
  bool currentEntered_;

  // Built-in core scenes
  AppLauncherScene launcherScene_;
  NotifInboxScene notifInboxScene_;

  // Toast state
  char toastText_[40];
  uint32_t toastRemainingMs_;

  // Notification popup tracking
  bool popupTracking_;
  uint32_t popupTrackedRecvMs_;
  uint32_t popupElapsedMs_;

  // Periodic burn-in pixel shift state
  uint32_t burnInAccumMs_;
  uint8_t burnInStep_;
};
