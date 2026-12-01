#pragma once
#include <stdint.h>
#include "contracts/scene.h"

class WeatherScene : public IScene {
public:
  WeatherScene();

  SceneId id() const override { return SceneId::WEATHER; }
  const char* title() const override { return "Weather"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum class Page : uint8_t {
    CURRENT_FORECAST = 0,
    AQI_SUN_MOON,
    DAILY_QUOTE,
    COUNT
  };

  static const char* wmoShortDesc(uint8_t code);
  static const char* aqiRating(uint16_t aqi);
  static const char* moonPhaseLabel(uint8_t pct);

  void drawHeader(SystemContext& ctx, IRenderer& r, int16_t hdrH, bool usingCache) const;
  void drawWeatherIcon(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, uint8_t wmoCode) const;
  void drawCloud(IRenderer& r, int16_t cx, int16_t cy, int16_t s) const;
  void drawMoonDisc(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, uint8_t phasePct) const;

  void drawPageCurrent(IRenderer& r, const WeatherSnapshot& snap, int16_t topY, int16_t bodyH) const;
  void drawPageAqiSunMoon(IRenderer& r, const WeatherSnapshot& snap, int16_t topY, int16_t bodyH) const;
  void drawPageQuote(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;

  Page page_;
  WeatherSnapshot cachedSnap_;
  bool hasCached_;
  bool syncRequested_;
  uint32_t animMs_;
  uint32_t syncBannerMs_;
  uint8_t quoteScrollLine_;
};
