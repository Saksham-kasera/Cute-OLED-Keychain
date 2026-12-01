#pragma once

#include <stdint.h>
#include "contracts/nvs_keys.h"
#include "contracts/scene.h"

class SettingsScene final : public IScene {
public:
  SettingsScene();

  SceneId id() const override { return SceneId::SETTINGS; }
  const char* title() const override { return "Settings"; }
  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum ItemId : uint8_t {
    ITEM_BRIGHTNESS = 0,
    ITEM_TOUCH_SENS,
    ITEM_MOTION_SENS,
    ITEM_WEB_DASHBOARD,
    ITEM_CAPTIVE_PORTAL,
    ITEM_WIFI_SYNC,
    ITEM_BLE_TOGGLE,
    ITEM_TZ_OFFSET,
    ITEM_CAL_IMU,
    ITEM_RESET_STEPS,
    ITEM_FACTORY_RESET,
    ITEM_COUNT
  };

  enum class Mode : uint8_t {
    BROWSE = 0,
    EDIT_VALUE,
    AP_STATUS_VIEW,
    CONFIRM_FACTORY_RESET
  };

  void syncCachedValues(SystemContext& ctx);
  void activateSelected(SystemContext& ctx);
  void adjustSelectedValue(SystemContext& ctx, int8_t delta);
  void formatItemValue(SystemContext& ctx, uint8_t itemIdx, char* outBuf, size_t outSize) const;
  void drawBrowseList(SystemContext& ctx, IRenderer& r);
  void drawApStatusView(SystemContext& ctx, IRenderer& r);
  void drawFactoryResetConfirm(IRenderer& r);

  Mode mode_;
  uint8_t selected_;
  uint8_t scrollTop_;
  bool apIsPortal_;

  // Cached editable settings
  uint8_t brightness_;
  uint8_t touchSens_;
  uint8_t motionSens_;
  int32_t tzOffsetSec_;
};
