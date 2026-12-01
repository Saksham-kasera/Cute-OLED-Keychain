#include "pet_state.h"
#include <cstring>
#include "contracts/nvs_keys.h"

namespace {

inline uint8_t addClampU8(uint8_t base, uint8_t add, uint8_t hi = 100) {
  uint16_t sum = static_cast<uint16_t>(base) + static_cast<uint16_t>(add);
  return (sum > hi) ? hi : static_cast<uint8_t>(sum);
}

inline uint8_t subClampU8(uint8_t base, uint8_t sub) {
  return (base > sub) ? static_cast<uint8_t>(base - sub) : 0;
}

// Cumulative XP threshold required to reach `level` (level 1 = 0 XP, level 2 = 100 XP,
// level 3 = 300 XP, level 4 = 600 XP, ... => 50 * L * (L - 1)).
inline uint32_t cumulativeXpForLevel(uint16_t level) {
  if (level <= 1) return 0;
  uint32_t l = static_cast<uint32_t>(level);
  return 50UL * l * (l - 1UL);
}

} // namespace

PetStateStore::PetStateStore(IStorageService* storage)
  : storage_(storage),
    dirty_(false),
    msSinceLastSave_(0),
    hungerAccumMs_(0),
    energyAccumMs_(0),
    happyAccumMs_(0),
    overrideActive_(false),
    overrideExpr_(PetExpression::NEUTRAL),
    overrideRemainMs_(0) {
  applyDefaults();
}

void PetStateStore::applyDefaults() {
  std::memset(&state_, 0, sizeof(state_));
  std::strncpy(state_.name, "Mochi", sizeof(state_.name) - 1);
  state_.name[sizeof(state_.name) - 1] = '\0';
  state_.hunger       = 80;
  state_.energy       = 85;
  state_.happiness    = 85;
  state_.coins        = 50;
  state_.xp           = 0;
  state_.level        = 1;
  state_.species      = PetSpecies::MOCHI_BOT;
  state_.hat          = PetHat::NONE;
  state_.unlockedMask = 0x01;
  state_.expression   = PetExpression::NEUTRAL;
}

void PetStateStore::sanitizeLoadedState() {
  state_.name[sizeof(state_.name) - 1] = '\0';
  if (state_.name[0] == '\0') {
    std::strncpy(state_.name, "Mochi", sizeof(state_.name) - 1);
  }
  if (state_.hunger > 100) state_.hunger = 100;
  if (state_.energy > 100) state_.energy = 100;
  if (state_.happiness > 100) state_.happiness = 100;
  if (state_.level < 1) state_.level = 1;
  if (state_.level > 999) state_.level = 999;

  if (static_cast<uint8_t>(state_.species) >= static_cast<uint8_t>(PetSpecies::COUNT)) {
    state_.species = PetSpecies::MOCHI_BOT;
  }
  if (static_cast<uint8_t>(state_.hat) >= static_cast<uint8_t>(PetHat::COUNT)) {
    state_.hat = PetHat::NONE;
  }
  if (static_cast<uint8_t>(state_.expression) >= static_cast<uint8_t>(PetExpression::COUNT)) {
    state_.expression = PetExpression::NEUTRAL;
  }
  // Ensure default MOCHI_BOT species bit is always unlocked
  state_.unlockedMask |= 0x01;
}

bool PetStateStore::load() {
  applyDefaults();
  dirty_ = false;
  msSinceLastSave_ = 0;

  if (storage_ == nullptr) {
    return false;
  }

  PetState loaded;
  std::memset(&loaded, 0, sizeof(loaded));
  size_t got = storage_->getBlob(NvsNs::PET, NvsKey::PET_BLOB, &loaded, sizeof(PetState));
  if (got == sizeof(PetState)) {
    state_ = loaded;
    sanitizeLoadedState();
    // Always boot with calm baseline expression rather than stale transient mood
    state_.expression = PetExpression::NEUTRAL;
    overrideActive_ = false;
    overrideRemainMs_ = 0;
    return true;
  }
  return false;
}

void PetStateStore::tickNeeds(uint32_t dtMs, bool isNight, bool lowBattery) {
  // Clamp huge single-step deltas (e.g. after wake) to 10 minutes max per tick
  if (dtMs > 600000UL) {
    dtMs = 600000UL;
  }

  // 1. Hunger decays gently over real minutes (slower at night while sleeping)
  uint32_t hungerStep = isNight ? (HUNGER_DECAY_STEP_MS * 2UL) : HUNGER_DECAY_STEP_MS;
  hungerAccumMs_ += dtMs;
  while (hungerAccumMs_ >= hungerStep) {
    hungerAccumMs_ -= hungerStep;
    if (state_.hunger > 0) {
      state_.hunger--;
      dirty_ = true;
    }
  }

  // 2. Energy decays during day and gently recovers at night
  energyAccumMs_ += dtMs;
  if (isNight) {
    while (energyAccumMs_ >= ENERGY_NIGHT_GAIN_MS) {
      energyAccumMs_ -= ENERGY_NIGHT_GAIN_MS;
      if (state_.energy < 100) {
        state_.energy++;
        dirty_ = true;
      }
    }
  } else {
    while (energyAccumMs_ >= ENERGY_DECAY_STEP_MS) {
      energyAccumMs_ -= ENERGY_DECAY_STEP_MS;
      if (state_.energy > 0) {
        state_.energy--;
        dirty_ = true;
      }
    }
  }

  // 3. Happiness decays gently (faster if pet is hungry or exhausted)
  uint32_t happyStep = (state_.hunger < 25 || state_.energy < 20)
                           ? HAPPY_FAST_DECAY_MS
                           : HAPPY_DECAY_STEP_MS;
  happyAccumMs_ += dtMs;
  while (happyAccumMs_ >= happyStep) {
    happyAccumMs_ -= happyStep;
    if (!isNight && state_.happiness > 0) {
      state_.happiness--;
      dirty_ = true;
    }
  }

  // 4. Advance temporary expression override timer
  if (overrideActive_) {
    if (overrideRemainMs_ == 0 || dtMs >= overrideRemainMs_) {
      overrideRemainMs_ = 0;
      overrideActive_ = false;
    } else {
      overrideRemainMs_ -= dtMs;
    }
  }

  // 5. Compute expression: lowBattery takes priority unless urgent alert, otherwise respect override
  if (lowBattery && (!overrideActive_ || overrideExpr_ != PetExpression::NOTIFICATION_ALERT)) {
    state_.expression = PetExpression::SICK_LOW_BAT;
  } else if (overrideActive_) {
    state_.expression = overrideExpr_;
  } else {
    updateBaselineExpression(isNight, lowBattery);
  }

  // 6. Throttled NVS persistence (at most once every 30 s when dirty)
  if (msSinceLastSave_ < SAVE_THROTTLE_MS) {
    uint32_t remain = SAVE_THROTTLE_MS - msSinceLastSave_;
    msSinceLastSave_ += (dtMs > remain) ? remain : dtMs;
  }
  if (dirty_ && msSinceLastSave_ >= SAVE_THROTTLE_MS) {
    writeBlobNow();
  }
}

void PetStateStore::updateBaselineExpression(bool isNight, bool lowBattery) {
  if (lowBattery) {
    state_.expression = PetExpression::SICK_LOW_BAT;
  } else if (isNight) {
    state_.expression = (state_.energy >= 90) ? PetExpression::SLEEPY : PetExpression::ASLEEP;
  } else if (state_.energy <= 18) {
    state_.expression = PetExpression::SLEEPY;
  } else if (state_.hunger <= 20) {
    state_.expression = PetExpression::HUNGRY;
  } else if (state_.happiness <= 25) {
    state_.expression = PetExpression::SAD;
  } else if (state_.happiness >= 88 && state_.hunger >= 60 && state_.energy >= 50) {
    state_.expression = PetExpression::HAPPY;
  } else {
    state_.expression = PetExpression::NEUTRAL;
  }
}

const PetState& PetStateStore::state() const {
  return state_;
}

void PetStateStore::feed(uint8_t amount) {
  if (amount == 0) return;
  bool wasHungry = (state_.hunger <= 35);
  state_.hunger = addClampU8(state_.hunger, amount);
  uint8_t happyBoost = static_cast<uint8_t>(amount / 2);
  if (happyBoost > 10) happyBoost = 10;
  if (happyBoost < 2) happyBoost = 2;
  state_.happiness = addClampU8(state_.happiness, happyBoost);

  uint8_t energyBoost = static_cast<uint8_t>(amount / 4);
  if (energyBoost > 6) energyBoost = 6;
  state_.energy = addClampU8(state_.energy, energyBoost);

  dirty_ = true;
  triggerExpression(wasHungry ? PetExpression::EXCITED : PetExpression::HAPPY, 2200UL);
  addXp(8);
}

void PetStateStore::petTouch(bool gentle) {
  if (gentle) {
    state_.happiness = addClampU8(state_.happiness, 8);
    state_.energy    = addClampU8(state_.energy, 2);
    PetExpression expr = (state_.happiness >= 95) ? PetExpression::BLUSH : PetExpression::LOVE;
    triggerExpression(expr, 2100UL);
    addXp(5);
  } else {
    state_.happiness = addClampU8(state_.happiness, 3);
    triggerExpression(PetExpression::WINK, 1500UL);
    addXp(2);
  }
  dirty_ = true;
}

void PetStateStore::addCoins(uint16_t coins) {
  if (coins == 0) return;
  uint32_t nextCoins = state_.coins + static_cast<uint32_t>(coins);
  state_.coins = (nextCoins > 999999UL) ? 999999UL : nextCoins;
  dirty_ = true;
  uint32_t xpBonus = static_cast<uint32_t>(coins / 2);
  if (xpBonus == 0) xpBonus = 1;
  addXp(xpBonus);
}

bool PetStateStore::unlockItem(uint8_t bitIndex, uint16_t cost) {
  if (bitIndex >= 16) return false;
  uint16_t bit = static_cast<uint16_t>(1U << bitIndex);
  if ((state_.unlockedMask & bit) != 0) {
    return true; // Already unlocked
  }
  if (state_.coins < cost) {
    return false;
  }
  state_.coins -= cost;
  state_.unlockedMask |= bit;
  dirty_ = true;
  triggerExpression(PetExpression::PROUD, 2200UL);
  return true;
}

void PetStateStore::setSpecies(PetSpecies s) {
  if (static_cast<uint8_t>(s) >= static_cast<uint8_t>(PetSpecies::COUNT)) {
    return;
  }
  if (state_.species != s) {
    state_.species = s;
    dirty_ = true;
  }
  triggerExpression(PetExpression::EXCITED, 1500UL);
}

void PetStateStore::setHat(PetHat h) {
  if (static_cast<uint8_t>(h) >= static_cast<uint8_t>(PetHat::COUNT)) {
    return;
  }
  if (state_.hat != h) {
    state_.hat = h;
    dirty_ = true;
  }
  triggerExpression(PetExpression::PROUD, 1500UL);
}

void PetStateStore::triggerExpression(PetExpression expr, uint32_t durationMs) {
  if (static_cast<uint8_t>(expr) >= static_cast<uint8_t>(PetExpression::COUNT)) {
    return;
  }
  if (durationMs == 0) {
    // Zero duration clears any active override instead of permanently locking it (F-12).
    overrideActive_   = false;
    overrideRemainMs_ = 0;
    state_.expression = expr;
    return;
  }
  overrideExpr_     = expr;
  overrideRemainMs_ = durationMs;
  overrideActive_   = true;
  state_.expression = expr;
}

void PetStateStore::setName(const char* name) {
  if (name == nullptr || name[0] == '\0') {
    return;
  }
  char clean[sizeof(state_.name)];
  std::memset(clean, 0, sizeof(clean));
  size_t out = 0;
  for (size_t i = 0; name[i] != '\0' && out < sizeof(clean) - 1; ++i) {
    char c = name[i];
    // Accept printable ASCII only
    if (c >= 0x20 && c <= 0x7E) {
      clean[out++] = c;
    }
  }
  // Trim trailing spaces
  while (out > 0 && clean[out - 1] == ' ') {
    clean[--out] = '\0';
  }
  if (out == 0) {
    return;
  }
  if (std::strncmp(state_.name, clean, sizeof(state_.name)) != 0) {
    std::memcpy(state_.name, clean, sizeof(state_.name));
    dirty_ = true;
  }
}

void PetStateStore::saveIfDirty() {
  if (!dirty_) return;
  writeBlobNow();
}

bool PetStateStore::writeBlobNow() {
  if (storage_ == nullptr) {
    return false;
  }
  if (storage_->putBlob(NvsNs::PET, NvsKey::PET_BLOB, &state_, sizeof(PetState))) {
    dirty_ = false;
    msSinceLastSave_ = 0;
    return true;
  }
  return false;
}

void PetStateStore::addXp(uint32_t xpGain) {
  if (xpGain == 0) return;
  uint32_t nextXp = state_.xp + xpGain;
  if (nextXp < state_.xp) {
    nextXp = 0xFFFFFFFFUL;
  }
  state_.xp = nextXp;
  dirty_ = true;

  bool leveledUp = false;
  while (state_.level < 999 && state_.xp >= cumulativeXpForLevel(static_cast<uint16_t>(state_.level + 1))) {
    state_.level++;
    state_.coins += 20;
    leveledUp = true;
  }
  if (leveledUp) {
    triggerExpression(PetExpression::PROUD, 3000UL);
  }
}

void PetStateStore::boostEnergy(uint8_t amount) {
  if (amount == 0) return;
  uint8_t next = addClampU8(state_.energy, amount);
  if (next != state_.energy) {
    state_.energy = next;
    dirty_ = true;
  }
}

void PetStateStore::adjustHappiness(int8_t delta) {
  if (delta == 0) return;
  uint8_t next = (delta > 0)
                     ? addClampU8(state_.happiness, static_cast<uint8_t>(delta))
                     : subClampU8(state_.happiness, static_cast<uint8_t>(-delta));
  if (next != state_.happiness) {
    state_.happiness = next;
    dirty_ = true;
  }
}

bool PetStateStore::isUnlocked(uint8_t bitIndex) const {
  if (bitIndex >= 16) return false;
  return (state_.unlockedMask & static_cast<uint16_t>(1U << bitIndex)) != 0;
}

uint32_t PetStateStore::xpForNextLevel() const {
  if (state_.level >= 999) return 0;
  uint32_t nextThresh = cumulativeXpForLevel(static_cast<uint16_t>(state_.level + 1));
  return (state_.xp >= nextThresh) ? 0 : (nextThresh - state_.xp);
}

uint8_t PetStateStore::xpProgressPct() const {
  if (state_.level >= 999) return 100;
  uint32_t curThresh  = cumulativeXpForLevel(state_.level);
  uint32_t nextThresh = cumulativeXpForLevel(static_cast<uint16_t>(state_.level + 1));
  if (nextThresh <= curThresh || state_.xp <= curThresh) return 0;
  uint32_t span = nextThresh - curThresh;
  uint32_t prog = state_.xp - curThresh;
  if (prog >= span) return 100;
  return static_cast<uint8_t>((prog * 100UL) / span);
}

const char* PetStateStore::speciesName(PetSpecies s) {
  switch (s) {
    case PetSpecies::MOCHI_BOT: return "Mochi";
    case PetSpecies::CAT:       return "Cat";
    case PetSpecies::FOX:       return "Fox";
    case PetSpecies::GHOST:     return "Ghost";
    case PetSpecies::BUNNY:     return "Bunny";
    default:                    return "Pet";
  }
}

const char* PetStateStore::hatName(PetHat h) {
  switch (h) {
    case PetHat::NONE:       return "None";
    case PetHat::CROWN:      return "Crown";
    case PetHat::BEANIE:     return "Beanie";
    case PetHat::WIZARD:     return "Wizard";
    case PetHat::HEADPHONES: return "Phones";
    case PetHat::HALO:       return "Halo";
    default:                 return "Hat";
  }
}
