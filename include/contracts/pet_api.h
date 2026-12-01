#pragma once
#include <stdint.h>

enum class PetExpression : uint8_t {
  NEUTRAL = 0, HAPPY, EXCITED, LOVE, WINK, BLUSH,
  SLEEPY, ASLEEP, YAWN, DIZZY, PANIC, ANGRY,
  SAD, HUNGRY, CURIOUS, MUSIC_DANCE, FOCUS,
  PROUD, SICK_LOW_BAT, NOTIFICATION_ALERT,
  COUNT // 20 expressions (>= 18 required)
};

enum class PetSpecies : uint8_t {
  MOCHI_BOT = 0, CAT, FOX, GHOST, BUNNY, COUNT
};

enum class PetHat : uint8_t {
  NONE = 0, CROWN, BEANIE, WIZARD, HEADPHONES, HALO, COUNT
};

struct PetState {
  char name[16];
  uint8_t hunger;       // 0..100 (100 = full)
  uint8_t energy;       // 0..100
  uint8_t happiness;    // 0..100
  uint32_t coins;
  uint32_t xp;
  uint16_t level;
  PetSpecies species;
  PetHat hat;
  uint16_t unlockedMask; // Bitmask of unlocked species/hats
  PetExpression expression;
};

class IPetService {
public:
  virtual ~IPetService() = default;
  virtual const PetState& state() const = 0;
  virtual void feed(uint8_t amount) = 0;
  virtual void petTouch(bool gentle) = 0;
  virtual void addCoins(uint16_t coins) = 0;
  virtual bool unlockItem(uint8_t bitIndex, uint16_t cost) = 0;
  virtual void setSpecies(PetSpecies s) = 0;
  virtual void setHat(PetHat h) = 0;
  virtual void triggerExpression(PetExpression expr, uint32_t durationMs) = 0;
  virtual void setName(const char* name) = 0;
  virtual void saveIfDirty() = 0;
};
