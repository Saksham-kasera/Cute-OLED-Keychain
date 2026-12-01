#pragma once

#include <stdint.h>
#include "contracts/config.h"
#include "contracts/nvs_keys.h"
#include "contracts/scene.h"

class CustomGalleryScene final : public IScene {
public:
  CustomGalleryScene();

  SceneId id() const override { return SceneId::CUSTOM_GALLERY; }
  const char* title() const override { return "Gallery"; }
  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  static constexpr uint32_t HUD_SHOW_MS = 2200UL;
  static constexpr uint16_t MIN_FRAME_DELAY_MS = 50U;

  void reloadImages(SystemContext& ctx, bool restoreSavedSelection);
  bool loadCurrentFrame(SystemContext& ctx);
  void persistSelectedName(SystemContext& ctx);

  CustomImageMeta items_[MAX_CUSTOM_IMAGES];
  uint8_t itemCount_;
  uint8_t selectedIdx_;
  uint8_t currentFrame_;
  uint32_t frameAccumMs_;
  uint32_t hudVisibleMs_;
  bool frameLoaded_;
  uint8_t frameBuf_[OLED_FB_BYTES];
};
