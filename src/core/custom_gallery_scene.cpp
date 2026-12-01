#include "custom_gallery_scene.h"

#include <stdio.h>
#include <string.h>

CustomGalleryScene::CustomGalleryScene()
    : itemCount_(0),
      selectedIdx_(0),
      currentFrame_(0),
      frameAccumMs_(0),
      hudVisibleMs_(0),
      frameLoaded_(false) {
  memset(items_, 0, sizeof(items_));
  memset(frameBuf_, 0, sizeof(frameBuf_));
}

void CustomGalleryScene::persistSelectedName(SystemContext& ctx) {
  if (ctx.storage && itemCount_ > 0 && selectedIdx_ < itemCount_) {
    ctx.storage->putString(NvsNs::SYS, NvsKey::ACTIVE_IMG, items_[selectedIdx_].name);
  }
}

bool CustomGalleryScene::loadCurrentFrame(SystemContext& ctx) {
  frameLoaded_ = false;
  if (!ctx.storage || itemCount_ == 0 || selectedIdx_ >= itemCount_) {
    return false;
  }

  uint8_t totalFrames = items_[selectedIdx_].frames;
  uint16_t delayMs = items_[selectedIdx_].frameDelayMs;
  const bool ok = ctx.storage->loadCustomImageFrame(
      items_[selectedIdx_].name,
      currentFrame_,
      frameBuf_,
      &totalFrames,
      &delayMs);

  if (ok) {
    items_[selectedIdx_].frames = (totalFrames > 0) ? totalFrames : 1;
    items_[selectedIdx_].frameDelayMs = (delayMs >= MIN_FRAME_DELAY_MS) ? delayMs : MIN_FRAME_DELAY_MS;
    frameLoaded_ = true;
  }
  return ok;
}

void CustomGalleryScene::reloadImages(SystemContext& ctx, bool restoreSavedSelection) {
  itemCount_ = 0;
  frameLoaded_ = false;
  currentFrame_ = 0;
  frameAccumMs_ = 0;

  if (ctx.storage) {
    itemCount_ = ctx.storage->listCustomImages(items_, MAX_CUSTOM_IMAGES);
  }
  if (itemCount_ == 0) {
    selectedIdx_ = 0;
    return;
  }

  if (restoreSavedSelection && ctx.storage) {
    char savedName[MAX_CUSTOM_NAME_LEN];
    savedName[0] = '\0';
    ctx.storage->getString(NvsNs::SYS, NvsKey::ACTIVE_IMG, savedName, sizeof(savedName), "");
    if (savedName[0] != '\0') {
      for (uint8_t i = 0; i < itemCount_; ++i) {
        if (strcmp(items_[i].name, savedName) == 0) {
          selectedIdx_ = i;
          break;
        }
      }
    }
  }

  if (selectedIdx_ >= itemCount_) {
    selectedIdx_ = 0;
  }
  loadCurrentFrame(ctx);
  hudVisibleMs_ = HUD_SHOW_MS;
}

void CustomGalleryScene::onEnter(SystemContext& ctx) {
  reloadImages(ctx, true);
}

void CustomGalleryScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type == EventType::CUSTOM_IMAGE_UPDATED) {
    reloadImages(ctx, false);
    if (ctx.scenes) {
      ctx.scenes->showToast("Gallery Updated", 1400);
    }
    return;
  }

  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  switch (ev.data.input.gesture) {
    case InputGesture::TAP_L:
    case InputGesture::SWIPE_R_TO_L:
      if (itemCount_ > 0) {
        selectedIdx_ = (selectedIdx_ == 0)
            ? static_cast<uint8_t>(itemCount_ - 1U)
            : static_cast<uint8_t>(selectedIdx_ - 1U);
        currentFrame_ = 0;
        frameAccumMs_ = 0;
        loadCurrentFrame(ctx);
        persistSelectedName(ctx);
        hudVisibleMs_ = HUD_SHOW_MS;
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      }
      break;

    case InputGesture::TAP_R:
    case InputGesture::SWIPE_L_TO_R:
      if (itemCount_ > 0) {
        selectedIdx_ = static_cast<uint8_t>((selectedIdx_ + 1U) % itemCount_);
        currentFrame_ = 0;
        frameAccumMs_ = 0;
        loadCurrentFrame(ctx);
        persistSelectedName(ctx);
        hudVisibleMs_ = HUD_SHOW_MS;
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      }
      break;

    case InputGesture::CHORD_BOTH:
      hudVisibleMs_ = (hudVisibleMs_ > 0) ? 0 : HUD_SHOW_MS;
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      break;

    case InputGesture::DOUBLE_TAP_L:
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->switchTo(SceneId::PET_HOME);
      break;

    case InputGesture::LONG_PRESS_L:
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      break;

    default:
      break;
  }
}

void CustomGalleryScene::update(SystemContext& ctx, uint32_t dtMs) {
  if (hudVisibleMs_ > 0) {
    if (dtMs >= hudVisibleMs_) {
      hudVisibleMs_ = 0;
    } else {
      hudVisibleMs_ -= dtMs;
    }
  }

  if (itemCount_ == 0 || selectedIdx_ >= itemCount_) {
    return;
  }

  const uint8_t totalFrames = items_[selectedIdx_].frames;
  if (totalFrames <= 1) {
    return;
  }

  uint16_t delayMs = items_[selectedIdx_].frameDelayMs;
  if (delayMs < MIN_FRAME_DELAY_MS) {
    delayMs = MIN_FRAME_DELAY_MS;
  }

  frameAccumMs_ += dtMs;
  if (frameAccumMs_ >= delayMs) {
    const uint32_t steps = frameAccumMs_ / delayMs;
    frameAccumMs_ %= delayMs;
    currentFrame_ = static_cast<uint8_t>((currentFrame_ + steps) % totalFrames);
    loadCurrentFrame(ctx);
  }
}

void CustomGalleryScene::draw(SystemContext& ctx, IRenderer& r) {
  (void)ctx;
  r.clear(Color::OFF);

  const int16_t w = r.width();
  const int16_t h = r.height();

  if (itemCount_ == 0) {
    r.drawTextCentered(2, "CUSTOM GALLERY", 1, Color::ON);
    r.drawLine(0, 11, static_cast<int16_t>(w - 1), 11, Color::ON);
    r.drawRoundRect(6, 16, static_cast<int16_t>(w - 12), static_cast<int16_t>(h - 28), 3, Color::ON);
    r.drawTextCentered(22, "No images saved", 1, Color::ON);
    r.drawTextCentered(33, "Upload via", 1, Color::ON);
    r.drawTextCentered(42, "Web Dashboard", 1, Color::ON);
    r.drawText(2, static_cast<int16_t>(h - 8), "L-Hold:Back", 1, Color::ON);
    return;
  }

  if (frameLoaded_) {
    r.drawBitmap1bpp(0, 0, frameBuf_, w, h, Color::ON);
  } else {
    r.drawTextCentered(static_cast<int16_t>(h / 2 - 4), "Load error", 1, Color::ON);
  }

  if (hudVisibleMs_ > 0) {
    const int16_t barH = 11;
    const int16_t barY = static_cast<int16_t>(h - barH);
    r.fillRect(0, barY, w, barH, Color::OFF);
    r.drawLine(0, barY, static_cast<int16_t>(w - 1), barY, Color::ON);

    char nameBuf[16];
    snprintf(nameBuf, sizeof(nameBuf), "%.13s", items_[selectedIdx_].name);
    r.drawText(2, static_cast<int16_t>(barY + 2), nameBuf, 1, Color::ON);

    char idxBuf[12];
    if (items_[selectedIdx_].frames > 1) {
      snprintf(idxBuf, sizeof(idxBuf), "%u/%u*",
               static_cast<unsigned>(selectedIdx_ + 1U),
               static_cast<unsigned>(itemCount_));
    } else {
      snprintf(idxBuf, sizeof(idxBuf), "%u/%u",
               static_cast<unsigned>(selectedIdx_ + 1U),
               static_cast<unsigned>(itemCount_));
    }
    const int16_t idxW = static_cast<int16_t>(strlen(idxBuf) * 6U);
    r.drawText(static_cast<int16_t>(w - idxW - 2), static_cast<int16_t>(barY + 2), idxBuf, 1, Color::ON);
  }
}

void CustomGalleryScene::onExit(SystemContext& ctx) {
  (void)ctx;
}
