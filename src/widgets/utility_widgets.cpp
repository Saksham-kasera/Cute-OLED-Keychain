#include "utility_widgets.h"
#include "contracts/nvs_keys.h"
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint32_t kPomoFocusMs = 25UL * 60UL * 1000UL;
constexpr uint32_t kPomoBreakMs = 5UL * 60UL * 1000UL;

void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) {
    ctx.audio->play(fx);
  }
}
}  // namespace

const uint8_t UtilityWidgetsScene::kTimerPresetsMin[UtilityWidgetsScene::kTimerPresetCount] = {
  1, 3, 5, 10, 25
};

const char* UtilityWidgetsScene::kHabitNames[3] = {
  "Water",
  "Move",
  "Read"
};

UtilityWidgetsScene::UtilityWidgetsScene()
  : page_(Page::STOPWATCH),
    animMs_(0),
    swElapsedMs_(0),
    swLapMs_(0),
    swRunning_(false),
    timerPresetIdx_(2),  // Default 5 min
    timerRemainMs_(5UL * 60UL * 1000UL),
    timerRunning_(false),
    timerFinished_(false),
    pomoRunning_(false),
    pomoIsBreak_(false),
    pomoRemainMs_(kPomoFocusMs),
    pomoSessions_(0),
    streaks_{},
    habitCursor_(0),
    steps_{},
    stepsShowSum_(false),
    stepsDirty_(false),
    stepsSaveAccumMs_(0),
    tickerScrollPx_(0),
    tickerPaused_(false) {
  streaks_.magic = kStreaksMagic;
  streaks_.version = 1;
  steps_.magic = kStepsMagic;
  steps_.version = 1;
  snprintf(tickerSym_, sizeof(tickerSym_), "BTC/USD");
}

void UtilityWidgetsScene::onEnter(SystemContext& ctx) {
  loadPersistedData(ctx);
  syncStepsFromImu(ctx);
  tickerScrollPx_ = 0;
}

void UtilityWidgetsScene::onExit(SystemContext& ctx) {
  if (stepsDirty_) {
    saveSteps(ctx);
    stepsDirty_ = false;
  }
}

int32_t UtilityWidgetsScene::currentLocalDay(SystemContext& ctx, bool& validOut) {
  validOut = false;
  if (!ctx.time) return 0;
  TimeSnapshot ts = ctx.time->now();
  if (!ts.timeValid) return 0;
  validOut = true;
  int64_t localSec = ts.epochSec + ts.tzOffsetSec;
  int64_t day = (localSec >= 0) ? (localSec / 86400) : ((localSec - 86399) / 86400);
  return static_cast<int32_t>(day);
}

void UtilityWidgetsScene::loadPersistedData(SystemContext& ctx) {
  if (!ctx.storage) return;

  StreaksBlob tmpStreaks{};
  size_t sLen = ctx.storage->getBlob(NvsNs::WIDGETS, NvsKey::STREAKS, &tmpStreaks, sizeof(tmpStreaks));
  if (sLen == sizeof(StreaksBlob) && tmpStreaks.magic == kStreaksMagic && tmpStreaks.version == 1) {
    streaks_ = tmpStreaks;
  }

  StepsHistBlob tmpSteps{};
  size_t hLen = ctx.storage->getBlob(NvsNs::WIDGETS, NvsKey::STEPS_HIST, &tmpSteps, sizeof(tmpSteps));
  if (hLen == sizeof(StepsHistBlob) && tmpSteps.magic == kStepsMagic && tmpSteps.version == 1) {
    steps_ = tmpSteps;
  }

  char symBuf[20];
  size_t symLen = ctx.storage->getString(NvsNs::WIDGETS, NvsKey::TICKER_SYM, symBuf, sizeof(symBuf), "BTC/USD");
  if (symLen > 0 && symBuf[0] != '\0') {
    snprintf(tickerSym_, sizeof(tickerSym_), "%s", symBuf);
  }
}

void UtilityWidgetsScene::saveStreaks(SystemContext& ctx) {
  if (ctx.storage) {
    streaks_.magic = kStreaksMagic;
    streaks_.version = 1;
    ctx.storage->putBlob(NvsNs::WIDGETS, NvsKey::STREAKS, &streaks_, sizeof(streaks_));
  }
}

void UtilityWidgetsScene::saveSteps(SystemContext& ctx) {
  if (ctx.storage) {
    steps_.magic = kStepsMagic;
    steps_.version = 1;
    ctx.storage->putBlob(NvsNs::WIDGETS, NvsKey::STEPS_HIST, &steps_, sizeof(steps_));
  }
}

void UtilityWidgetsScene::syncStepsFromImu(SystemContext& ctx) {
  bool dayValid = false;
  int32_t today = currentLocalDay(ctx, dayValid);

  if (dayValid && steps_.lastDay != 0 && today > steps_.lastDay) {
    int32_t delta = today - steps_.lastDay;
    if (delta >= 7) {
      memset(steps_.days, 0, sizeof(steps_.days));
    } else {
      for (int i = 0; i < 7 - delta; ++i) {
        steps_.days[i] = steps_.days[i + delta];
      }
      for (int i = 7 - delta; i < 7; ++i) {
        steps_.days[i] = 0;
      }
    }
    steps_.lastDay = today;
    stepsDirty_ = true;
  } else if (dayValid && steps_.lastDay == 0) {
    steps_.lastDay = today;
    stepsDirty_ = true;
  }

  if (ctx.motion) {
    uint32_t live = ctx.motion->getSnapshot().stepCount;
    if (live != steps_.days[6]) {
      steps_.days[6] = live;
      stepsDirty_ = true;
    }
  }
}

void UtilityWidgetsScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  // Back to launcher
  if (g == InputGesture::LONG_PRESS_L) {
    playFx(ctx, SoundEffect::UI_BACK);
    if (ctx.scenes) ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
    return;
  }

  // Page cycling: SWIPE_R_TO_L or TAP_R -> next, SWIPE_L_TO_R -> prev
  if (g == InputGesture::TAP_R || g == InputGesture::SWIPE_R_TO_L) {
    uint8_t next = (static_cast<uint8_t>(page_) + 1) % static_cast<uint8_t>(Page::COUNT);
    page_ = static_cast<Page>(next);
    tickerScrollPx_ = 0;
    playFx(ctx, SoundEffect::UI_CLICK);
    return;
  }
  if (g == InputGesture::SWIPE_L_TO_R) {
    uint8_t prev = (static_cast<uint8_t>(page_) + static_cast<uint8_t>(Page::COUNT) - 1) %
                   static_cast<uint8_t>(Page::COUNT);
    page_ = static_cast<Page>(prev);
    tickerScrollPx_ = 0;
    playFx(ctx, SoundEffect::UI_CLICK);
    return;
  }

  // Per-page interaction via TAP_L / CHORD_BOTH / DOUBLE_TAP_*
  switch (page_) {
    case Page::STOPWATCH:
      if (g == InputGesture::TAP_L) {
        swRunning_ = !swRunning_;
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::CHORD_BOTH || g == InputGesture::DOUBLE_TAP_L) {
        swRunning_ = false;
        swElapsedMs_ = 0;
        swLapMs_ = 0;
        playFx(ctx, SoundEffect::UI_BACK);
      } else if (g == InputGesture::DOUBLE_TAP_R && swElapsedMs_ > 0) {
        swLapMs_ = swElapsedMs_;
        playFx(ctx, SoundEffect::UI_CONFIRM);
      }
      break;

    case Page::TIMER:
      if (g == InputGesture::TAP_L) {
        if (timerFinished_) {
          timerFinished_ = false;
          timerRemainMs_ = static_cast<uint32_t>(kTimerPresetsMin[timerPresetIdx_]) * 60000UL;
          playFx(ctx, SoundEffect::UI_CONFIRM);
        } else {
          timerRunning_ = !timerRunning_;
          playFx(ctx, SoundEffect::UI_CLICK);
        }
      } else if (g == InputGesture::CHORD_BOTH) {
        timerRunning_ = false;
        timerFinished_ = false;
        timerPresetIdx_ = static_cast<uint8_t>((timerPresetIdx_ + 1) % kTimerPresetCount);
        timerRemainMs_ = static_cast<uint32_t>(kTimerPresetsMin[timerPresetIdx_]) * 60000UL;
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::DOUBLE_TAP_L) {
        timerRunning_ = false;
        timerFinished_ = false;
        timerRemainMs_ = static_cast<uint32_t>(kTimerPresetsMin[timerPresetIdx_]) * 60000UL;
        playFx(ctx, SoundEffect::UI_BACK);
      }
      break;

    case Page::POMODORO:
      if (g == InputGesture::TAP_L) {
        pomoRunning_ = !pomoRunning_;
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::CHORD_BOTH) {
        pomoRunning_ = false;
        pomoRemainMs_ = pomoIsBreak_ ? kPomoBreakMs : kPomoFocusMs;
        playFx(ctx, SoundEffect::UI_BACK);
      } else if (g == InputGesture::DOUBLE_TAP_L) {
        pomoRunning_ = false;
        pomoIsBreak_ = !pomoIsBreak_;
        pomoRemainMs_ = pomoIsBreak_ ? kPomoBreakMs : kPomoFocusMs;
        playFx(ctx, SoundEffect::UI_CLICK);
      }
      break;

    case Page::STATUS:
      if (g == InputGesture::TAP_L || g == InputGesture::CHORD_BOTH) {
        if (ctx.net && g == InputGesture::CHORD_BOTH) {
          bool ok = ctx.net->requestBurstSync(false, false, true);
          if (ctx.scenes) ctx.scenes->showToast(ok ? "Syncing..." : "Radio busy", 1400);
        } else if (ctx.scenes) {
          ctx.scenes->showToast("Status live", 1000);
        }
        playFx(ctx, SoundEffect::UI_CLICK);
      }
      break;

    case Page::HABITS:
      if (g == InputGesture::TAP_L) {
        habitCursor_ = static_cast<uint8_t>((habitCursor_ + 1) % 3);
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::CHORD_BOTH || g == InputGesture::DOUBLE_TAP_L) {
        bool dayValid = false;
        int32_t today = currentLocalDay(ctx, dayValid);
        if (dayValid) {
          if (streaks_.lastDay[habitCursor_] == today) {
            if (ctx.scenes) ctx.scenes->showToast("Done today!", 1200);
            playFx(ctx, SoundEffect::UI_CLICK);
          } else {
            if (streaks_.lastDay[habitCursor_] == today - 1) {
              streaks_.counts[habitCursor_]++;
            } else {
              streaks_.counts[habitCursor_] = 1;
            }
            streaks_.lastDay[habitCursor_] = today;
            streaks_.offlineChecked[habitCursor_] = 1;
            saveStreaks(ctx);
            playFx(ctx, SoundEffect::GAME_SCORE);
            if (ctx.scenes) ctx.scenes->showToast("Streak +1!", 1200);
          }
        } else {
          // Offline mode without synced calendar day: toggle & increment
          streaks_.counts[habitCursor_]++;
          streaks_.offlineChecked[habitCursor_] = 1;
          saveStreaks(ctx);
          playFx(ctx, SoundEffect::GAME_SCORE);
          if (ctx.scenes) ctx.scenes->showToast("Logged +1!", 1200);
        }
      } else if (g == InputGesture::DOUBLE_TAP_R) {
        streaks_.counts[habitCursor_] = 0;
        streaks_.lastDay[habitCursor_] = 0;
        streaks_.offlineChecked[habitCursor_] = 0;
        saveStreaks(ctx);
        playFx(ctx, SoundEffect::UI_BACK);
        if (ctx.scenes) ctx.scenes->showToast("Streak reset", 1200);
      }
      break;

    case Page::STEPS:
      if (g == InputGesture::TAP_L) {
        stepsShowSum_ = !stepsShowSum_;
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::CHORD_BOTH) {
        if (ctx.motion) {
          ctx.motion->resetDailySteps();
        }
        steps_.days[6] = 0;
        saveSteps(ctx);
        stepsDirty_ = false;
        playFx(ctx, SoundEffect::UI_BACK);
        if (ctx.scenes) ctx.scenes->showToast("Today steps reset", 1300);
      }
      break;

    case Page::TICKER:
      if (g == InputGesture::TAP_L) {
        tickerPaused_ = !tickerPaused_;
        playFx(ctx, SoundEffect::UI_CLICK);
      } else if (g == InputGesture::CHORD_BOTH) {
        if (ctx.net) {
          bool ok = ctx.net->requestBurstSync(true, false, false);
          if (ctx.scenes) ctx.scenes->showToast(ok ? "Refreshing..." : "Offline/Busy", 1400);
          playFx(ctx, ok ? SoundEffect::UI_CONFIRM : SoundEffect::UI_BACK);
        }
      }
      break;

    default:
      break;
  }
}

void UtilityWidgetsScene::update(SystemContext& ctx, uint32_t dtMs) {
  animMs_ += dtMs;

  // 1. Stopwatch ticks in background across utility pages
  if (swRunning_) {
    swElapsedMs_ += dtMs;
  }

  // 2. Countdown timer
  if (timerRunning_ && !timerFinished_) {
    if (dtMs >= timerRemainMs_) {
      timerRemainMs_ = 0;
      timerRunning_ = false;
      timerFinished_ = true;
      playFx(ctx, SoundEffect::ALERT_NORMAL);
      if (ctx.scenes) ctx.scenes->showToast("Timer Finished!", 2000);
    } else {
      timerRemainMs_ -= dtMs;
    }
  }

  // 3. Pomodoro Focus Buddy
  if (pomoRunning_) {
    if (dtMs >= pomoRemainMs_) {
      if (!pomoIsBreak_) {
        pomoSessions_++;
        pomoIsBreak_ = true;
        pomoRemainMs_ = kPomoBreakMs;
        if (ctx.pet) {
          ctx.pet->addCoins(5);
          ctx.pet->triggerExpression(PetExpression::PROUD, 4000);
        }
        playFx(ctx, SoundEffect::GAME_WIN);
        if (ctx.scenes) ctx.scenes->showToast("Focus done! +5c", 2200);
      } else {
        pomoIsBreak_ = false;
        pomoRemainMs_ = kPomoFocusMs;
        playFx(ctx, SoundEffect::ALERT_NORMAL);
        if (ctx.scenes) ctx.scenes->showToast("Break over! Focus", 2000);
      }
    } else {
      pomoRemainMs_ -= dtMs;
    }
  }

  // 6. Step history live update & periodic wear-leveled persist (every 30s if dirty)
  syncStepsFromImu(ctx);
  stepsSaveAccumMs_ += dtMs;
  if (stepsDirty_ && stepsSaveAccumMs_ >= 30000UL) {
    stepsSaveAccumMs_ = 0;
    saveSteps(ctx);
    stepsDirty_ = false;
  }

  // 7. Ticker marquee scroll (advance 1 character every ~180 ms)
  if (page_ == Page::TICKER && !tickerPaused_) {
    if ((animMs_ / 180) != ((animMs_ - dtMs) / 180)) {
      tickerScrollPx_++;
    }
  }
}

const char* UtilityWidgetsScene::powerTierStr(PowerTier t) {
  switch (t) {
    case PowerTier::NORMAL:    return "NORM";
    case PowerTier::SAVER:     return "SAVER";
    case PowerTier::CRITICAL:  return "CRIT";
    case PowerTier::HIBERNATE: return "HIBRN";
    default:                   return "?";
  }
}

const char* UtilityWidgetsScene::radioModeStr(RadioMode m) {
  switch (m) {
    case RadioMode::OFF:          return "OFF";
    case RadioMode::WIFI_BURST:   return "WIFI";
    case RadioMode::DASHBOARD_AP: return "AP";
    case RadioMode::BLE_ACTIVE:   return "BLE";
    case RadioMode::ESPNOW_ACTIVE:return "NOW";
    default:                      return "?";
  }
}

void UtilityWidgetsScene::drawHeader(IRenderer& r, int16_t hdrH) const {
  const int16_t w = r.width();
  static const char* kTitles[static_cast<uint8_t>(Page::COUNT)] = {
    "STOPWATCH", "TIMER", "POMODORO", "SYS STATUS", "HABITS", "7D STEPS", "TICKER"
  };
  r.drawText(2, 1, kTitles[static_cast<uint8_t>(page_)], 1, Color::ON);

  char pgBuf[8];
  snprintf(pgBuf, sizeof(pgBuf), "%u/%u",
           static_cast<unsigned>(page_) + 1, static_cast<unsigned>(Page::COUNT));
  const int16_t pw = static_cast<int16_t>(strlen(pgBuf) * 6);
  r.drawText(w - pw - 2, 1, pgBuf, 1, Color::ON);
  r.drawLine(0, hdrH, w - 1, hdrH, Color::ON);
}

void UtilityWidgetsScene::drawStopwatch(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const uint32_t totalCs = swElapsedMs_ / 10UL;
  const uint32_t cs = totalCs % 100UL;
  const uint32_t totalSec = totalCs / 100UL;
  const uint32_t sec = totalSec % 60UL;
  const uint32_t min = (totalSec / 60UL) % 100UL;

  char mainBuf[16];
  snprintf(mainBuf, sizeof(mainBuf), "%02lu:%02lu.%02lu",
           static_cast<unsigned long>(min),
           static_cast<unsigned long>(sec),
           static_cast<unsigned long>(cs));

  const int16_t w = r.width();
  const uint8_t scale = (static_cast<int16_t>(strlen(mainBuf) * 12) <= w - 4) ? 2 : 1;
  const int16_t yMain = topY + (bodyH - 28) / 2;
  r.drawTextCentered(yMain, mainBuf, scale, Color::ON);

  char subBuf[28];
  if (swLapMs_ > 0) {
    const uint32_t lCs = (swLapMs_ / 10UL) % 100UL;
    const uint32_t lSec = (swLapMs_ / 1000UL) % 60UL;
    const uint32_t lMin = (swLapMs_ / 60000UL) % 100UL;
    snprintf(subBuf, sizeof(subBuf), "LAP %02lu:%02lu.%02lu",
             static_cast<unsigned long>(lMin),
             static_cast<unsigned long>(lSec),
             static_cast<unsigned long>(lCs));
  } else {
    snprintf(subBuf, sizeof(subBuf), swRunning_ ? "[RUNNING]" : "[PAUSED]");
  }
  r.drawTextCentered(yMain + (scale == 2 ? 19 : 13), subBuf, 1, Color::ON);
}

void UtilityWidgetsScene::drawTimer(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  const uint32_t totalMs = static_cast<uint32_t>(kTimerPresetsMin[timerPresetIdx_]) * 60000UL;

  if (timerFinished_) {
    const bool flash = ((animMs_ / 350) % 2) == 0;
    if (flash) {
      r.fillRoundRect(8, topY + 6, w - 16, bodyH - 12, 3, Color::ON);
      r.drawTextCentered(topY + bodyH / 2 - 4, "TIME UP!", 1, Color::OFF);
    } else {
      r.drawRoundRect(8, topY + 6, w - 16, bodyH - 12, 3, Color::ON);
      r.drawTextCentered(topY + bodyH / 2 - 4, "TIME UP!", 1, Color::ON);
    }
    return;
  }

  const uint32_t secTotal = (timerRemainMs_ + 999UL) / 1000UL;
  const uint32_t min = secTotal / 60UL;
  const uint32_t sec = secTotal % 60UL;

  char tBuf[12];
  snprintf(tBuf, sizeof(tBuf), "%02lu:%02lu", static_cast<unsigned long>(min), static_cast<unsigned long>(sec));
  r.drawTextCentered(topY + 4, tBuf, 2, Color::ON);

  // Preset pills row
  char pBuf[24];
  snprintf(pBuf, sizeof(pBuf), "Preset: %um %s",
           static_cast<unsigned>(kTimerPresetsMin[timerPresetIdx_]),
           timerRunning_ ? "RUN" : "PAU");
  r.drawTextCentered(topY + 23, pBuf, 1, Color::ON);

  // Progress bar
  const int16_t barX = 6;
  const int16_t barW = w - 12;
  const int16_t barY = topY + 34;
  r.drawRect(barX, barY, barW, 7, Color::ON);
  if (totalMs > 0) {
    const int16_t fillW = static_cast<int16_t>((static_cast<uint64_t>(barW - 2) * timerRemainMs_) / totalMs);
    if (fillW > 0) {
      r.fillRect(barX + 1, barY + 1, fillW, 5, Color::ON);
    }
  }
}

void UtilityWidgetsScene::drawFocusPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, bool focusMode) const {
  r.drawRoundRect(cx - rad, cy - rad, rad * 2, rad * 2, 4, Color::ON);
  if (focusMode) {
    // Headband across forehead
    r.fillRect(cx - rad + 1, cy - rad + 3, rad * 2 - 2, 2, Color::ON);
    // Determined focused eyes
    r.drawLine(cx - 5, cy - 1, cx - 2, cy, Color::ON);
    r.drawLine(cx + 5, cy - 1, cx + 2, cy, Color::ON);
    r.fillCircle(cx - 4, cy + 1, 1, Color::ON);
    r.fillCircle(cx + 4, cy + 1, 1, Color::ON);
    // Straight determined mouth
    r.drawLine(cx - 3, cy + 5, cx + 3, cy + 5, Color::ON);
  } else {
    // Happy relaxed eyes (arcs)
    r.drawLine(cx - 5, cy, cx - 3, cy - 2, Color::ON);
    r.drawLine(cx - 3, cy - 2, cx - 1, cy, Color::ON);
    r.drawLine(cx + 1, cy, cx + 3, cy - 2, Color::ON);
    r.drawLine(cx + 3, cy - 2, cx + 5, cy, Color::ON);
    // Smile
    r.drawLine(cx - 3, cy + 4, cx, cy + 6, Color::ON);
    r.drawLine(cx, cy + 6, cx + 3, cy + 4, Color::ON);
  }
}

void UtilityWidgetsScene::drawPomodoro(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  int16_t petR = (bodyH / 2) - 8;
  if (petR > 12) petR = 12;
  if (petR < 8) petR = 8;

  const int16_t petCx = petR + 8;
  const int16_t petCy = topY + bodyH / 2 - 2;
  drawFocusPet(r, petCx, petCy, petR, !pomoIsBreak_);

  const int16_t rx = petCx + petR + 8;
  const uint32_t secTotal = (pomoRemainMs_ + 999UL) / 1000UL;
  char tBuf[12];
  snprintf(tBuf, sizeof(tBuf), "%02lu:%02lu",
           static_cast<unsigned long>(secTotal / 60UL),
           static_cast<unsigned long>(secTotal % 60UL));
  if (rx + 60 <= w) {
    r.drawText(rx, topY + 2, tBuf, 2, Color::ON);
  } else {
    r.drawText(rx, topY + 4, tBuf, 1, Color::ON);
  }

  char infoBuf[24];
  snprintf(infoBuf, sizeof(infoBuf), "%s  S:%u", pomoIsBreak_ ? "BREAK" : "FOCUS",
           static_cast<unsigned>(pomoSessions_));
  r.drawText(rx, topY + 21, infoBuf, 1, Color::ON);

  // Progress bar under info
  const int16_t barW = w - rx - 4;
  if (barW > 10) {
    const int16_t barY = topY + 32;
    r.drawRect(rx, barY, barW, 6, Color::ON);
    const uint32_t fullMs = pomoIsBreak_ ? kPomoBreakMs : kPomoFocusMs;
    const uint32_t doneMs = (fullMs >= pomoRemainMs_) ? (fullMs - pomoRemainMs_) : 0;
    const int16_t fillW = static_cast<int16_t>((static_cast<uint64_t>(barW - 2) * doneMs) / fullMs);
    if (fillW > 0) {
      r.fillRect(rx + 1, barY + 1, fillW, 4, Color::ON);
    }
  }
}

void UtilityWidgetsScene::drawStatus(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const {
  (void)bodyH;
  const int16_t w = r.width();

  BatterySnapshot bat{};
  if (ctx.power) {
    bat = ctx.power->battery();
  }

  // Row 1: Battery icon + mV + % + Tier
  const int16_t bx = 3;
  const int16_t by = topY + 2;
  r.drawRect(bx, by, 14, 7, Color::ON);
  r.fillRect(bx + 14, by + 2, 2, 3, Color::ON);
  uint8_t pct = (bat.percent > 100) ? 100 : bat.percent;
  int16_t bFill = static_cast<int16_t>((10 * pct) / 100);
  if (bFill > 0) r.fillRect(bx + 2, by + 2, bFill, 3, Color::ON);

  char line1[32];
  snprintf(line1, sizeof(line1), "%u%% %umV %s",
           static_cast<unsigned>(pct),
           static_cast<unsigned>(bat.voltageMv),
           bat.chargingSuspected ? "CHG" : powerTierStr(bat.tier));
  r.drawText(bx + 19, topY + 2, line1, 1, Color::ON);

  // Row 2: Radio mode & Wi-Fi RSSI
  RadioMode rm = ctx.net ? ctx.net->radioMode() : RadioMode::OFF;
  bool wifiOk = ctx.net && ctx.net->isWifiConnected();
  int8_t rssi = ctx.net ? ctx.net->rssiDbm() : 0;
  const char* ip = (ctx.net && ctx.net->ipAddress() && ctx.net->ipAddress()[0] != '\0')
                   ? ctx.net->ipAddress()
                   : "0.0.0.0";

  char line2[32];
  if (wifiOk) {
    snprintf(line2, sizeof(line2), "Rad:%s %ddBm", radioModeStr(rm), static_cast<int>(rssi));
  } else {
    snprintf(line2, sizeof(line2), "Rad:%s WiFi:OFF", radioModeStr(rm));
  }
  r.drawText(3, topY + 14, line2, 1, Color::ON);

  // Signal bars on right if connected
  if (wifiOk) {
    int bars = (rssi > -55) ? 4 : (rssi > -67) ? 3 : (rssi > -78) ? 2 : 1;
    for (int i = 0; i < 4; ++i) {
      int16_t bh = static_cast<int16_t>(2 + i * 2);
      int16_t sx = w - 16 + i * 3;
      int16_t sy = topY + 21 - bh;
      if (i < bars) {
        r.fillRect(sx, sy, 2, bh, Color::ON);
      } else {
        r.drawPixel(sx, topY + 20, Color::ON);
      }
    }
  }

  // Row 3: IP address
  char line3[32];
  snprintf(line3, sizeof(line3), "IP:%s", ip);
  r.drawText(3, topY + 25, line3, 1, Color::ON);

  // Row 4: Power tier summary
  char line4[28];
  snprintf(line4, sizeof(line4), "Tier:%s", powerTierStr(bat.tier));
  r.drawText(3, topY + 35, line4, 1, Color::ON);
}

void UtilityWidgetsScene::drawHabits(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  bool dayValid = false;
  int32_t today = currentLocalDay(ctx, dayValid);

  int16_t rowH = bodyH / 3;
  if (rowH > 14) rowH = 14;
  if (rowH < 10) rowH = 10;

  for (uint8_t i = 0; i < 3; ++i) {
    const int16_t y = topY + 2 + i * rowH;
    const bool sel = (i == habitCursor_);
    if (sel) {
      r.fillRect(0, y, w, rowH - 1, Color::ON);
    }
    const Color fg = sel ? Color::OFF : Color::ON;
    const bool doneToday = dayValid ? (streaks_.lastDay[i] == today) : (streaks_.offlineChecked[i] != 0);

    char rowBuf[28];
    snprintf(rowBuf, sizeof(rowBuf), "%c[%c] %-6s %ud",
             sel ? '>' : ' ',
             doneToday ? 'X' : ' ',
             kHabitNames[i],
             static_cast<unsigned>(streaks_.counts[i]));
    r.drawText(2, y + 2, rowBuf, 1, fg);
  }
}

void UtilityWidgetsScene::drawSteps(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  uint32_t maxVal = 1000;
  uint32_t sumVal = 0;
  for (int i = 0; i < 7; ++i) {
    if (steps_.days[i] > maxVal) maxVal = steps_.days[i];
    sumVal += steps_.days[i];
  }

  // Top stats line
  char statBuf[32];
  if (stepsShowSum_) {
    snprintf(statBuf, sizeof(statBuf), "Now:%lu 7d:%lu",
             static_cast<unsigned long>(steps_.days[6]),
             static_cast<unsigned long>(sumVal));
  } else {
    snprintf(statBuf, sizeof(statBuf), "Now:%lu Avg:%lu",
             static_cast<unsigned long>(steps_.days[6]),
             static_cast<unsigned long>(sumVal / 7UL));
  }
  r.drawText(2, topY + 1, statBuf, 1, Color::ON);

  // 7-day bar chart area
  const int16_t chartTop = topY + 11;
  const int16_t chartBot = topY + bodyH - 3;
  const int16_t chartH = chartBot - chartTop;
  if (chartH < 8) return;

  const int16_t marginX = 6;
  const int16_t usableW = w - marginX * 2;
  const int16_t slotW = usableW / 7;
  const int16_t barW = (slotW > 4) ? (slotW - 4) : 2;

  r.drawLine(marginX - 2, chartBot, w - marginX + 2, chartBot, Color::ON);

  for (int i = 0; i < 7; ++i) {
    int16_t bh = static_cast<int16_t>((static_cast<uint64_t>(chartH) * steps_.days[i]) / maxVal);
    if (steps_.days[i] > 0 && bh < 2) bh = 2;
    if (bh > chartH) bh = chartH;

    const int16_t bx = marginX + i * slotW + (slotW - barW) / 2;
    const int16_t by = chartBot - bh;
    if (i == 6) {
      // Today: solid filled bar
      if (bh > 0) r.fillRect(bx, by, barW, bh, Color::ON);
    } else {
      // Previous days: outlined bar with inner horizontal stripe
      if (bh > 0) r.drawRect(bx, by, barW, bh, Color::ON);
    }
  }
}

void UtilityWidgetsScene::drawTicker(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();

  // Configured symbol banner
  const uint8_t symScale = (static_cast<int16_t>(strlen(tickerSym_) * 12) <= w - 4) ? 2 : 1;
  r.drawTextCentered(topY + 2, tickerSym_, symScale, Color::ON);

  // Status subline
  const bool wifiOk = (ctx.net != nullptr) && ctx.net->isWifiConnected();
  const RadioMode rm = ctx.net ? ctx.net->radioMode() : RadioMode::OFF;
  char stBuf[28];
  snprintf(stBuf, sizeof(stBuf), "%s | %s",
           wifiOk ? "ONLINE" : "CACHED",
           tickerPaused_ ? "PAUSED" : radioModeStr(rm));
  r.drawTextCentered(topY + (symScale == 2 ? 20 : 14), stBuf, 1, Color::ON);

  // Scrolling ticker tape box along lower band
  const int16_t tapeY = topY + bodyH - 12;
  r.drawLine(0, tapeY - 1, w - 1, tapeY - 1, Color::ON);

  const char* quote = (ctx.net && ctx.net->dailyQuote() && ctx.net->dailyQuote()[0] != '\0')
                      ? ctx.net->dailyQuote()
                      : "Set symbol in Web Dashboard -> Ticker";
  const char* sep = "   *   ";
  const size_t qLen = strlen(quote);
  const size_t sLen = strlen(sep);
  const size_t totalLen = qLen + sLen;

  int16_t maxChars = (w - 4) / 6;
  if (maxChars < 4) maxChars = 4;
  if (maxChars > 31) maxChars = 31;

  char viewBuf[32];
  if (totalLen > 0) {
    const size_t start = static_cast<size_t>(tickerScrollPx_) % totalLen;
    for (int16_t i = 0; i < maxChars; ++i) {
      const size_t idx = (start + static_cast<size_t>(i)) % totalLen;
      viewBuf[i] = (idx < qLen) ? quote[idx] : sep[idx - qLen];
    }
    viewBuf[maxChars] = '\0';
  } else {
    viewBuf[0] = '\0';
  }

  r.drawText(2, tapeY + 1, viewBuf, 1, Color::ON);
}

void UtilityWidgetsScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);
  const int16_t h = r.height();
  const int16_t hdrH = 9;
  const int16_t footerH = 8;
  const int16_t topY = hdrH + 1;
  const int16_t bodyH = h - topY - footerH;

  drawHeader(r, hdrH);

  const char* hint = "L:Act R:Next L+R:Rst";
  switch (page_) {
    case Page::STOPWATCH:
      drawStopwatch(r, topY, bodyH);
      hint = "L:Go/Stp L+R:Rst R:Pg";
      break;
    case Page::TIMER:
      drawTimer(r, topY, bodyH);
      hint = "L:Run L+R:Set R:Pg";
      break;
    case Page::POMODORO:
      drawPomodoro(r, topY, bodyH);
      hint = "L:Run L+R:Rst R:Pg";
      break;
    case Page::STATUS:
      drawStatus(ctx, r, topY, bodyH);
      hint = "L+R:Sync R:Next";
      break;
    case Page::HABITS:
      drawHabits(ctx, r, topY, bodyH);
      hint = "L:Sel L+R:Done R:Pg";
      break;
    case Page::STEPS:
      drawSteps(r, topY, bodyH);
      hint = "L:Avg/Sum L+R:Clr";
      break;
    case Page::TICKER:
      drawTicker(ctx, r, topY, bodyH);
      hint = "L:Pause L+R:Sync";
      break;
    default:
      break;
  }

  r.drawTextCentered(h - footerH, hint, 1, Color::ON);
}
