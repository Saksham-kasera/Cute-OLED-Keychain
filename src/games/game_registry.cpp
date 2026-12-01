#include "game_registry.h"
#include <stdio.h>
#include "contracts/nvs_keys.h"
#include "contracts/pet_api.h"

namespace {

using GameGetterFn = IGame* (*)();

constexpr GameGetterFn kGameGetters[GameRegistry::GAME_COUNT] = {
  &getGame_PetRunner,      // 0
  &getGame_FlappyPet,      // 1
  &getGame_Snake,          // 2
  &getGame_Breakout,       // 3
  &getGame_Pong,           // 4
  &getGame_SpaceInvaders,  // 5
  &getGame_Tetris,         // 6
  &getGame_StackTower,     // 7
  &getGame_TiltMaze,       // 8
  &getGame_BalanceBall,    // 9
  &getGame_DoodleJump,     // 10
  &getGame_CatchTreats,    // 11
  &getGame_ReactionTime,   // 12
  &getGame_SimonSays,      // 13
  &getGame_MemoryMatch,    // 14
  &getGame_TicTacToe       // 15
};

} // namespace

uint8_t GameRegistry::count() const {
  return GAME_COUNT;
}

IGame* GameRegistry::at(uint8_t idx) const {
  if (idx >= GAME_COUNT) {
    return nullptr;
  }
  return kGameGetters[idx]();
}

IGame* GameRegistry::findById(uint8_t gameId) const {
  if (gameId < GAME_COUNT) {
    IGame* direct = at(gameId);
    if (direct != nullptr && direct->gameId() == gameId) {
      return direct;
    }
  }
  for (uint8_t i = 0; i < GAME_COUNT; ++i) {
    IGame* candidate = at(i);
    if (candidate != nullptr && candidate->gameId() == gameId) {
      return candidate;
    }
  }
  return (gameId < GAME_COUNT) ? at(gameId) : nullptr;
}

void GameRegistry::formatScoreKey(uint8_t gameId, char* outKey, size_t outLen) {
  if (outKey == nullptr || outLen == 0) {
    return;
  }
  snprintf(outKey, outLen, "g%02u", static_cast<unsigned>(gameId));
}

uint32_t GameRegistry::getHighScore(IStorageService* st, uint8_t gameId) {
  if (st == nullptr || gameId >= GAME_COUNT) {
    return 0;
  }
  char key[8];
  formatScoreKey(gameId, key, sizeof(key));
  return st->getU32(NvsNs::SCORES, key, 0);
}

bool GameRegistry::submitScore(SystemContext& ctx, uint8_t gameId, const GameScoreResult& res) {
  if (gameId >= GAME_COUNT) {
    return false;
  }

  if (ctx.pet != nullptr && res.coinsEarned > 0) {
    ctx.pet->addCoins(res.coinsEarned);
    ctx.pet->saveIfDirty();
  }

  bool isNewHigh = false;
  if (ctx.storage != nullptr) {
    char key[8];
    formatScoreKey(gameId, key, sizeof(key));
    const uint32_t prevHigh = ctx.storage->getU32(NvsNs::SCORES, key, 0);
    if (res.score > prevHigh) {
      ctx.storage->putU32(NvsNs::SCORES, key, res.score);
      isNewHigh = true;
    }
  } else if (res.score > 0 && res.isNewHighScore) {
    isNewHigh = true;
  }

  if (ctx.pet != nullptr) {
    if (isNewHigh) {
      ctx.pet->triggerExpression(PetExpression::PROUD, 4000);
    } else if (res.coinsEarned > 0) {
      ctx.pet->triggerExpression(PetExpression::HAPPY, 2500);
    }
  }

  return isNewHigh;
}
