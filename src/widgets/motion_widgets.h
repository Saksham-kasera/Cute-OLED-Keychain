#pragma once
#include <stdint.h>
#include "contracts/scene.h"

class MotionWidgetsScene : public IScene {
public:
  MotionWidgetsScene();

  SceneId id() const override { return SceneId::MOTION_WIDGETS; }
  const char* title() const override { return "Motion"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum class Tool : uint8_t {
    SPIRIT_LEVEL = 0,
    SHAKE_DICE,
    COIN_FLIP,
    MAGIC_8BALL,
    STANDUP,
    MOTION_ALARM,
    COUNT
  };

  enum class AlarmState : uint8_t {
    DISARMED = 0,
    ARMING,
    ARMED,
    TRIGGERED
  };

  static constexpr uint8_t kEightBallCount = 12;
  static const char* kEightBallLine1[kEightBallCount];
  static const char* kEightBallLine2[kEightBallCount];
  static constexpr uint32_t kStandUpLimitMs = 45UL * 60UL * 1000UL;

  uint32_t nextRand();
  void stirEntropy(uint32_t val);

  void startDiceRoll(SystemContext& ctx);
  void startCoinFlip(SystemContext& ctx);
  void startEightBall(SystemContext& ctx);

  void drawHeader(IRenderer& r, int16_t hdrH) const;
  void drawSpiritLevel(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawDieFace(IRenderer& r, int16_t x, int16_t y, int16_t sz, uint8_t pips) const;
  void drawShakeDice(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawCoinFlip(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawMagic8Ball(IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawStandUp(SystemContext& ctx, IRenderer& r, int16_t topY, int16_t bodyH) const;
  void drawMotionAlarm(IRenderer& r, int16_t topY, int16_t bodyH) const;

  Tool tool_;
  uint32_t animMs_;
  uint32_t rngState_;

  // 1. Spirit Level
  float tareRollDeg_;
  float tarePitchDeg_;

  // 2. Shake Dice
  bool twoDiceMode_;
  uint8_t die1_;
  uint8_t die2_;
  uint32_t diceAnimMs_;

  // 3. Coin Flip
  bool coinIsHeads_;
  bool coinHasFlipped_;
  uint32_t coinAnimMs_;
  uint16_t headsCount_;
  uint16_t tailsCount_;

  // 4. Magic 8-Ball
  int8_t eightBallIdx_;  // -1 = idle
  uint32_t eightBallAnimMs_;

  // 5. Stand-Up Reminder
  bool standUpEnabled_;
  uint32_t stillAccumMs_;
  uint32_t movingAccumMs_;
  bool standUpAlert_;

  // 6. Motion Alarm (Desk Guard)
  AlarmState alarmState_;
  uint32_t alarmArmMs_;
  float armBaseAx_;
  float armBaseAy_;
  float armBaseAz_;
  uint32_t alarmBeepAccumMs_;
};
