#pragma once
#include <stdint.h>
#include "contracts/scene.h"

class ClockScene : public IScene {
public:
  ClockScene();

  SceneId id() const override { return SceneId::CLOCK; }
  const char* title() const override { return "Clock"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum class Face : uint8_t {
    DIGITAL_BIG = 0,
    ANALOG_FACE,
    PET_CLOCK,
    COUNT
  };

  struct DateTime {
    int16_t year;
    uint8_t month;      // 1..12
    uint8_t day;        // 1..31
    uint8_t dayOfWeek;  // 0=Sun..6=Sat
    uint8_t hour;       // 0..23
    uint8_t minute;     // 0..59
    uint8_t second;     // 0..59
  };

  struct WorldCity {
    const char* code;
    const char* label;
    int32_t utcOffsetSec;
    const char* offsetStr;
  };

  static constexpr uint8_t kWorldCityCount = 5;
  static const WorldCity kWorldCities[kWorldCityCount];

  static void epochToDateTime(int64_t localEpochSec, DateTime& out);
  static const char* dayName(uint8_t dow);
  static const char* monthName(uint8_t month);

  void drawHeader(SystemContext& ctx, IRenderer& r, const TimeSnapshot& ts, int16_t hdrH) const;
  void drawDigitalFace(IRenderer& r, const DateTime& dt, int16_t topY, int16_t bodyH) const;
  void drawAnalogFace(IRenderer& r, const DateTime& dt, int16_t topY, int16_t bodyH) const;
  void drawPetFace(SystemContext& ctx, IRenderer& r, const DateTime& dt, int16_t topY, int16_t bodyH) const;
  void drawMiniPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad,
                   PetSpecies species, PetHat hat, bool blinking, bool sleepy) const;
  void drawWorldClocks(IRenderer& r, const TimeSnapshot& ts, int16_t topY, int16_t bodyH) const;
  void drawAlarmEditor(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawAlarmRinging(IRenderer& r) const;
  void commitAlarm(SystemContext& ctx);

  Face face_;
  bool worldView_;
  uint8_t worldIdx_;
  bool alarmEditMode_;
  bool alarmRinging_;
  uint8_t alarmHour_;
  uint8_t alarmMin_;
  bool alarmEnabled_;
  uint32_t animMs_;
  uint32_t fallbackSecAccumMs_;
  int64_t fallbackUptimeSec_;
};
