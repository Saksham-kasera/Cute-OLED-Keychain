#pragma once
#include <stddef.h>
#include <stdint.h>
#include "contracts/scene.h"
#include "contracts/storage_api.h"

// External singleton factory declarations for all 16 arcade games (IDs 0..15)
extern IGame* getGame_PetRunner();      // ID 0
extern IGame* getGame_FlappyPet();      // ID 1
extern IGame* getGame_Snake();          // ID 2
extern IGame* getGame_Breakout();       // ID 3
extern IGame* getGame_Pong();           // ID 4
extern IGame* getGame_SpaceInvaders();  // ID 5
extern IGame* getGame_Tetris();         // ID 6
extern IGame* getGame_StackTower();     // ID 7
extern IGame* getGame_TiltMaze();       // ID 8
extern IGame* getGame_BalanceBall();    // ID 9
extern IGame* getGame_DoodleJump();     // ID 10
extern IGame* getGame_CatchTreats();    // ID 11
extern IGame* getGame_ReactionTime();   // ID 12
extern IGame* getGame_SimonSays();      // ID 13
extern IGame* getGame_MemoryMatch();    // ID 14
extern IGame* getGame_TicTacToe();      // ID 15

class GameRegistry {
public:
  static constexpr uint8_t GAME_COUNT = 16;

  uint8_t count() const;
  IGame* at(uint8_t idx) const;
  IGame* findById(uint8_t gameId) const;

  static uint32_t getHighScore(IStorageService* st, uint8_t gameId);
  static bool submitScore(SystemContext& ctx, uint8_t gameId, const GameScoreResult& res);

private:
  static void formatScoreKey(uint8_t gameId, char* outKey, size_t outLen);
};
