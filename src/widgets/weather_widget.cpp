#include "weather_widget.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr float kTwoPi = 6.28318530f;

void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) {
    ctx.audio->play(fx);
  }
}

void formatMinutesHHMM(uint16_t mins, char* out, size_t len) {
  uint16_t clamped = mins % 1440;
  snprintf(out, len, "%02u:%02u", static_cast<unsigned>(clamped / 60), static_cast<unsigned>(clamped % 60));
}
}  // namespace

WeatherScene::WeatherScene()
  : page_(Page::CURRENT_FORECAST),
    cachedSnap_{},
    hasCached_(false),
    syncRequested_(false),
    animMs_(0),
    syncBannerMs_(0),
    quoteScrollLine_(0) {
  cachedSnap_.valid = false;
}

void WeatherScene::onEnter(SystemContext& ctx) {
  quoteScrollLine_ = 0;
  if (ctx.net) {
    WeatherSnapshot live = ctx.net->weather();
    if (live.valid) {
      cachedSnap_ = live;
      hasCached_ = true;
    }
  }
}

void WeatherScene::onExit(SystemContext& ctx) {
  (void)ctx;
  syncRequested_ = false;
  syncBannerMs_ = 0;
}

void WeatherScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;
  switch (g) {
    case InputGesture::LONG_PRESS_L:
      playFx(ctx, SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      break;

    case InputGesture::SWIPE_R_TO_L:
      playFx(ctx, SoundEffect::UI_BACK);
      if (ctx.scenes) ctx.scenes->switchTo(SceneId::PET_HOME);
      break;

    case InputGesture::TAP_R: {
      uint8_t next = (static_cast<uint8_t>(page_) + 1) % static_cast<uint8_t>(Page::COUNT);
      page_ = static_cast<Page>(next);
      quoteScrollLine_ = 0;
      playFx(ctx, SoundEffect::UI_CLICK);
      break;
    }

    case InputGesture::TAP_L: {
      if (page_ == Page::DAILY_QUOTE) {
        quoteScrollLine_ = static_cast<uint8_t>((quoteScrollLine_ + 1) % 6);
        playFx(ctx, SoundEffect::UI_CLICK);
      } else {
        uint8_t prev = (static_cast<uint8_t>(page_) + static_cast<uint8_t>(Page::COUNT) - 1) %
                       static_cast<uint8_t>(Page::COUNT);
        page_ = static_cast<Page>(prev);
        playFx(ctx, SoundEffect::UI_CLICK);
      }
      break;
    }

    case InputGesture::DOUBLE_TAP_R:
      if (ctx.net) {
        bool ok = ctx.net->requestBurstSync(true, false, true);
        syncRequested_ = ok;
        syncBannerMs_ = ok ? 4000 : 1500;
        playFx(ctx, ok ? SoundEffect::UI_CONFIRM : SoundEffect::UI_BACK);
        if (ctx.scenes) {
          ctx.scenes->showToast(ok ? "Syncing weather..." : "Offline / Busy", 1600);
        }
      } else if (ctx.scenes) {
        ctx.scenes->showToast("Net unavailable", 1400);
      }
      break;

    default:
      break;
  }
}

void WeatherScene::update(SystemContext& ctx, uint32_t dtMs) {
  animMs_ += dtMs;
  if (syncBannerMs_ > 0) {
    syncBannerMs_ = (dtMs >= syncBannerMs_) ? 0 : (syncBannerMs_ - dtMs);
  }
  if (ctx.net) {
    WeatherSnapshot live = ctx.net->weather();
    if (live.valid) {
      cachedSnap_ = live;
      hasCached_ = true;
      if (syncRequested_ && ctx.net->radioMode() == RadioMode::OFF) {
        syncRequested_ = false;
      }
    }
  }
}

const char* WeatherScene::wmoShortDesc(uint8_t code) {
  if (code == 0) return "Clear";
  if (code == 1) return "Mainly Clr";
  if (code == 2) return "Pt Cloudy";
  if (code == 3) return "Overcast";
  if (code == 45 || code == 48) return "Foggy";
  if (code >= 51 && code <= 57) return "Drizzle";
  if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "Rain";
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "Snow";
  if (code >= 95) return "Storm";
  return "Cloudy";
}

const char* WeatherScene::aqiRating(uint16_t aqi) {
  if (aqi <= 50) return "Good";
  if (aqi <= 100) return "Mod";
  if (aqi <= 150) return "USG";
  if (aqi <= 200) return "Unhlth";
  if (aqi <= 300) return "V.Unh";
  return "Hazard";
}

const char* WeatherScene::moonPhaseLabel(uint8_t pct) {
  if (pct < 6 || pct >= 94) return "New";
  if (pct < 20) return "WaxC";
  if (pct < 31) return "1stQ";
  if (pct < 45) return "WaxG";
  if (pct < 56) return "Full";
  if (pct < 70) return "WanG";
  if (pct < 81) return "3rdQ";
  return "WanC";
}

void WeatherScene::drawCloud(IRenderer& r, int16_t cx, int16_t cy, int16_t s) const {
  int16_t rMain = s / 2;
  if (rMain < 3) rMain = 3;
  int16_t rSide = (rMain * 3) / 4;
  if (rSide < 2) rSide = 2;

  r.fillCircle(cx - rMain / 2, cy, rSide, Color::ON);
  r.fillCircle(cx + rMain / 2 + 1, cy + 1, rSide - 1, Color::ON);
  r.fillCircle(cx, cy - rSide / 2, rMain - 1, Color::ON);
  r.fillRect(cx - rMain / 2 - rSide + 1, cy, (rMain + rSide) + 2, rSide, Color::ON);
}

void WeatherScene::drawWeatherIcon(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, uint8_t wmoCode) const {
  const float spin = static_cast<float>(animMs_ % 6000) / 6000.0f * kTwoPi;

  if (wmoCode == 0) {
    // Clear Sun with rotating rays
    const int16_t sunR = rad / 2;
    r.fillCircle(cx, cy, sunR, Color::ON);
    for (int i = 0; i < 8; ++i) {
      const float a = spin + (static_cast<float>(i) / 8.0f) * kTwoPi;
      r.drawLine(cx + static_cast<int16_t>(cosf(a) * (sunR + 2)),
                 cy + static_cast<int16_t>(sinf(a) * (sunR + 2)),
                 cx + static_cast<int16_t>(cosf(a) * (rad)),
                 cy + static_cast<int16_t>(sinf(a) * (rad)),
                 Color::ON);
    }
    return;
  }

  if (wmoCode == 1 || wmoCode == 2) {
    // Sun behind cloud
    const int16_t sx = cx - rad / 3;
    const int16_t sy = cy - rad / 3;
    const int16_t sr = rad / 3;
    r.drawCircle(sx, sy, sr, Color::ON);
    for (int i = 0; i < 6; ++i) {
      const float a = (static_cast<float>(i) / 6.0f) * kTwoPi;
      r.drawLine(sx + static_cast<int16_t>(cosf(a) * (sr + 1)),
                 sy + static_cast<int16_t>(sinf(a) * (sr + 1)),
                 sx + static_cast<int16_t>(cosf(a) * (sr + 3)),
                 sy + static_cast<int16_t>(sinf(a) * (sr + 3)),
                 Color::ON);
    }
    drawCloud(r, cx + 2, cy + 3, rad);
    return;
  }

  if (wmoCode == 45 || wmoCode == 48) {
    // Fog
    drawCloud(r, cx, cy - 3, rad);
    const int16_t shift = static_cast<int16_t>((animMs_ / 500) % 3);
    r.drawLine(cx - rad + 2 + shift, cy + 6, cx + rad - 4 + shift, cy + 6, Color::ON);
    r.drawLine(cx - rad + 4 - shift, cy + 9, cx + rad - 2 - shift, cy + 9, Color::ON);
    return;
  }

  if ((wmoCode >= 51 && wmoCode <= 67) || (wmoCode >= 80 && wmoCode <= 82)) {
    // Rain / Drizzle
    drawCloud(r, cx, cy - 4, rad);
    const int16_t fall = static_cast<int16_t>((animMs_ / 180) % 5);
    for (int i = -1; i <= 1; ++i) {
      const int16_t rx = cx + i * 5;
      const int16_t ry = cy + 3 + ((fall + (i + 1) * 2) % 5);
      r.drawLine(rx, ry, rx - 1, ry + 3, Color::ON);
    }
    return;
  }

  if ((wmoCode >= 71 && wmoCode <= 77) || wmoCode == 85 || wmoCode == 86) {
    // Snow
    drawCloud(r, cx, cy - 4, rad);
    const int16_t fall = static_cast<int16_t>((animMs_ / 280) % 6);
    for (int i = -1; i <= 1; ++i) {
      const int16_t fx = cx + i * 6 + ((fall % 2 == 0) ? 0 : 1);
      const int16_t fy = cy + 4 + ((fall + (i + 1) * 2) % 6);
      r.drawPixel(fx, fy, Color::ON);
      r.drawPixel(fx - 1, fy, Color::ON);
      r.drawPixel(fx + 1, fy, Color::ON);
      r.drawPixel(fx, fy - 1, Color::ON);
      r.drawPixel(fx, fy + 1, Color::ON);
    }
    return;
  }

  if (wmoCode >= 95) {
    // Thunderstorm
    drawCloud(r, cx, cy - 5, rad);
    if ((animMs_ / 250) % 3 != 0) {
      r.drawLine(cx + 1, cy + 1, cx - 3, cy + 6, Color::ON);
      r.drawLine(cx - 3, cy + 6, cx + 1, cy + 6, Color::ON);
      r.drawLine(cx + 1, cy + 6, cx - 2, cy + 11, Color::ON);
    }
    return;
  }

  // Default overcast cloud
  drawCloud(r, cx, cy, rad);
}

void WeatherScene::drawMoonDisc(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, uint8_t phasePct) const {
  const uint8_t pct = (phasePct > 100) ? (phasePct % 101) : phasePct;
  const float phi = (static_cast<float>(pct) / 100.0f) * kTwoPi;
  const float term = cosf(phi);  // +1 at new, 0 at quarter, -1 at full
  const bool waxing = (pct <= 50);

  for (int16_t dy = -rad; dy <= rad; ++dy) {
    const float rem = static_cast<float>(rad * rad - dy * dy);
    if (rem < 0.0f) continue;
    const float halfW = sqrtf(rem);
    if (halfW < 0.5f) continue;
    const int16_t lim = static_cast<int16_t>(halfW);
    for (int16_t dx = -lim; dx <= lim; ++dx) {
      const float nx = static_cast<float>(dx) / halfW;
      const bool lit = waxing ? (nx >= term) : (nx <= -term);
      if (lit) {
        r.drawPixel(cx + dx, cy + dy, Color::ON);
      }
    }
  }
  r.drawCircle(cx, cy, rad, Color::ON);
}

void WeatherScene::drawHeader(SystemContext& ctx, IRenderer& r, int16_t hdrH, bool usingCache) const {
  const int16_t w = r.width();
  const char* pageTitles[3] = {"WEATHER", "AQI/SKY", "QUOTE"};
  r.drawText(2, 1, pageTitles[static_cast<uint8_t>(page_)], 1, Color::ON);

  // Sync / Offline badge + page indicator
  char rightBuf[16];
  const bool wifiBurst = (ctx.net != nullptr) && (ctx.net->radioMode() == RadioMode::WIFI_BURST);
  if (wifiBurst || syncBannerMs_ > 0) {
    snprintf(rightBuf, sizeof(rightBuf), "SYNC %u/3", static_cast<unsigned>(page_) + 1);
  } else if (usingCache) {
    snprintf(rightBuf, sizeof(rightBuf), "CACH %u/3", static_cast<unsigned>(page_) + 1);
  } else {
    snprintf(rightBuf, sizeof(rightBuf), "%u/3", static_cast<unsigned>(page_) + 1);
  }
  const int16_t rw = static_cast<int16_t>(strlen(rightBuf) * 6);
  r.drawText(w - rw - 2, 1, rightBuf, 1, Color::ON);
  r.drawLine(0, hdrH, w - 1, hdrH, Color::ON);
}

void WeatherScene::drawPageCurrent(IRenderer& r, const WeatherSnapshot& snap,
                                   int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  if (!snap.valid) {
    r.drawTextCentered(topY + bodyH / 2 - 12, "NO WEATHER DATA", 1, Color::ON);
    r.drawTextCentered(topY + bodyH / 2, "Offline / Cached empty", 1, Color::ON);
    r.drawTextCentered(topY + bodyH / 2 + 11, "2x Tap R to Sync", 1, Color::ON);
    return;
  }

  int16_t iconRad = (bodyH / 2) - 6;
  if (iconRad > 15) iconRad = 15;
  if (iconRad < 9) iconRad = 9;
  const int16_t iconCx = iconRad + 8;
  const int16_t iconCy = topY + bodyH / 2 - 2;
  drawWeatherIcon(r, iconCx, iconCy, iconRad, snap.weatherCode);

  const int16_t rx = iconCx + iconRad + 8;
  char tempBuf[16];
  const int tempInt = static_cast<int>(roundf(snap.tempC));
  snprintf(tempBuf, sizeof(tempBuf), "%dC", tempInt);
  r.drawText(rx, topY + 2, tempBuf, 2, Color::ON);

  // Condition description next to or below temperature
  const char* desc = wmoShortDesc(snap.weatherCode);
  r.drawText(rx, topY + 20, desc, 1, Color::ON);

  char feelsBuf[24];
  snprintf(feelsBuf, sizeof(feelsBuf), "Feel:%dC", static_cast<int>(roundf(snap.feelsLikeC)));
  r.drawText(rx, topY + 29, feelsBuf, 1, Color::ON);

  char hiloBuf[24];
  snprintf(hiloBuf, sizeof(hiloBuf), "H:%d L:%d", static_cast<int>(snap.hiTempC), static_cast<int>(snap.loTempC));
  const int16_t hlW = static_cast<int16_t>(strlen(hiloBuf) * 6);
  const int16_t hlX = (rx + hlW <= w - 2) ? rx : (w - hlW - 2);
  r.drawText(hlX, topY + 37, hiloBuf, 1, Color::ON);
}

void WeatherScene::drawPageAqiSunMoon(IRenderer& r, const WeatherSnapshot& snap,
                                      int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  if (!snap.valid) {
    r.drawTextCentered(topY + bodyH / 2 - 8, "AQI / SKY OFFLINE", 1, Color::ON);
    r.drawTextCentered(topY + bodyH / 2 + 4, "2x Tap R to Sync", 1, Color::ON);
    return;
  }

  // Top section: AQI label + rating + bar (0..300)
  char aqiBuf[28];
  snprintf(aqiBuf, sizeof(aqiBuf), "AQI:%u %s", static_cast<unsigned>(snap.aqiUs), aqiRating(snap.aqiUs));
  r.drawText(3, topY + 1, aqiBuf, 1, Color::ON);

  const int16_t barX = 3;
  const int16_t barY = topY + 10;
  const int16_t barW = w - 6;
  const int16_t barH = 6;
  r.drawRect(barX, barY, barW, barH, Color::ON);

  uint16_t clampedAqi = (snap.aqiUs > 300) ? 300 : snap.aqiUs;
  int16_t fillW = static_cast<int16_t>((static_cast<uint32_t>(barW - 2) * clampedAqi) / 300UL);
  if (fillW > 0) {
    r.fillRect(barX + 1, barY + 1, fillW, barH - 2, Color::ON);
  }

  // Bottom section: Left = Sunrise/Sunset, Right = Procedural Moon Disc
  const int16_t botY = topY + 19;
  const int16_t botH = bodyH - 19;
  char srStr[8], ssStr[8], lineBuf[20];
  formatMinutesHHMM(snap.sunriseMin, srStr, sizeof(srStr));
  formatMinutesHHMM(snap.sunsetMin, ssStr, sizeof(ssStr));

  // Tiny up-arrow + sunrise
  r.drawTriangle(5, botY + 5, 3, botY + 8, 7, botY + 8, Color::ON);
  snprintf(lineBuf, sizeof(lineBuf), "SR %s", srStr);
  r.drawText(10, botY + 2, lineBuf, 1, Color::ON);

  // Tiny down-arrow + sunset
  r.drawTriangle(5, botY + 18, 3, botY + 15, 7, botY + 15, Color::ON);
  snprintf(lineBuf, sizeof(lineBuf), "SS %s", ssStr);
  r.drawText(10, botY + 13, lineBuf, 1, Color::ON);

  // Moon phase disc on right side
  int16_t moonR = (botH / 2) - 2;
  if (moonR > 10) moonR = 10;
  if (moonR < 6) moonR = 6;
  const int16_t moonCx = w - moonR - 28;
  const int16_t moonCy = botY + botH / 2;
  drawMoonDisc(r, moonCx, moonCy, moonR, snap.moonPhasePct);

  const int16_t lblX = moonCx + moonR + 3;
  r.drawText(lblX, botY + 3, moonPhaseLabel(snap.moonPhasePct), 1, Color::ON);
  char pctBuf[8];
  snprintf(pctBuf, sizeof(pctBuf), "%u%%", static_cast<unsigned>(snap.moonPhasePct));
  r.drawText(lblX, botY + 13, pctBuf, 1, Color::ON);
}

void WeatherScene::drawPageQuote(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  const char* rawQuote = (ctx.net != nullptr) ? ctx.net->dailyQuote() : nullptr;
  if (!rawQuote || rawQuote[0] == '\0') {
    rawQuote = "Small steps every day build big adventures. (Offline)";
  }

  const int16_t margin = 3;
  int16_t charsPerLine = (w - margin * 2) / 6;
  if (charsPerLine < 8) charsPerLine = 8;
  if (charsPerLine > 31) charsPerLine = 31;

  const int16_t lineH = 9;
  int16_t maxVisibleLines = bodyH / lineH;
  if (maxVisibleLines < 1) maxVisibleLines = 1;

  // Word-wrap into up to 10 fixed lines without heap allocation
  char lines[10][32];
  uint8_t totalLines = 0;
  const char* p = rawQuote;

  while (*p != '\0' && totalLines < 10) {
    while (*p == ' ') ++p;
    if (*p == '\0') break;

    int16_t take = 0;
    int16_t lastSpace = -1;
    while (p[take] != '\0' && p[take] != '\n' && take < charsPerLine) {
      if (p[take] == ' ') lastSpace = take;
      ++take;
    }

    if (p[take] != '\0' && p[take] != '\n' && p[take] != ' ' && lastSpace > 0) {
      take = lastSpace;
    }
    if (take == 0) {
      take = 1;
    }

    memcpy(lines[totalLines], p, static_cast<size_t>(take));
    lines[totalLines][take] = '\0';
    ++totalLines;

    p += take;
    if (*p == '\n' || *p == ' ') ++p;
  }

  uint8_t startLine = 0;
  if (totalLines > maxVisibleLines) {
    startLine = static_cast<uint8_t>(quoteScrollLine_ % (totalLines - maxVisibleLines + 1));
  }

  for (int16_t i = 0; i < maxVisibleLines; ++i) {
    const uint8_t idx = static_cast<uint8_t>(startLine + i);
    if (idx >= totalLines) break;
    r.drawText(margin, topY + 2 + i * lineH, lines[idx], 1, Color::ON);
  }
}

void WeatherScene::draw(SystemContext& ctx, IRenderer& r) {
  r.clear(Color::OFF);
  const int16_t h = r.height();

  WeatherSnapshot activeSnap{};
  activeSnap.valid = false;
  bool usingCache = false;

  if (ctx.net) {
    WeatherSnapshot live = ctx.net->weather();
    if (live.valid) {
      activeSnap = live;
    } else if (hasCached_) {
      activeSnap = cachedSnap_;
      usingCache = true;
    }
  } else if (hasCached_) {
    activeSnap = cachedSnap_;
    usingCache = true;
  }

  const int16_t hdrH = 9;
  const int16_t footerH = 8;
  const int16_t topY = hdrH + 1;
  const int16_t bodyH = h - topY - footerH;

  drawHeader(ctx, r, hdrH, usingCache);

  switch (page_) {
    case Page::CURRENT_FORECAST:
      drawPageCurrent(r, activeSnap, topY, bodyH);
      break;
    case Page::AQI_SUN_MOON:
      drawPageAqiSunMoon(r, activeSnap, topY, bodyH);
      break;
    case Page::DAILY_QUOTE:
      drawPageQuote(ctx, r, topY, bodyH);
      break;
    default:
      break;
  }

  if (page_ == Page::DAILY_QUOTE) {
    r.drawTextCentered(h - footerH, "L:Scr R:Pg 2R:Sync", 1, Color::ON);
  } else {
    r.drawTextCentered(h - footerH, "R:Page 2R:Sync", 1, Color::ON);
  }
}
