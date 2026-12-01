#include "settings_scene.h"

#include <stdio.h>
#include <string.h>

namespace {

constexpr const char* kItemLabels[11] = {
  "Brightness",
  "Touch Sens",
  "Motion Sens",
  "Web Dashboard",
  "Wi-Fi Portal",
  "Wi-Fi Sync Now",
  "BLE Hub",
  "Timezone",
  "Calibrate IMU",
  "Reset Steps",
  "Factory Reset"
};

// SoftAP SSIDs displayed in AP status screen (matches WifiScheduler::DASHBOARD_AP_SSID
// and WifiScheduler::PORTAL_AP_SSID; live IP is read dynamically from INetService::ipAddress()).
constexpr const char* kDashboardApSsid = "MochiPet-Dash";
constexpr const char* kPortalApSsid = "MochiPet-Setup";
constexpr int32_t kTzStepSec = 1800;        // +/- 30 minutes
constexpr int32_t kTzMinSec = -12 * 3600;   // UTC-12:00
constexpr int32_t kTzMaxSec = 14 * 3600;    // UTC+14:00

void formatTimezone(int32_t offsetSec, char* outBuf, size_t outSize) {
  const char sign = (offsetSec < 0) ? '-' : '+';
  const int32_t absSec = (offsetSec < 0) ? -offsetSec : offsetSec;
  const int32_t hours = absSec / 3600;
  const int32_t mins = (absSec % 3600) / 60;
  snprintf(outBuf, outSize, "%c%02ld:%02ld",
           sign,
           static_cast<long>(hours),
           static_cast<long>(mins));
}

void stopConflictingRadiosForWifi(SystemContext& ctx) {
  if (ctx.ble != nullptr && ctx.ble->isRunning()) {
    ctx.ble->stop();
  }
  if (ctx.espnow != nullptr && ctx.espnow->isRunning()) {
    ctx.espnow->stop();
  }
}

} // namespace

SettingsScene::SettingsScene()
    : mode_(Mode::BROWSE),
      selected_(0),
      scrollTop_(0),
      apIsPortal_(false),
      brightness_(207),
      touchSens_(3),
      motionSens_(3),
      tzOffsetSec_(0) {}

void SettingsScene::syncCachedValues(SystemContext& ctx) {
  if (ctx.renderer) {
    brightness_ = ctx.renderer->brightness();
  } else if (ctx.storage) {
    brightness_ = static_cast<uint8_t>(ctx.storage->getU32(NvsNs::SYS, NvsKey::BRIGHTNESS, 207) & 0xFFU);
  }

  if (ctx.input) {
    touchSens_ = ctx.input->sensitivity();
  } else if (ctx.storage) {
    touchSens_ = static_cast<uint8_t>(ctx.storage->getU32(NvsNs::SYS, NvsKey::TOUCH_SENS, 3));
  }

  if (ctx.motion) {
    motionSens_ = ctx.motion->sensitivity();
  } else if (ctx.storage) {
    motionSens_ = static_cast<uint8_t>(ctx.storage->getU32(NvsNs::SYS, NvsKey::MOTION_SENS, 3));
  }

  if (ctx.time) {
    tzOffsetSec_ = ctx.time->now().tzOffsetSec;
  } else if (ctx.storage) {
    tzOffsetSec_ = ctx.storage->getI32(NvsNs::SYS, NvsKey::TZ_OFFSET, 0);
  }
}

void SettingsScene::onEnter(SystemContext& ctx) {
  mode_ = Mode::BROWSE;
  syncCachedValues(ctx);
}

void SettingsScene::adjustSelectedValue(SystemContext& ctx, int8_t delta) {
  if (delta == 0) {
    return;
  }
  switch (selected_) {
    case ITEM_BRIGHTNESS: {
      int16_t next = static_cast<int16_t>(brightness_) + static_cast<int16_t>(delta) * 32;
      if (next < 16) next = 16;
      if (next > 255) next = 255;
      brightness_ = static_cast<uint8_t>(next);
      if (ctx.renderer) {
        ctx.renderer->setBrightness(brightness_);
      }
      if (ctx.storage) {
        ctx.storage->putU32(NvsNs::SYS, NvsKey::BRIGHTNESS, brightness_);
      }
      break;
    }

    case ITEM_TOUCH_SENS: {
      int16_t next = static_cast<int16_t>(touchSens_) + delta;
      if (next < 1) next = 1;
      if (next > 5) next = 5;
      touchSens_ = static_cast<uint8_t>(next);
      if (ctx.input) {
        ctx.input->setSensitivity(touchSens_);
      }
      if (ctx.storage) {
        ctx.storage->putU32(NvsNs::SYS, NvsKey::TOUCH_SENS, touchSens_);
      }
      break;
    }

    case ITEM_MOTION_SENS: {
      int16_t next = static_cast<int16_t>(motionSens_) + delta;
      if (next < 1) next = 1;
      if (next > 5) next = 5;
      motionSens_ = static_cast<uint8_t>(next);
      if (ctx.motion) {
        ctx.motion->setSensitivity(motionSens_);
      }
      if (ctx.storage) {
        ctx.storage->putU32(NvsNs::SYS, NvsKey::MOTION_SENS, motionSens_);
      }
      break;
    }

    case ITEM_TZ_OFFSET: {
      int32_t next = tzOffsetSec_ + static_cast<int32_t>(delta) * kTzStepSec;
      if (next < kTzMinSec) next = kTzMinSec;
      if (next > kTzMaxSec) next = kTzMaxSec;
      tzOffsetSec_ = next;
      if (ctx.time) {
        ctx.time->setTimezoneOffset(tzOffsetSec_);
      }
      if (ctx.storage) {
        ctx.storage->putI32(NvsNs::SYS, NvsKey::TZ_OFFSET, tzOffsetSec_);
      }
      break;
    }

    default:
      break;
  }
}

void SettingsScene::activateSelected(SystemContext& ctx) {
  switch (selected_) {
    case ITEM_BRIGHTNESS:
    case ITEM_TOUCH_SENS:
    case ITEM_MOTION_SENS:
    case ITEM_TZ_OFFSET:
      mode_ = Mode::EDIT_VALUE;
      break;

    case ITEM_WEB_DASHBOARD:
      if (!ctx.net) {
        if (ctx.scenes) ctx.scenes->showToast("Net unavailable");
        break;
      }
      if (ctx.net->radioMode() == RadioMode::DASHBOARD_AP) {
        apIsPortal_ = false;
        mode_ = Mode::AP_STATUS_VIEW;
      } else {
        stopConflictingRadiosForWifi(ctx);
        if (ctx.net->startWebDashboard()) {
          apIsPortal_ = false;
          mode_ = Mode::AP_STATUS_VIEW;
        } else if (ctx.scenes) {
          ctx.scenes->showToast("AP start failed");
        }
      }
      break;

    case ITEM_CAPTIVE_PORTAL:
      if (!ctx.net) {
        if (ctx.scenes) ctx.scenes->showToast("Net unavailable");
        break;
      }
      stopConflictingRadiosForWifi(ctx);
      if (ctx.net->startCaptivePortal()) {
        apIsPortal_ = true;
        mode_ = Mode::AP_STATUS_VIEW;
      } else if (ctx.scenes) {
        ctx.scenes->showToast("Portal failed");
      }
      break;

    case ITEM_WIFI_SYNC:
      if (!ctx.net) {
        if (ctx.scenes) ctx.scenes->showToast("Net unavailable");
        break;
      }
      stopConflictingRadiosForWifi(ctx);
      if (ctx.net->requestBurstSync(true, true, true)) {
        if (ctx.scenes) ctx.scenes->showToast("Wi-Fi Syncing...");
      } else {
        if (ctx.scenes) ctx.scenes->showToast("Radio busy");
      }
      break;

    case ITEM_BLE_TOGGLE:
      if (!ctx.ble) {
        if (ctx.scenes) ctx.scenes->showToast("BLE unavailable");
        break;
      }
      if (ctx.ble->isRunning()) {
        ctx.ble->stop();
        if (ctx.scenes) ctx.scenes->showToast("BLE Hub OFF");
      } else {
        if (ctx.ble->start()) {
          if (ctx.scenes) ctx.scenes->showToast("BLE Hub ON");
        } else if (ctx.scenes) {
          const bool wifiActive = (ctx.net != nullptr) &&
              (ctx.net->radioMode() == RadioMode::WIFI_BURST ||
               ctx.net->radioMode() == RadioMode::DASHBOARD_AP);
          ctx.scenes->showToast(wifiActive ? "Stop Wi-Fi first" : "Radio busy");
        }
      }
      break;

    case ITEM_CAL_IMU:
      if (!ctx.motion) {
        if (ctx.scenes) ctx.scenes->showToast("IMU unavailable");
        break;
      }
      if (ctx.motion->calibrate()) {
        if (ctx.scenes) ctx.scenes->showToast("IMU Calibrated");
      } else {
        if (ctx.scenes) ctx.scenes->showToast("IMU Cal Failed");
      }
      break;

    case ITEM_RESET_STEPS:
      if (ctx.motion) {
        ctx.motion->resetDailySteps();
        if (ctx.scenes) ctx.scenes->showToast("Steps Reset");
      } else if (ctx.scenes) {
        ctx.scenes->showToast("IMU unavailable");
      }
      break;

    case ITEM_FACTORY_RESET:
      mode_ = Mode::CONFIRM_FACTORY_RESET;
      break;

    default:
      break;
  }
}

void SettingsScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }
  const InputGesture g = ev.data.input.gesture;

  if (mode_ == Mode::EDIT_VALUE) {
    switch (g) {
      case InputGesture::TAP_L:
      case InputGesture::SWIPE_R_TO_L:
        adjustSelectedValue(ctx, -1);
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        break;

      case InputGesture::TAP_R:
      case InputGesture::SWIPE_L_TO_R:
        adjustSelectedValue(ctx, +1);
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
        break;

      case InputGesture::LONG_PRESS_L:
      case InputGesture::LONG_PRESS_R:
      case InputGesture::CHORD_BOTH:
        mode_ = Mode::BROWSE;
        if (ctx.audio) ctx.audio->play(SoundEffect::UI_CONFIRM);
        if (ctx.scenes) ctx.scenes->showToast("Saved", 1000);
        break;

      default:
        break;
    }
    return;
  }

  if (mode_ == Mode::AP_STATUS_VIEW) {
    if (g == InputGesture::LONG_PRESS_R || g == InputGesture::CHORD_BOTH) {
      if (ctx.net) {
        ctx.net->stopWifi();
      }
      mode_ = Mode::BROWSE;
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->showToast("Wi-Fi AP Stopped");
    } else if (g == InputGesture::LONG_PRESS_L || g == InputGesture::TAP_L) {
      mode_ = Mode::BROWSE;
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
    }
    return;
  }

  if (mode_ == Mode::CONFIRM_FACTORY_RESET) {
    if (g == InputGesture::LONG_PRESS_R || g == InputGesture::CHORD_BOTH) {
      bool ok = false;
      if (ctx.storage) {
        ok = ctx.storage->factoryReset();
      }
      if (ctx.motion) {
        ctx.motion->resetDailySteps();
      }
      brightness_ = 207;
      touchSens_ = 3;
      motionSens_ = 3;
      tzOffsetSec_ = 0;
      if (ctx.renderer) ctx.renderer->setBrightness(brightness_);
      if (ctx.input) ctx.input->setSensitivity(touchSens_);
      if (ctx.motion) ctx.motion->setSensitivity(motionSens_);
      if (ctx.time) ctx.time->setTimezoneOffset(0);
      mode_ = Mode::BROWSE;
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CONFIRM);
      if (ctx.scenes) {
        ctx.scenes->showToast(ok ? "Factory Reset!" : "Reset Error", 2000);
      }
    } else if (g == InputGesture::TAP_L || g == InputGesture::LONG_PRESS_L) {
      mode_ = Mode::BROWSE;
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->showToast("Cancelled", 1000);
    }
    return;
  }

  // Mode::BROWSE
  switch (g) {
    case InputGesture::TAP_L:
    case InputGesture::SWIPE_R_TO_L:
      selected_ = (selected_ == 0) ? static_cast<uint8_t>(ITEM_COUNT - 1U) : static_cast<uint8_t>(selected_ - 1U);
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      break;

    case InputGesture::TAP_R:
    case InputGesture::SWIPE_L_TO_R:
      selected_ = static_cast<uint8_t>((selected_ + 1U) % ITEM_COUNT);
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      break;

    case InputGesture::LONG_PRESS_R:
    case InputGesture::CHORD_BOTH:
    case InputGesture::DOUBLE_TAP_R:
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_CONFIRM);
      activateSelected(ctx);
      break;

    case InputGesture::LONG_PRESS_L:
      if (ctx.audio) ctx.audio->play(SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      break;

    default:
      break;
  }
}

void SettingsScene::update(SystemContext& ctx, uint32_t dtMs) {
  (void)ctx;
  (void)dtMs;
}

void SettingsScene::formatItemValue(SystemContext& ctx, uint8_t itemIdx, char* outBuf, size_t outSize) const {
  switch (itemIdx) {
    case ITEM_BRIGHTNESS: {
      const unsigned pct = (static_cast<unsigned>(brightness_) * 100U) / 255U;
      snprintf(outBuf, outSize, "%u%%", pct);
      break;
    }
    case ITEM_TOUCH_SENS:
      snprintf(outBuf, outSize, "%u/5", static_cast<unsigned>(touchSens_));
      break;
    case ITEM_MOTION_SENS:
      snprintf(outBuf, outSize, "%u/5", static_cast<unsigned>(motionSens_));
      break;
    case ITEM_WEB_DASHBOARD:
      if (ctx.net && ctx.net->radioMode() == RadioMode::DASHBOARD_AP) {
        snprintf(outBuf, outSize, "ON");
      } else {
        snprintf(outBuf, outSize, "GO");
      }
      break;
    case ITEM_CAPTIVE_PORTAL:
    case ITEM_WIFI_SYNC:
    case ITEM_CAL_IMU:
    case ITEM_RESET_STEPS:
      snprintf(outBuf, outSize, ">");
      break;
    case ITEM_BLE_TOGGLE:
      if (ctx.ble && ctx.ble->isRunning()) {
        snprintf(outBuf, outSize, ctx.ble->isConnected() ? "CONN" : "ON");
      } else {
        snprintf(outBuf, outSize, "OFF");
      }
      break;
    case ITEM_TZ_OFFSET:
      formatTimezone(tzOffsetSec_, outBuf, outSize);
      break;
    case ITEM_FACTORY_RESET:
      snprintf(outBuf, outSize, "!!");
      break;
    default:
      outBuf[0] = '\0';
      break;
  }
}

void SettingsScene::drawBrowseList(SystemContext& ctx, IRenderer& r) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.drawText(2, 1, (mode_ == Mode::EDIT_VALUE) ? "EDIT SETTING" : "SETTINGS", 1, Color::ON);
  r.drawLine(0, 10, static_cast<int16_t>(w - 1), 10, Color::ON);

  const int16_t listTop = 12;
  const int16_t footerH = 9;
  const int16_t rowH = 11;
  const int16_t availH = static_cast<int16_t>(h - listTop - footerH);
  uint8_t visibleRows = (availH >= rowH) ? static_cast<uint8_t>(availH / rowH) : 1;
  if (visibleRows > ITEM_COUNT) {
    visibleRows = ITEM_COUNT;
  }

  if (selected_ < scrollTop_) {
    scrollTop_ = selected_;
  } else if (selected_ >= static_cast<uint8_t>(scrollTop_ + visibleRows)) {
    scrollTop_ = static_cast<uint8_t>(selected_ - visibleRows + 1U);
  }

  const int16_t contentW = static_cast<int16_t>(w - 6);
  for (uint8_t row = 0; row < visibleRows; ++row) {
    const uint8_t idx = static_cast<uint8_t>(scrollTop_ + row);
    if (idx >= ITEM_COUNT) {
      break;
    }
    const int16_t y = static_cast<int16_t>(listTop + row * rowH);
    const bool isSel = (idx == selected_);

    if (isSel) {
      if (mode_ == Mode::EDIT_VALUE) {
        r.drawRoundRect(1, y, static_cast<int16_t>(contentW - 1), static_cast<int16_t>(rowH - 1), 2, Color::ON);
      } else {
        r.fillRoundRect(1, y, static_cast<int16_t>(contentW - 1), static_cast<int16_t>(rowH - 1), 2, Color::ON);
      }
    }

    const Color textCol = (isSel && mode_ != Mode::EDIT_VALUE) ? Color::OFF : Color::ON;
    r.drawText(4, static_cast<int16_t>(y + 2), kItemLabels[idx], 1, textCol);

    char valBuf[14];
    formatItemValue(ctx, idx, valBuf, sizeof(valBuf));
    char dispVal[18];
    if (isSel && mode_ == Mode::EDIT_VALUE) {
      snprintf(dispVal, sizeof(dispVal), "<%s>", valBuf);
    } else {
      snprintf(dispVal, sizeof(dispVal), "%s", valBuf);
    }
    const int16_t valW = static_cast<int16_t>(strlen(dispVal) * 6U);
    r.drawText(static_cast<int16_t>(contentW - valW - 2), static_cast<int16_t>(y + 2), dispVal, 1, textCol);
  }

  // Right scrollbar
  const int16_t sbX = static_cast<int16_t>(w - 3);
  const int16_t sbH = static_cast<int16_t>(visibleRows * rowH - 2);
  r.drawLine(sbX, listTop, sbX, static_cast<int16_t>(listTop + sbH), Color::ON);
  if (ITEM_COUNT > visibleRows && sbH > 6) {
    const int16_t thumbH = static_cast<int16_t>((sbH * visibleRows) / ITEM_COUNT);
    const int16_t maxTravel = static_cast<int16_t>(sbH - thumbH);
    const int16_t thumbY = static_cast<int16_t>(
        listTop + (maxTravel * scrollTop_) / (ITEM_COUNT - visibleRows));
    r.fillRect(static_cast<int16_t>(sbX - 1), thumbY, 3, (thumbH < 4) ? 4 : thumbH, Color::ON);
  }

  if (mode_ == Mode::EDIT_VALUE) {
    r.drawText(2, static_cast<int16_t>(h - 8), "L:-  R:+  Hold:Done", 1, Color::ON);
  } else {
    r.drawText(2, static_cast<int16_t>(h - 8), "L-Hold:Back R-Hold:OK", 1, Color::ON);
  }
}

void SettingsScene::drawApStatusView(SystemContext& ctx, IRenderer& r) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.drawTextCentered(1, apIsPortal_ ? "CAPTIVE PORTAL" : "WEB DASHBOARD", 1, Color::ON);
  r.drawLine(0, 10, static_cast<int16_t>(w - 1), 10, Color::ON);

  char ssidLine[28];
  snprintf(ssidLine, sizeof(ssidLine), "AP: %s", apIsPortal_ ? kPortalApSsid : kDashboardApSsid);
  r.drawText(4, 14, ssidLine, 1, Color::ON);

  const char* ip = (ctx.net && ctx.net->ipAddress() && ctx.net->ipAddress()[0] != '\0')
      ? ctx.net->ipAddress()
      : "192.168.4.1";
  char ipLine[28];
  snprintf(ipLine, sizeof(ipLine), "http://%s", ip);
  r.drawText(4, 25, ipLine, 1, Color::ON);

  if (apIsPortal_) {
    r.drawText(4, 37, "Set Wi-Fi SSID/Pass", 1, Color::ON);
  } else {
    r.drawText(4, 37, "Edit VIP/Imgs/All", 1, Color::ON);
  }

  r.drawLine(0, static_cast<int16_t>(h - 11), static_cast<int16_t>(w - 1), static_cast<int16_t>(h - 11), Color::ON);
  r.drawText(2, static_cast<int16_t>(h - 8), "L:Hide  R-Hold:Stop", 1, Color::ON);
}

void SettingsScene::drawFactoryResetConfirm(IRenderer& r) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.drawRoundRect(4, 4, static_cast<int16_t>(w - 8), static_cast<int16_t>(h - 8), 3, Color::ON);
  r.drawTextCentered(10, "FACTORY RESET?", 1, Color::ON);
  r.drawTextCentered(23, "Erases pet, Wi-Fi,", 1, Color::ON);
  r.drawTextCentered(32, "scores & images!", 1, Color::ON);
  r.drawTextCentered(45, "R-Hold:YES  L:NO", 1, Color::ON);
}

void SettingsScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);
  if (mode_ == Mode::AP_STATUS_VIEW) {
    drawApStatusView(ctx, r);
  } else if (mode_ == Mode::CONFIRM_FACTORY_RESET) {
    drawFactoryResetConfirm(r);
  } else {
    drawBrowseList(ctx, r);
  }
}

void SettingsScene::onExit(SystemContext& ctx) {
  (void)ctx;
  mode_ = Mode::BROWSE;
}
