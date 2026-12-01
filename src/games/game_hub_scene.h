#pragma once
#include <stdint.h>
#include "contracts/scene.h"
#include "game_registry.h"

class ActiveGameScene : public IScene {
public:
  explicit ActiveGameScene(GameRegistry* registry = nullptr);

  void setRegistry(GameRegistry* registry);
  void launchGame(uint8_t gameId, bool twoPlayer);

  SceneId id() const override { return SceneId::ACTIVE_GAME; }
  const char* title() const override;

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  enum class Phase : uint8_t {
    NO_GAME = 0,
    PLAYING,
    PAUSED,
    GAME_OVER
  };

  void startSelectedGame(SystemContext& ctx);
  void stopCurrentGame(SystemContext& ctx);
  void handleGameFinished(SystemContext& ctx);
  void exitToHub(SystemContext& ctx);

  void drawPauseModal(IRenderer& r) const;
  void drawGameOverScreen(IRenderer& r) const;
  void drawNoGameScreen(IRenderer& r) const;

  GameRegistry* registry_;
  IGame* currentGame_;

  uint8_t activeGameId_;
  bool twoPlayerMode_;
  bool hasPendingLaunch_;
  bool isEntered_;
  bool gameInitialized_;
  bool scoreSubmitted_;

  Phase phase_;
  uint8_t pauseSelection_;      // 0 = Resume, 1 = Restart, 2 = Exit to Hub
  uint8_t gameOverSelection_;   // 0 = Retry, 1 = Hub
  uint32_t gameOverElapsedMs_;
  uint32_t bestScore_;
  GameScoreResult lastResult_;
};

class GameHubScene : public IScene {
public:
  GameHubScene(GameRegistry* registry = nullptr, ActiveGameScene* activeGame = nullptr);

  void setDependencies(GameRegistry* registry, ActiveGameScene* activeGame);

  SceneId id() const override { return SceneId::GAME_HUB; }
  const char* title() const override { return "ARCADE"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  void refreshHighScores(SystemContext& ctx);
  void moveSelection(SystemContext& ctx, int8_t delta);
  void launchSelected(SystemContext& ctx, bool twoPlayer);

  GameRegistry* registry_;
  ActiveGameScene* activeGame_;

  uint8_t selectedIdx_;
  uint8_t scrollOffset_;
  uint32_t marqueeMs_;
  uint32_t highScores_[GameRegistry::GAME_COUNT];
};
