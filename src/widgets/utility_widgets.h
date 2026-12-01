#pragma once
#include <stdint.h>
#include "contracts/scene.h"

class UtilityWidgetsScene : public IScene {
public:
  UtilityWidgetsScene();

  SceneId id() const override { return SceneId::UTILITY_WIDGETS; }
  const char* title() const override { return "Utilities"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum class Page : uint8_t {
    STOPWATCH = 0,
    TIMER,
    POMODORO,
    STATUS,
    HABITS,
    STEPS,
    TICKER,
    COUNT
  };

  struct StreaksBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t counts[3];
    int32_t  lastDay[3];
    uint8_t  offlineChecked[3];
    uint8_t  reserved;
  };

  struct StepsHistBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    int32_t  lastDay;
    uint32_t days[7];  // days[6] = today, days[0..5] = previous 6 days
  };

  static constexpr uint32_t kStreaksMagic = 0x5354524BUL;  // "STRK"
  static constexpr uint32_t kStepsMagic   = 0x53545037UL;  // "STP7"
  static constexpr uint8_t kTimerPresetCount = 5;
  static const uint8_t kTimerPresetsMin[kTimerPresetCount];
  static const char* kHabitNames[3];

  static const char* powerTierStr(PowerTier t);
  static const char* radioModeStr(RadioMode m);
  static int32_t currentLocalDay(SystemContext& ctx, bool& validOut);

  void loadPersistedData(SystemContext& ctx);
  void saveStreaks(SystemContext& ctx);
  void saveSteps(SystemContext& ctx);
  void syncStepsFromImu(SystemContext& ctx);

  void drawHeader(IRenderer& r, int16_t hdrH) const;
  void drawStopwatch(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawTimer(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawPomodoro(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawFocusPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad, bool focusMode) const;
  void drawStatus(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawHabits(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawSteps(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawTicker(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;

  Page page_;
  uint32_t animMs_;

  // 1. Stopwatch
  uint32_t swElapsedMs_;
  uint32_t swLapMs_;
  bool swRunning_;

  // 2. Countdown Timer
  uint8_t timerPresetIdx_;
  uint32_t timerRemainMs_;
  bool timerRunning_;
  bool timerFinished_;

  // 3. Pomodoro Focus Buddy
  bool pomoRunning_;
  bool pomoIsBreak_;
  uint32_t pomoRemainMs_;
  uint16_t pomoSessions_;

  // 5. Habit Streaks
  StreaksBlob streaks_;
  uint8_t habitCursor_;

  // 6. 7-Day Step History
  StepsHistBlob steps_;
  bool stepsShowSum_;
  bool stepsDirty_;
  uint32_t stepsSaveAccumMs_;

  // 7. Configurable Ticker
  char tickerSym_[20];
  int16_t tickerScrollPx_;
  bool tickerPaused_;
};
