#include "game_hub_scene.h"
#include <stdio.h>
#include <string.h>
#include "contracts/input_events.h"
#include "contracts/social_ble_api.h"
#include "contracts/types.h"

namespace {

constexpr int16_t kCharW = 6;
constexpr int16_t kCharH = 8;
constexpr uint32_t kMarqueeHoldMs = 1100U;
constexpr uint32_t kMarqueeStepMs = 240U;
constexpr uint32_t kGameOverInputGuardMs = 500U;
constexpr uint32_t kNewHighBlinkMs = 400U;
constexpr uint8_t kPauseMenuCount = 3;

void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio != nullptr) {
    ctx.audio->play(fx);
  }
}

void showToastSafe(SystemContext& ctx, const char* msg, uint16_t durationMs = 1400U) {
  if (ctx.scenes != nullptr && msg != nullptr) {
    ctx.scenes->showToast(msg, durationMs);
  }
}

void formatCompactScore(uint32_t score, char* outBuf, size_t outLen) {
  if (outBuf == nullptr || outLen == 0) {
    return;
  }
  if (score >= 1000000UL) {
    snprintf(outBuf, outLen, "%luM", static_cast<unsigned long>(score / 1000000UL));
  } else if (score >= 100000UL) {
    snprintf(outBuf, outLen, "%luk", static_cast<unsigned long>(score / 1000UL));
  } else {
    snprintf(outBuf, outLen, "HI:%lu", static_cast<unsigned long>(score));
  }
}

void drawClippedText(IRenderer& r, int16_t x, int16_t y, const char* text,
                     int16_t maxPxW, Color c) {
  if (text == nullptr || maxPxW < kCharW) {
    return;
  }
  int16_t maxChars = static_cast<int16_t>(maxPxW / kCharW);
  if (maxChars <= 0) {
    return;
  }
  char slice[40];
  if (maxChars >= static_cast<int16_t>(sizeof(slice))) {
    maxChars = static_cast<int16_t>(sizeof(slice) - 1);
  }
  const size_t len = strlen(text);
  size_t copyLen = static_cast<size_t>(maxChars);
  if (copyLen > len) {
    copyLen = len;
  }
  memcpy(slice, text, copyLen);
  slice[copyLen] = '\0';
  r.drawText(x, y, slice, 1, c);
}

void drawMarqueeText(IRenderer& r, int16_t x, int16_t y, const char* text,
                     int16_t maxPxW, uint32_t elapsedMs, Color c) {
  if (text == nullptr || maxPxW < kCharW) {
    return;
  }
  int16_t maxChars = static_cast<int16_t>(maxPxW / kCharW);
  if (maxChars <= 0) {
    return;
  }
  char slice[40];
  if (maxChars >= static_cast<int16_t>(sizeof(slice))) {
    maxChars = static_cast<int16_t>(sizeof(slice) - 1);
  }
  const size_t len = strlen(text);
  if (len <= static_cast<size_t>(maxChars)) {
    r.drawText(x, y, text, 1, c);
    return;
  }

  const uint32_t maxOffset = static_cast<uint32_t>(len - static_cast<size_t>(maxChars));
  const uint32_t scrollDurationMs = maxOffset * kMarqueeStepMs;
  const uint32_t cycleMs = kMarqueeHoldMs + scrollDurationMs + kMarqueeHoldMs;
  const uint32_t t = (cycleMs > 0U) ? (elapsedMs % cycleMs) : 0U;

  uint32_t offset = 0U;
  if (t <= kMarqueeHoldMs) {
    offset = 0U;
  } else if (t < (kMarqueeHoldMs + scrollDurationMs)) {
    offset = (t - kMarqueeHoldMs) / kMarqueeStepMs;
    if (offset > maxOffset) {
      offset = maxOffset;
    }
  } else {
    offset = maxOffset;
  }

  memcpy(slice, text + offset, static_cast<size_t>(maxChars));
  slice[maxChars] = '\0';
  r.drawText(x, y, slice, 1, c);
}

int16_t drawBadge(IRenderer& r, int16_t x, int16_t y, const char* label,
                  bool filled, int16_t maxRightX) {
  if (label == nullptr) {
    return x;
  }
  const int16_t len = static_cast<int16_t>(strlen(label));
  const int16_t badgeW = static_cast<int16_t>(len * kCharW + 4);
  const int16_t badgeH = 9;
  if (x + badgeW > maxRightX) {
    return x;
  }
  if (filled) {
    r.fillRoundRect(x, y, badgeW, badgeH, 2, Color::ON);
    r.drawText(static_cast<int16_t>(x + 2), static_cast<int16_t>(y + 1), label, 1, Color::OFF);
  } else {
    r.drawRoundRect(x, y, badgeW, badgeH, 2, Color::ON);
    r.drawText(static_cast<int16_t>(x + 2), static_cast<int16_t>(y + 1), label, 1, Color::ON);
  }
  return static_cast<int16_t>(x + badgeW + 2);
}

} // namespace

// ============================================================================
// ActiveGameScene
// ============================================================================

ActiveGameScene::ActiveGameScene(GameRegistry* registry)
    : registry_(registry),
      currentGame_(nullptr),
      activeGameId_(0),
      twoPlayerMode_(false),
      hasPendingLaunch_(false),
      isEntered_(false),
      gameInitialized_(false),
      scoreSubmitted_(false),
      phase_(Phase::NO_GAME),
      pauseSelection_(0),
      gameOverSelection_(0),
      gameOverElapsedMs_(0),
      bestScore_(0),
      lastResult_{0, 0, false} {}

void ActiveGameScene::setRegistry(GameRegistry* registry) {
  registry_ = registry;
}

void ActiveGameScene::launchGame(uint8_t gameId, bool twoPlayer) {
  activeGameId_ = gameId;
  twoPlayerMode_ = twoPlayer;
  hasPendingLaunch_ = true;
}

const char* ActiveGameScene::title() const {
  if (currentGame_ != nullptr && currentGame_->name() != nullptr) {
    return currentGame_->name();
  }
  return "GAME";
}

void ActiveGameScene::onEnter(SystemContext& ctx) {
  isEntered_ = true;
  hasPendingLaunch_ = false;
  startSelectedGame(ctx);
}

void ActiveGameScene::onExit(SystemContext& ctx) {
  stopCurrentGame(ctx);
  if (twoPlayerMode_) {
    if (ctx.espnow != nullptr && ctx.espnow->isRunning()) {
      ctx.espnow->stop();
    }
    twoPlayerMode_ = false;
  }
  isEntered_ = false;
  phase_ = Phase::NO_GAME;
}

void ActiveGameScene::startSelectedGame(SystemContext& ctx) {
  stopCurrentGame(ctx);

  currentGame_ = (registry_ != nullptr) ? registry_->findById(activeGameId_) : nullptr;
  if (currentGame_ == nullptr) {
    phase_ = Phase::NO_GAME;
    return;
  }

  scoreSubmitted_ = false;
  lastResult_ = {0, 0, false};
  pauseSelection_ = 0;
  gameOverSelection_ = 0;
  gameOverElapsedMs_ = 0;
  bestScore_ = GameRegistry::getHighScore(ctx.storage, currentGame_->gameId());

  currentGame_->init(ctx, twoPlayerMode_);
  gameInitialized_ = true;
  phase_ = Phase::PLAYING;
}

void ActiveGameScene::stopCurrentGame(SystemContext& ctx) {
  if (currentGame_ != nullptr && gameInitialized_) {
    currentGame_->exit(ctx);
  }
  gameInitialized_ = false;
}

void ActiveGameScene::handleGameFinished(SystemContext& ctx) {
  if (currentGame_ == nullptr) {
    phase_ = Phase::NO_GAME;
    return;
  }

  if (!scoreSubmitted_) {
    lastResult_ = currentGame_->result();
    const uint8_t gid = currentGame_->gameId();
    const bool isNewHigh = GameRegistry::submitScore(ctx, gid, lastResult_);
    lastResult_.isNewHighScore = isNewHigh;
    scoreSubmitted_ = true;

    bestScore_ = GameRegistry::getHighScore(ctx.storage, gid);
    if (bestScore_ < lastResult_.score) {
      bestScore_ = lastResult_.score;
    }

    playFx(ctx, isNewHigh ? SoundEffect::GAME_WIN : SoundEffect::GAME_OVER);
  }

  gameOverSelection_ = 0;
  gameOverElapsedMs_ = 0;
  phase_ = Phase::GAME_OVER;
}

void ActiveGameScene::exitToHub(SystemContext& ctx) {
  stopCurrentGame(ctx);
  if (twoPlayerMode_) {
    if (ctx.espnow != nullptr && ctx.espnow->isRunning()) {
      ctx.espnow->stop();
    }
    twoPlayerMode_ = false;
  }
  if (ctx.scenes != nullptr) {
    ctx.scenes->switchTo(SceneId::GAME_HUB);
  }
}

void ActiveGameScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (phase_ == Phase::PLAYING) {
    if (ev.type == EventType::INPUT_GESTURE &&
        ev.data.input.gesture == InputGesture::LONG_PRESS_L) {
      pauseSelection_ = 0;
      phase_ = Phase::PAUSED;
      playFx(ctx, SoundEffect::UI_CLICK);
      return;
    }
    if (currentGame_ != nullptr && gameInitialized_) {
      currentGame_->onEvent(ctx, ev);
      if (currentGame_->isFinished()) {
        handleGameFinished(ctx);
      }
    }
    return;
  }

  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  if (phase_ == Phase::PAUSED) {
    switch (g) {
      case InputGesture::TAP_L:
        pauseSelection_ = (pauseSelection_ == 0)
                              ? static_cast<uint8_t>(kPauseMenuCount - 1)
                              : static_cast<uint8_t>(pauseSelection_ - 1);
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::TAP_R:
        pauseSelection_ = static_cast<uint8_t>((pauseSelection_ + 1) % kPauseMenuCount);
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::CHORD_BOTH:
      case InputGesture::DOUBLE_TAP_R:
        if (pauseSelection_ == 0) {
          phase_ = Phase::PLAYING;
          playFx(ctx, SoundEffect::UI_CONFIRM);
        } else if (pauseSelection_ == 1) {
          playFx(ctx, SoundEffect::UI_CONFIRM);
          startSelectedGame(ctx);
        } else {
          playFx(ctx, SoundEffect::UI_BACK);
          exitToHub(ctx);
        }
        break;
      case InputGesture::LONG_PRESS_L:
      case InputGesture::DOUBLE_TAP_L:
        phase_ = Phase::PLAYING;
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      default:
        break;
    }
    return;
  }

  if (phase_ == Phase::GAME_OVER) {
    if (gameOverElapsedMs_ < kGameOverInputGuardMs) {
      return;
    }
    switch (g) {
      case InputGesture::TAP_L:
      case InputGesture::TAP_R:
      case InputGesture::SWIPE_L_TO_R:
      case InputGesture::SWIPE_R_TO_L:
        gameOverSelection_ = (gameOverSelection_ == 0) ? 1 : 0;
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::CHORD_BOTH:
      case InputGesture::DOUBLE_TAP_R:
        if (gameOverSelection_ == 0) {
          playFx(ctx, SoundEffect::UI_CONFIRM);
          startSelectedGame(ctx);
        } else {
          playFx(ctx, SoundEffect::UI_BACK);
          exitToHub(ctx);
        }
        break;
      case InputGesture::LONG_PRESS_L:
        playFx(ctx, SoundEffect::UI_BACK);
        exitToHub(ctx);
        break;
      default:
        break;
    }
    return;
  }

  // Phase::NO_GAME
  if (g == InputGesture::LONG_PRESS_L || g == InputGesture::CHORD_BOTH ||
      g == InputGesture::DOUBLE_TAP_R) {
    playFx(ctx, SoundEffect::UI_BACK);
    exitToHub(ctx);
  }
}

void ActiveGameScene::update(SystemContext& ctx, uint32_t dtMs) {
  if (hasPendingLaunch_ && isEntered_) {
    hasPendingLaunch_ = false;
    startSelectedGame(ctx);
    return;
  }

  if (phase_ == Phase::PLAYING) {
    if (currentGame_ != nullptr && gameInitialized_) {
      currentGame_->update(ctx, dtMs);
      if (currentGame_->isFinished()) {
        handleGameFinished(ctx);
      }
    }
  } else if (phase_ == Phase::GAME_OVER) {
    gameOverElapsedMs_ += dtMs;
  }
}

void ActiveGameScene::draw(SystemContext& ctx, IRenderer& r) {
  if (phase_ == Phase::PLAYING) {
    if (currentGame_ != nullptr && gameInitialized_) {
      currentGame_->draw(ctx, r);
    } else {
      drawNoGameScreen(r);
    }
    return;
  }

  if (phase_ == Phase::PAUSED) {
    if (currentGame_ != nullptr && gameInitialized_) {
      currentGame_->draw(ctx, r);
    } else {
      r.clear(Color::OFF);
    }
    drawPauseModal(r);
    return;
  }

  if (phase_ == Phase::GAME_OVER) {
    drawGameOverScreen(r);
    return;
  }

  drawNoGameScreen(r);
}

void ActiveGameScene::drawPauseModal(IRenderer& r) const {
  const int16_t w = r.width();
  const int16_t h = r.height();

  int16_t modalW = static_cast<int16_t>((w * 3) / 4);
  if (modalW < 88 && w >= 92) {
    modalW = 88;
  }
  if (modalW > w - 4) {
    modalW = static_cast<int16_t>(w - 4);
  }
  const int16_t modalH = (h >= 50) ? 46 : static_cast<int16_t>(h - 4);
  const int16_t mx = static_cast<int16_t>((w - modalW) / 2);
  const int16_t my = static_cast<int16_t>((h - modalH) / 2);

  // Clear modal area over frozen game frame
  r.fillRect(static_cast<int16_t>(mx - 1), static_cast<int16_t>(my - 1),
             static_cast<int16_t>(modalW + 2), static_cast<int16_t>(modalH + 2), Color::OFF);
  r.drawRoundRect(mx, my, modalW, modalH, 3, Color::ON);

  // Inverted title strip
  const int16_t titleH = 10;
  r.fillRect(static_cast<int16_t>(mx + 1), static_cast<int16_t>(my + 1),
             static_cast<int16_t>(modalW - 2), titleH, Color::ON);
  r.drawTextCentered(static_cast<int16_t>(my + 2), "PAUSED", 1, Color::OFF);

  static const char* const kLabels[kPauseMenuCount] = {
    "RESUME",
    "RESTART",
    "EXIT TO HUB"
  };

  const int16_t rowH = 10;
  const int16_t firstRowY = static_cast<int16_t>(my + titleH + 3);
  const int16_t innerW = static_cast<int16_t>(modalW - 6);

  for (uint8_t i = 0; i < kPauseMenuCount; ++i) {
    const int16_t rowY = static_cast<int16_t>(firstRowY + static_cast<int16_t>(i) * rowH);
    if (rowY + rowH > my + modalH - 1) {
      break;
    }
    const bool selected = (i == pauseSelection_);
    char line[20];
    snprintf(line, sizeof(line), "%c %s", selected ? '>' : ' ', kLabels[i]);

    if (selected) {
      r.fillRect(static_cast<int16_t>(mx + 3), rowY, innerW, rowH, Color::ON);
      drawClippedText(r, static_cast<int16_t>(mx + 5), static_cast<int16_t>(rowY + 1),
                      line, static_cast<int16_t>(innerW - 4), Color::OFF);
    } else {
      drawClippedText(r, static_cast<int16_t>(mx + 5), static_cast<int16_t>(rowY + 1),
                      line, static_cast<int16_t>(innerW - 4), Color::ON);
    }
  }
}

void ActiveGameScene::drawGameOverScreen(IRenderer& r) const {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.clear(Color::OFF);

  // Header bar
  const int16_t hdrH = 10;
  r.fillRect(0, 0, w, hdrH, Color::ON);
  r.drawTextCentered(1, "GAME OVER", 1, Color::OFF);

  // Layout bands
  const int16_t btnH = 12;
  const int16_t btnY = static_cast<int16_t>(h - btnH - 1);
  const int16_t bodyTop = static_cast<int16_t>(hdrH + 2);
  const int16_t bodyH = static_cast<int16_t>(btnY - bodyTop);

  char buf[32];

  // Band 1: NEW HIGH badge or BEST score
  const int16_t line1Y = bodyTop;
  if (lastResult_.isNewHighScore) {
    const char* badgeTxt = "* NEW HIGH! *";
    const int16_t txtW = static_cast<int16_t>(strlen(badgeTxt) * kCharW);
    const int16_t pillW = static_cast<int16_t>(txtW + 6);
    const int16_t pillH = 10;
    const int16_t pillX = static_cast<int16_t>((w - pillW) / 2);
    const bool blinkOn = ((gameOverElapsedMs_ / kNewHighBlinkMs) % 2U) == 0U;
    if (blinkOn) {
      r.fillRoundRect(pillX, line1Y, pillW, pillH, 2, Color::ON);
      r.drawTextCentered(static_cast<int16_t>(line1Y + 1), badgeTxt, 1, Color::OFF);
    } else {
      r.drawRoundRect(pillX, line1Y, pillW, pillH, 2, Color::ON);
      r.drawTextCentered(static_cast<int16_t>(line1Y + 1), badgeTxt, 1, Color::ON);
    }
  } else {
    snprintf(buf, sizeof(buf), "BEST: %lu", static_cast<unsigned long>(bestScore_));
    r.drawTextCentered(static_cast<int16_t>(line1Y + 1), buf, 1, Color::ON);
  }

  // Band 2: Final Score
  const int16_t line2Y = static_cast<int16_t>(bodyTop + (bodyH / 3));
  snprintf(buf, sizeof(buf), "SCORE: %lu", static_cast<unsigned long>(lastResult_.score));
  r.drawTextCentered(line2Y, buf, 1, Color::ON);

  // Band 3: Coins Earned
  const int16_t line3Y = static_cast<int16_t>(bodyTop + ((bodyH * 2) / 3));
  snprintf(buf, sizeof(buf), "+%u COINS", static_cast<unsigned>(lastResult_.coinsEarned));
  const int16_t coinTxtW = static_cast<int16_t>(strlen(buf) * kCharW);
  const int16_t coinTxtX = static_cast<int16_t>((w - coinTxtW) / 2);
  r.drawText(coinTxtX, line3Y, buf, 1, Color::ON);
  if (coinTxtX >= 10) {
    const int16_t cx = static_cast<int16_t>(coinTxtX - 6);
    const int16_t cy = static_cast<int16_t>(line3Y + 3);
    r.drawCircle(cx, cy, 3, Color::ON);
    r.drawPixel(cx, cy, Color::ON);
  }

  // Bottom buttons: [RETRY]  [HUB]
  const int16_t marginX = 6;
  const int16_t btnGap = 6;
  const int16_t btnW = static_cast<int16_t>((w - (marginX * 2) - btnGap) / 2);

  const int16_t retryX = marginX;
  const int16_t hubX = static_cast<int16_t>(marginX + btnW + btnGap);

  auto drawBtn = [&](int16_t bx, const char* label, bool selected) {
    if (selected) {
      r.fillRoundRect(bx, btnY, btnW, btnH, 2, Color::ON);
    } else {
      r.drawRoundRect(bx, btnY, btnW, btnH, 2, Color::ON);
    }
    const int16_t lw = static_cast<int16_t>(strlen(label) * kCharW);
    const int16_t tx = static_cast<int16_t>(bx + (btnW - lw) / 2);
    const int16_t ty = static_cast<int16_t>(btnY + (btnH - kCharH) / 2);
    r.drawText(tx, ty, label, 1, selected ? Color::OFF : Color::ON);
  };

  drawBtn(retryX, "RETRY", gameOverSelection_ == 0);
  drawBtn(hubX, "HUB", gameOverSelection_ == 1);
}

void ActiveGameScene::drawNoGameScreen(IRenderer& r) const {
  const int16_t h = r.height();
  r.clear(Color::OFF);
  r.drawTextCentered(static_cast<int16_t>(h / 2 - 10), "NO GAME LOADED", 1, Color::ON);
  r.drawTextCentered(static_cast<int16_t>(h / 2 + 2), "L-HOLD: BACK", 1, Color::ON);
}

// ============================================================================
// GameHubScene
// ============================================================================

GameHubScene::GameHubScene(GameRegistry* registry, ActiveGameScene* activeGame)
    : registry_(registry),
      activeGame_(activeGame),
      selectedIdx_(0),
      scrollOffset_(0),
      marqueeMs_(0),
      highScores_{} {}

void GameHubScene::setDependencies(GameRegistry* registry, ActiveGameScene* activeGame) {
  registry_ = registry;
  activeGame_ = activeGame;
}

void GameHubScene::refreshHighScores(SystemContext& ctx) {
  const uint8_t total = (registry_ != nullptr) ? registry_->count() : 0;
  for (uint8_t i = 0; i < GameRegistry::GAME_COUNT; ++i) {
    if (i < total) {
      IGame* g = registry_->at(i);
      const uint8_t gid = (g != nullptr) ? g->gameId() : i;
      highScores_[i] = GameRegistry::getHighScore(ctx.storage, gid);
    } else {
      highScores_[i] = 0;
    }
  }
}

void GameHubScene::onEnter(SystemContext& ctx) {
  const uint8_t total = (registry_ != nullptr) ? registry_->count() : 0;
  if (total == 0) {
    selectedIdx_ = 0;
    scrollOffset_ = 0;
  } else if (selectedIdx_ >= total) {
    selectedIdx_ = static_cast<uint8_t>(total - 1);
  }
  marqueeMs_ = 0;
  refreshHighScores(ctx);
}

void GameHubScene::onExit(SystemContext& ctx) {
  (void)ctx;
}

void GameHubScene::moveSelection(SystemContext& ctx, int8_t delta) {
  const uint8_t total = (registry_ != nullptr) ? registry_->count() : 0;
  if (total == 0) {
    return;
  }
  int16_t next = static_cast<int16_t>(selectedIdx_) + static_cast<int16_t>(delta);
  while (next < 0) {
    next = static_cast<int16_t>(next + total);
  }
  next = static_cast<int16_t>(next % total);
  selectedIdx_ = static_cast<uint8_t>(next);
  marqueeMs_ = 0;
  playFx(ctx, SoundEffect::UI_CLICK);
}

void GameHubScene::launchSelected(SystemContext& ctx, bool twoPlayer) {
  if (registry_ == nullptr || activeGame_ == nullptr || ctx.scenes == nullptr) {
    return;
  }
  IGame* game = registry_->at(selectedIdx_);
  if (game == nullptr) {
    showToastSafe(ctx, "GAME UNAVAIL", 1200);
    playFx(ctx, SoundEffect::UI_BACK);
    return;
  }

  if (twoPlayer) {
    if ((game->controlSchemes() & CTRL_ESPNOW_2P) == 0) {
      showToastSafe(ctx, "SOLO ONLY", 1200);
      playFx(ctx, SoundEffect::UI_BACK);
      return;
    }
    if (ctx.espnow != nullptr && !ctx.espnow->isRunning()) {
      if (!ctx.espnow->start()) {
        showToastSafe(ctx, "RADIO BUSY", 1400);
        playFx(ctx, SoundEffect::UI_BACK);
        return;
      }
    }
  }

  playFx(ctx, SoundEffect::UI_CONFIRM);
  activeGame_->launchGame(game->gameId(), twoPlayer);
  ctx.scenes->switchTo(SceneId::ACTIVE_GAME);
}

void GameHubScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  switch (ev.data.input.gesture) {
    case InputGesture::TAP_L:
      moveSelection(ctx, -1);
      break;
    case InputGesture::TAP_R:
      moveSelection(ctx, +1);
      break;
    case InputGesture::SWIPE_L_TO_R:
      moveSelection(ctx, -4);
      break;
    case InputGesture::SWIPE_R_TO_L:
      moveSelection(ctx, +4);
      break;
    case InputGesture::CHORD_BOTH:
    case InputGesture::DOUBLE_TAP_R:
      launchSelected(ctx, false);
      break;
    case InputGesture::DOUBLE_TAP_L:
      launchSelected(ctx, true);
      break;
    case InputGesture::LONG_PRESS_L:
      playFx(ctx, SoundEffect::UI_BACK);
      if (ctx.scenes != nullptr) {
        ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
      }
      break;
    default:
      break;
  }
}

void GameHubScene::update(SystemContext& ctx, uint32_t dtMs) {
  (void)ctx;
  marqueeMs_ += dtMs;
}

void GameHubScene::draw(SystemContext& ctx, IRenderer& r) {
  (void)ctx;
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.clear(Color::OFF);

  const uint8_t total = (registry_ != nullptr) ? registry_->count() : 0;

  // 1. Header bar
  const int16_t hdrH = 10;
  r.fillRect(0, 0, w, hdrH, Color::ON);
  r.drawText(2, 1, "ARCADE", 1, Color::OFF);

  char counterBuf[12];
  if (total > 0) {
    snprintf(counterBuf, sizeof(counterBuf), "%02u/%02u",
             static_cast<unsigned>(selectedIdx_ + 1), static_cast<unsigned>(total));
  } else {
    snprintf(counterBuf, sizeof(counterBuf), "00/00");
  }
  const int16_t counterW = static_cast<int16_t>(strlen(counterBuf) * kCharW);
  r.drawText(static_cast<int16_t>(w - counterW - 2), 1, counterBuf, 1, Color::OFF);

  if (total == 0) {
    r.drawTextCentered(static_cast<int16_t>(h / 2 - 4), "NO GAMES", 1, Color::ON);
    return;
  }

  // 2. Vertical layout regions derived purely from r.height()
  const int16_t hintH = 10;
  const int16_t badgeH = 11;
  const int16_t hintY = static_cast<int16_t>(h - hintH);
  const int16_t badgeY = static_cast<int16_t>(hintY - badgeH);
  const int16_t dividerY = static_cast<int16_t>(badgeY - 2);
  const int16_t listTop = static_cast<int16_t>(hdrH + 1);
  const int16_t listAvailH = static_cast<int16_t>(dividerY - listTop);

  const int16_t rowH = 10;
  int16_t visibleRows = static_cast<int16_t>(listAvailH / rowH);
  if (visibleRows < 1) {
    visibleRows = 1;
  }
  if (visibleRows > static_cast<int16_t>(total)) {
    visibleRows = static_cast<int16_t>(total);
  }

  // Keep selected item within visible window
  if (selectedIdx_ < scrollOffset_) {
    scrollOffset_ = selectedIdx_;
  } else if (selectedIdx_ >= static_cast<uint8_t>(scrollOffset_ + visibleRows)) {
    scrollOffset_ = static_cast<uint8_t>(selectedIdx_ - visibleRows + 1);
  }
  const uint8_t maxScroll = static_cast<uint8_t>(total - visibleRows);
  if (scrollOffset_ > maxScroll) {
    scrollOffset_ = maxScroll;
  }

  // 3. Scrollable game list + right scrollbar
  const bool needScrollbar = (total > static_cast<uint8_t>(visibleRows));
  const int16_t scrollBarW = needScrollbar ? 4 : 0;
  const int16_t listW = static_cast<int16_t>(w - scrollBarW);

  for (int16_t row = 0; row < visibleRows; ++row) {
    const uint8_t idx = static_cast<uint8_t>(scrollOffset_ + row);
    if (idx >= total) {
      break;
    }
    IGame* game = registry_->at(idx);
    const char* gName = (game != nullptr && game->name() != nullptr) ? game->name() : "???";
    const bool selected = (idx == selectedIdx_);
    const int16_t rowY = static_cast<int16_t>(listTop + row * rowH);

    if (selected) {
      r.fillRect(0, rowY, listW, rowH, Color::ON);
    }

    const Color fg = selected ? Color::OFF : Color::ON;

    char hiBuf[16];
    formatCompactScore(highScores_[idx], hiBuf, sizeof(hiBuf));
    const int16_t hiW = static_cast<int16_t>(strlen(hiBuf) * kCharW);
    const int16_t hiX = static_cast<int16_t>(listW - hiW - 2);
    r.drawText(hiX, static_cast<int16_t>(rowY + 1), hiBuf, 1, fg);

    const int16_t prefixX = 2;
    if (selected) {
      r.drawText(prefixX, static_cast<int16_t>(rowY + 1), ">", 1, fg);
    }
    const int16_t nameX = static_cast<int16_t>(prefixX + kCharW);
    const int16_t nameMaxW = static_cast<int16_t>(hiX - nameX - 2);

    if (selected) {
      drawMarqueeText(r, nameX, static_cast<int16_t>(rowY + 1), gName, nameMaxW, marqueeMs_, fg);
    } else {
      drawClippedText(r, nameX, static_cast<int16_t>(rowY + 1), gName, nameMaxW, fg);
    }
  }

  if (needScrollbar && listAvailH >= 6) {
    const int16_t trackX = static_cast<int16_t>(w - 2);
    const int16_t trackH = static_cast<int16_t>(visibleRows * rowH);
    r.drawLine(trackX, listTop, trackX, static_cast<int16_t>(listTop + trackH - 1), Color::ON);

    int16_t thumbH = static_cast<int16_t>((trackH * visibleRows) / total);
    if (thumbH < 4) {
      thumbH = 4;
    }
    const int16_t travel = static_cast<int16_t>(trackH - thumbH);
    const int16_t thumbY = (maxScroll > 0)
                               ? static_cast<int16_t>(listTop + (travel * scrollOffset_) / maxScroll)
                               : listTop;
    r.fillRect(static_cast<int16_t>(w - 3), thumbY, 3, thumbH, Color::ON);
  }

  // 4. Control-scheme badges row for selected game
  r.drawLine(0, dividerY, static_cast<int16_t>(w - 1), dividerY, Color::ON);

  IGame* selGame = registry_->at(selectedIdx_);
  const uint8_t schemes = (selGame != nullptr) ? selGame->controlSchemes() : 0;
  int16_t bx = 2;
  const int16_t maxBadgeX = static_cast<int16_t>(w - 1);

  if ((schemes & CTRL_TOUCH_2BTN) != 0) {
    bx = drawBadge(r, bx, badgeY, "2B", false, maxBadgeX);
  }
  if ((schemes & (CTRL_TILT_X | CTRL_TILT_XY)) != 0) {
    bx = drawBadge(r, bx, badgeY, "TILT", false, maxBadgeX);
  }
  if ((schemes & CTRL_SHAKE_SWING) != 0) {
    bx = drawBadge(r, bx, badgeY, "SHAKE", false, maxBadgeX);
  }
  if ((schemes & CTRL_ESPNOW_2P) != 0) {
    bx = drawBadge(r, bx, badgeY, "2P", true, maxBadgeX);
  }

  // Optional right-aligned micro launch cue if space remains
  const char* launchCue = ((schemes & CTRL_ESPNOW_2P) != 0) ? "2L:2P" : "L+R";
  const int16_t cueW = static_cast<int16_t>(strlen(launchCue) * kCharW);
  const int16_t cueX = static_cast<int16_t>(w - cueW - 1);
  if (cueX >= bx + 2) {
    r.drawText(cueX, static_cast<int16_t>(badgeY + 1), launchCue, 1, Color::ON);
  }

  // 5. Control hint footer
  const char* hint = (selGame != nullptr && selGame->controlHint() != nullptr &&
                      selGame->controlHint()[0] != '\0')
                         ? selGame->controlHint()
                         : "L/R:Sel L+R:Play";
  drawMarqueeText(r, 2, static_cast<int16_t>(hintY + 1), hint,
                  static_cast<int16_t>(w - 4), marqueeMs_, Color::ON);
}
