#pragma once
#include <stdint.h>
#include "contracts/pet_api.h"
#include "contracts/storage_api.h"

class PetStateStore : public IPetService {
public:
  explicit PetStateStore(IStorageService* storage);

  // Load persisted state from NVS (falls back to defaults if absent/corrupt).
  bool load();
  void init() { load(); }

  // Periodic needs decay, night sleep recovery, low-battery reaction,
  // expression override timeout, and throttled (30 s) NVS autosave.
  void tickNeeds(uint32_t dtMs, bool isNight, bool lowBattery);

  // IPetService overrides
  const PetState& state() const override;
  void feed(uint8_t amount) override;
  void petTouch(bool gentle) override;
  void addCoins(uint16_t coins) override;
  bool unlockItem(uint8_t bitIndex, uint16_t cost) override;
  void setSpecies(PetSpecies s) override;
  void setHat(PetHat h) override;
  void triggerExpression(PetExpression expr, uint32_t durationMs) override;
  void setName(const char* name) override;
  void saveIfDirty() override;

  // Additional helpers for pet progression & UI
  void addXp(uint32_t xpGain);
  void boostEnergy(uint8_t amount);
  void adjustHappiness(int8_t delta);
  bool isDirty() const { return dirty_; }
  bool isOverrideActive() const { return overrideActive_; }
  bool isUnlocked(uint8_t bitIndex) const;
  uint32_t xpForNextLevel() const;
  uint8_t xpProgressPct() const;

  static const char* speciesName(PetSpecies s);
  static const char* hatName(PetHat h);

private:
  void applyDefaults();
  void sanitizeLoadedState();
  void updateBaselineExpression(bool isNight, bool lowBattery);
  bool writeBlobNow();

  static constexpr uint32_t SAVE_THROTTLE_MS      = 30000UL;
  static constexpr uint32_t HUNGER_DECAY_STEP_MS  = 360000UL; // -1 per 6 min
  static constexpr uint32_t ENERGY_DECAY_STEP_MS  = 480000UL; // -1 per 8 min (awake)
  static constexpr uint32_t ENERGY_NIGHT_GAIN_MS  = 180000UL; // +1 per 3 min (night)
  static constexpr uint32_t HAPPY_DECAY_STEP_MS   = 420000UL; // -1 per 7 min
  static constexpr uint32_t HAPPY_FAST_DECAY_MS   = 240000UL; // -1 per 4 min when hungry/tired

  IStorageService* storage_;
  PetState         state_;
  bool             dirty_;
  uint32_t         msSinceLastSave_;

  // Needs decay accumulators (integer ms, wrap-safe via dtMs addition)
  uint32_t         hungerAccumMs_;
  uint32_t         energyAccumMs_;
  uint32_t         happyAccumMs_;

  // Temporary expression override timer
  bool             overrideActive_;
  PetExpression    overrideExpr_;
  uint32_t         overrideRemainMs_;
};
