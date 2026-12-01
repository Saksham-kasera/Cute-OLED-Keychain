#include "contracts/scene.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t INV_GAME_ID   = 5;
constexpr uint8_t ALIEN_COLS    = 6;
constexpr uint8_t ALIEN_ROWS    = 3;
constexpr uint8_t ALIEN_COUNT   = ALIEN_COLS * ALIEN_ROWS; // 18
constexpr uint8_t MAX_PBULLETS  = 3;
constexpr uint8_t MAX_EBOMBS    = 4;
constexpr uint8_t SHIELD_COUNT  = 3;

// 8x6 1-bpp MSB-first sprites (2 animation frames per alien row)
static const uint8_t BMP_ALIEN_ROW0[2][6] = {
  { 0x42, 0x3C, 0x5A, 0x7E, 0x24, 0x42 }, // UFO-cat frame A
  { 0x42, 0x3C, 0x5A, 0x7E, 0x24, 0x18 }  // UFO-cat frame B
};
static const uint8_t BMP_ALIEN_ROW1[2][6] = {
  { 0x18, 0x3C, 0x5A, 0x7E, 0x5A, 0x81 }, // Squid-treat frame A
  { 0x18, 0x3C, 0x5A, 0x7E, 0x24, 0x5A }  // Squid-treat frame B
};
static const uint8_t BMP_ALIEN_ROW2[2][6] = {
  { 0x24, 0x7E, 0xDB, 0xFF, 0x5A, 0xA5 }, // Bug-bot frame A
  { 0x24, 0x7E, 0xDB, 0xFF, 0x24, 0x42 }  // Bug-bot frame B
};
static const uint8_t BMP_PET_SHIP[6] = {
  0x18, 0x5A, 0x7E, 0xDB, 0xFF, 0x66      // Pet-eared starfighter
};

enum InvPhase : uint8_t {
  INV_PLAYING = 0,
  INV_WAVE_BANNER = 1,
  INV_GAME_OVER = 2
};

struct Projectile {
  float x;
  float y;
  bool  active;
};

class GameSpaceInvaders final : public IGame {
public:
  uint8_t gameId() const override { return INV_GAME_ID; }
  const char* name() const override { return "Space Pet"; }
  uint8_t controlSchemes() const override {
    return static_cast<uint8_t>(CTRL_TOUCH_2BTN | CTRL_TILT_X);
  }
  const char* controlHint() const override { return "L/R:Move Auto/Chord:Fire"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    (void)twoPlayerMode;
    phase_        = INV_PLAYING;
    finished_     = false;
    isNewHigh_    = false;

    score_        = 0;
    coinsEarned_  = 0;
    wave_         = 1;
    lives_        = 3;
    playerX_      = 0.50f;
    invulnMs_     = 0;
    autoFireMs_   = 250;
    chordCoolMs_  = 0;
    bannerMs_     = 0;
    endTimerMs_   = 0;
    boomMs_       = 0;
    boomX_        = 0.5f;
    boomY_        = 0.5f;

    uint32_t seed = 0x53504143u ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this));
    if (ctx.pet) {
      seed ^= ctx.pet->state().xp ^ (ctx.pet->state().coins << 5);
    }
    rngState_ = (seed == 0) ? 0x2468ACE1u : seed;

    prevHighScore_ = 0;
    if (ctx.storage) {
      prevHighScore_ = ctx.storage->getU32(NvsNs::SCORES, "g05", 0);
    }

    for (uint8_t i = 0; i < SHIELD_COUNT; ++i) {
      shields_[i] = 0xFF; // 4x2 bunker cells intact
    }

    spawnWave(1);
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type != EventType::INPUT_GESTURE) return;
    rngState_ ^= ev.timestampMs + 0x7F4A7C15u;
    InputGesture g = ev.data.input.gesture;

    if (phase_ == INV_GAME_OVER) {
      if (endTimerMs_ >= 450 &&
          (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
        finished_ = true;
      }
      return;
    }

    if (g == InputGesture::CHORD_BOTH) {
      if (chordCoolMs_ == 0) {
        if (firePlayerBullet(ctx)) {
          chordCoolMs_ = 160;
        }
      }
    } else if (g == InputGesture::TAP_L || g == InputGesture::DOUBLE_TAP_L) {
      playerX_ -= 0.065f;
      clampPlayer();
    } else if (g == InputGesture::TAP_R || g == InputGesture::DOUBLE_TAP_R) {
      playerX_ += 0.065f;
      clampPlayer();
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 100) dtMs = 100;

    if (boomMs_ > 0) {
      boomMs_ = (boomMs_ > dtMs) ? static_cast<uint16_t>(boomMs_ - dtMs) : 0;
    }

    if (phase_ == INV_GAME_OVER) {
      endTimerMs_ += dtMs;
      if (endTimerMs_ >= 2200) {
        finished_ = true;
      }
      return;
    }

    if (phase_ == INV_WAVE_BANNER) {
      if (bannerMs_ > dtMs) {
        bannerMs_ -= dtMs;
      } else {
        bannerMs_ = 0;
        phase_ = INV_PLAYING;
        spawnWave(wave_);
      }
      return;
    }

    const float dt = static_cast<float>(dtMs) * 0.001f;
    if (invulnMs_ > 0) {
      invulnMs_ = (invulnMs_ > dtMs) ? static_cast<uint16_t>(invulnMs_ - dtMs) : 0;
    }
    if (chordCoolMs_ > 0) {
      chordCoolMs_ = (chordCoolMs_ > dtMs) ? static_cast<uint16_t>(chordCoolMs_ - dtMs) : 0;
    }

    // 1. Player movement (touch hold overrides tilt)
    updatePlayerMovement(ctx, dt);

    // 2. Auto-fire
    if (autoFireMs_ > dtMs) {
      autoFireMs_ -= dtMs;
    } else {
      uint16_t firePeriod = (wave_ >= 4) ? 380 : static_cast<uint16_t>(460 - (wave_ - 1) * 25);
      autoFireMs_ = firePeriod;
      firePlayerBullet(ctx);
    }

    // 3. Update player bullets
    updatePlayerBullets(ctx, dt);

    // Check wave clear
    if (alienMask_ == 0) {
      score_ += static_cast<uint32_t>(wave_) * 50u;
      ++wave_;
      if (lives_ < 3 && (wave_ % 3 == 1)) {
        ++lives_; // Bonus heart every 3 waves
      }
      phase_ = INV_WAVE_BANNER;
      bannerMs_ = 950;
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_WIN);
      return;
    }

    // 4. March aliens
    updateAlienMarch(ctx, dtMs);

    // 5. Enemy bombs
    updateEnemyBombs(ctx, dt, dtMs);
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    const int16_t W = r.width();
    const int16_t H = r.height();
    r.clear(Color::OFF);

    const int16_t hudH = (H >= 48) ? 9 : 7;
    const int16_t fieldY = hudH + 1;
    const int16_t fieldH = H - fieldY;
    if (fieldH <= 12) return;

    // Top HUD: score, wave, lives (hearts/pips)
    char buf[20];
    snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score_));
    r.drawText(1, 0, buf, 1, Color::ON);

    snprintf(buf, sizeof(buf), "W%u", static_cast<unsigned>(wave_));
    r.drawTextCentered(0, buf, 1, Color::ON);

    // Draw lives as tiny hearts/triangles on top right
    for (uint8_t i = 0; i < lives_; ++i) {
      int16_t hx = W - 6 - static_cast<int16_t>(i) * 7;
      r.fillRect(hx, 1, 2, 2, Color::ON);
      r.fillRect(hx + 3, 1, 2, 2, Color::ON);
      r.fillRect(hx + 1, 2, 3, 2, Color::ON);
      r.drawPixel(hx + 2, 4, Color::ON);
    }
    r.drawLine(0, hudH - 1, W - 1, hudH - 1, Color::ON);

    // Draw destructible mini-shields
    const int16_t shieldY = fieldY + static_cast<int16_t>(fieldH * 0.76f);
    const int16_t cellW = (W >= 96) ? 3 : 2;
    const int16_t cellH = (H >= 56) ? 2 : 1;
    for (uint8_t s = 0; s < SHIELD_COUNT; ++s) {
      int16_t sx = static_cast<int16_t>(shieldCenterX(s) * W) - (cellW * 2);
      uint8_t bits = shields_[s];
      for (uint8_t rIdx = 0; rIdx < 2; ++rIdx) {
        for (uint8_t cIdx = 0; cIdx < 4; ++cIdx) {
          if (bits & (1u << (rIdx * 4 + cIdx))) {
            r.fillRect(sx + cIdx * cellW, shieldY + rIdx * cellH, cellW, cellH, Color::ON);
          }
        }
      }
    }

    // Draw aliens
    const uint8_t frame = animFrame_ & 1u;
    for (uint8_t row = 0; row < ALIEN_ROWS; ++row) {
      const uint8_t* bmp = (row == 0) ? BMP_ALIEN_ROW0[frame]
                         : (row == 1) ? BMP_ALIEN_ROW1[frame]
                                      : BMP_ALIEN_ROW2[frame];
      for (uint8_t col = 0; col < ALIEN_COLS; ++col) {
        if (!(alienMask_ & (1UL << (row * ALIEN_COLS + col)))) continue;
        int16_t ax = static_cast<int16_t>(alienCellX(col) * W) - 4;
        int16_t ay = fieldY + static_cast<int16_t>(alienCellY(row) * fieldH) - 3;
        r.drawBitmap1bpp(ax, ay, bmp, 8, 6, Color::ON);
      }
    }

    // Draw player pet-ship (blinks while invulnerable)
    bool showShip = (invulnMs_ == 0) || (((invulnMs_ / 90u) & 1u) == 0);
    if (showShip) {
      int16_t px = static_cast<int16_t>(playerX_ * W) - 4;
      int16_t py = H - 7;
      r.drawBitmap1bpp(px, py, BMP_PET_SHIP, 8, 6, Color::ON);
    }

    // Draw player bullets
    for (uint8_t i = 0; i < MAX_PBULLETS; ++i) {
      if (!pBullets_[i].active) continue;
      int16_t bx = static_cast<int16_t>(pBullets_[i].x * W);
      int16_t by = fieldY + static_cast<int16_t>(pBullets_[i].y * fieldH);
      r.drawLine(bx, by, bx, by + 3, Color::ON);
    }

    // Draw enemy bombs (zig-zag bolt look)
    for (uint8_t i = 0; i < MAX_EBOMBS; ++i) {
      if (!eBombs_[i].active) continue;
      int16_t bx = static_cast<int16_t>(eBombs_[i].x * W);
      int16_t by = fieldY + static_cast<int16_t>(eBombs_[i].y * fieldH);
      r.drawPixel(bx, by, Color::ON);
      r.drawPixel(bx + 1, by + 1, Color::ON);
      r.drawPixel(bx, by + 2, Color::ON);
      r.drawPixel(bx - 1, by + 3, Color::ON);
    }

    // Mini explosion burst
    if (boomMs_ > 0) {
      int16_t ex = static_cast<int16_t>(boomX_ * W);
      int16_t ey = fieldY + static_cast<int16_t>(boomY_ * fieldH);
      r.drawLine(ex - 3, ey - 3, ex + 3, ey + 3, Color::ON);
      r.drawLine(ex - 3, ey + 3, ex + 3, ey - 3, Color::ON);
    }

    // Wave clear banner
    if (phase_ == INV_WAVE_BANNER) {
      int16_t bw = (W * 3) / 5;
      int16_t bh = 18;
      int16_t bx = (W - bw) / 2;
      int16_t by = (H - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRoundRect(bx, by, bw, bh, 3, Color::ON);
      snprintf(buf, sizeof(buf), "WAVE %u!", static_cast<unsigned>(wave_));
      r.drawTextCentered(by + 5, buf, 1, Color::ON);
    }

    // Game over overlay
    if (phase_ == INV_GAME_OVER) {
      int16_t bw = (W * 3) / 4;
      int16_t bh = (H >= 56) ? 30 : 24;
      int16_t bx = (W - bw) / 2;
      int16_t by = (H - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRoundRect(bx, by, bw, bh, 3, Color::ON);
      r.drawTextCentered(by + 4, "GAME OVER", 1, Color::ON);
      snprintf(buf, sizeof(buf), "SCR:%lu +%uC",
               static_cast<unsigned long>(score_),
               static_cast<unsigned>(coinsEarned_));
      r.drawTextCentered(by + 15, buf, 1, Color::ON);
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }

  GameScoreResult result() const override {
    GameScoreResult res;
    res.score = score_;
    res.coinsEarned = coinsEarned_;
    res.isNewHighScore = isNewHigh_;
    return res;
  }

private:
  // Compact static state (<= 320 bytes)
  Projectile pBullets_[MAX_PBULLETS] = {};
  Projectile eBombs_[MAX_EBOMBS]     = {};

  float    playerX_       = 0.5f;
  float    formX_         = 0.12f;
  float    formY_         = 0.08f;
  float    boomX_         = 0.5f;
  float    boomY_         = 0.5f;

  uint32_t alienMask_     = 0;
  uint32_t rngState_      = 1;
  uint32_t score_         = 0;
  uint32_t prevHighScore_ = 0;

  uint16_t marchAccMs_    = 0;
  uint16_t bombAccMs_     = 0;
  uint16_t autoFireMs_    = 0;
  uint16_t chordCoolMs_   = 0;
  uint16_t invulnMs_      = 0;
  uint16_t bannerMs_      = 0;
  uint16_t endTimerMs_    = 0;
  uint16_t boomMs_        = 0;
  uint16_t coinsEarned_   = 0;

  uint8_t  shields_[SHIELD_COUNT] = {0xFF, 0xFF, 0xFF};
  uint8_t  phase_         = INV_PLAYING;
  uint8_t  wave_          = 1;
  uint8_t  lives_         = 3;
  uint8_t  animFrame_     = 0;
  int8_t   marchDir_      = 1;

  bool     finished_      = false;
  bool     isNewHigh_     = false;

  static constexpr float kColSpacing = 0.125f;
  static constexpr float kRowSpacing = 0.155f;

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  static float shieldCenterX(uint8_t idx) {
    return 0.22f + static_cast<float>(idx) * 0.28f;
  }

  float alienCellX(uint8_t col) const {
    return formX_ + static_cast<float>(col) * kColSpacing;
  }

  float alienCellY(uint8_t row) const {
    return formY_ + static_cast<float>(row) * kRowSpacing;
  }

  void clampPlayer() {
    if (playerX_ < 0.06f) playerX_ = 0.06f;
    if (playerX_ > 0.94f) playerX_ = 0.94f;
  }

  uint8_t aliveCount() const {
    uint8_t cnt = 0;
    uint32_t m = alienMask_;
    while (m) {
      m &= (m - 1u);
      ++cnt;
    }
    return cnt;
  }

  void spawnWave(uint8_t w) {
    alienMask_  = (1UL << ALIEN_COUNT) - 1UL;
    formX_      = 0.12f;
    // Start slightly lower each wave (capped safely above shields)
    float extraY = static_cast<float>(w > 1 ? (w - 1) : 0) * 0.032f;
    if (extraY > 0.16f) extraY = 0.16f;
    formY_      = 0.08f + extraY;
    marchDir_   = 1;
    marchAccMs_ = 0;
    bombAccMs_  = 0;
    animFrame_  = 0;

    for (uint8_t i = 0; i < MAX_PBULLETS; ++i) pBullets_[i].active = false;
    for (uint8_t i = 0; i < MAX_EBOMBS; ++i) eBombs_[i].active = false;
    // Repair shields slightly between waves (restore bottom row)
    if (w > 1) {
      for (uint8_t s = 0; s < SHIELD_COUNT; ++s) {
        shields_[s] |= 0x0Fu;
      }
    }
  }

  void updatePlayerMovement(SystemContext& ctx, float dt) {
    constexpr float kSpeed = 0.88f;
    bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;

    if (lHeld && !rHeld) {
      playerX_ -= kSpeed * dt;
    } else if (rHeld && !lHeld) {
      playerX_ += kSpeed * dt;
    } else if (ctx.motion) {
      ImuSnapshot imu = ctx.motion->getSnapshot();
      if (imu.sensorHealthy && fabsf(imu.rollDeg) > 7.5f) {
        float norm = (imu.rollDeg > 0.0f ? (imu.rollDeg - 7.5f) : (imu.rollDeg + 7.5f)) / 24.0f;
        if (norm > 1.0f) norm = 1.0f;
        if (norm < -1.0f) norm = -1.0f;
        playerX_ += norm * kSpeed * dt;
      }
    }
    clampPlayer();
  }

  bool firePlayerBullet(SystemContext& ctx) {
    for (uint8_t i = 0; i < MAX_PBULLETS; ++i) {
      if (!pBullets_[i].active) {
        pBullets_[i].active = true;
        pBullets_[i].x = playerX_;
        pBullets_[i].y = 0.85f;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
        return true;
      }
    }
    return false;
  }

  bool hitShield(float x, float y) {
    if (y < 0.74f || y > 0.84f) return false;
    uint8_t rowIdx = (y < 0.79f) ? 0 : 1;
    for (uint8_t s = 0; s < SHIELD_COUNT; ++s) {
      float cx = shieldCenterX(s);
      float dx = x - (cx - 0.052f);
      if (dx >= 0.0f && dx <= 0.104f) {
        int colIdx = static_cast<int>(dx / 0.026f);
        if (colIdx < 0) colIdx = 0;
        if (colIdx > 3) colIdx = 3;
        uint8_t bit = static_cast<uint8_t>(1u << (rowIdx * 4 + colIdx));
        if (shields_[s] & bit) {
          shields_[s] &= static_cast<uint8_t>(~bit);
          return true;
        }
      }
    }
    return false;
  }

  void updatePlayerBullets(SystemContext& ctx, float dt) {
    constexpr float kBulletSpeed = 1.35f;
    for (uint8_t i = 0; i < MAX_PBULLETS; ++i) {
      if (!pBullets_[i].active) continue;
      pBullets_[i].y -= kBulletSpeed * dt;
      if (pBullets_[i].y < 0.0f) {
        pBullets_[i].active = false;
        continue;
      }

      if (hitShield(pBullets_[i].x, pBullets_[i].y)) {
        pBullets_[i].active = false;
        continue;
      }

      // Alien hit test
      bool hit = false;
      for (uint8_t row = 0; row < ALIEN_ROWS && !hit; ++row) {
        float ay = alienCellY(row);
        if (fabsf(pBullets_[i].y - ay) > 0.068f) continue;
        for (uint8_t col = 0; col < ALIEN_COLS; ++col) {
          uint32_t bit = 1UL << (row * ALIEN_COLS + col);
          if (!(alienMask_ & bit)) continue;
          float ax = alienCellX(col);
          if (fabsf(pBullets_[i].x - ax) <= 0.048f) {
            alienMask_ &= ~bit;
            pBullets_[i].active = false;
            uint32_t pts = (row == 0) ? 30u : ((row == 1) ? 20u : 10u);
            score_ += pts;
            boomX_ = ax;
            boomY_ = ay;
            boomMs_ = 130;
            if (ctx.audio) ctx.audio->play(SoundEffect::GAME_SCORE);
            hit = true;
            break;
          }
        }
      }
    }
  }

  void updateAlienMarch(SystemContext& ctx, uint32_t dtMs) {
    uint8_t alive = aliveCount();
    if (alive == 0) return;

    // Interval speeds up as wave increases and as fewer aliens remain
    int32_t baseMs = 460 - static_cast<int32_t>(wave_ - 1) * 42;
    if (baseMs < 150) baseMs = 150;
    uint16_t stepInterval = static_cast<uint16_t>(
        80 + (baseMs * static_cast<int32_t>(alive)) / static_cast<int32_t>(ALIEN_COUNT));

    marchAccMs_ += dtMs;
    if (marchAccMs_ < stepInterval) return;
    marchAccMs_ = 0;
    animFrame_ ^= 1u;

    // Compute active column bounds
    uint8_t minCol = ALIEN_COLS;
    uint8_t maxCol = 0;
    uint8_t maxRow = 0;
    for (uint8_t r = 0; r < ALIEN_ROWS; ++r) {
      for (uint8_t c = 0; c < ALIEN_COLS; ++c) {
        if (alienMask_ & (1UL << (r * ALIEN_COLS + c))) {
          if (c < minCol) minCol = c;
          if (c > maxCol) maxCol = c;
          if (r > maxRow) maxRow = r;
        }
      }
    }

    constexpr float kStepX = 0.032f;
    float nextFormX = formX_ + static_cast<float>(marchDir_) * kStepX;
    float leftEdge  = nextFormX + static_cast<float>(minCol) * kColSpacing;
    float rightEdge = nextFormX + static_cast<float>(maxCol) * kColSpacing;

    if (leftEdge < 0.05f || rightEdge > 0.95f) {
      marchDir_ = static_cast<int8_t>(-marchDir_);
      formY_ += 0.055f;
      if (alienCellY(maxRow) >= 0.80f) {
        // Aliens reached the player line!
        triggerGameOver(ctx);
      }
    } else {
      formX_ = nextFormX;
    }
  }

  void updateEnemyBombs(SystemContext& ctx, float dt, uint32_t dtMs) {
    // Drop rate increases with wave
    int32_t dropInterval = 1150 - static_cast<int32_t>(wave_ - 1) * 115;
    if (dropInterval < 360) dropInterval = 360;

    bombAccMs_ += dtMs;
    if (bombAccMs_ >= static_cast<uint16_t>(dropInterval)) {
      bombAccMs_ = 0;
      spawnEnemyBomb();
    }

    float bombSpeed = 0.44f + static_cast<float>(wave_ - 1) * 0.06f;
    if (bombSpeed > 0.88f) bombSpeed = 0.88f;

    for (uint8_t i = 0; i < MAX_EBOMBS; ++i) {
      if (!eBombs_[i].active) continue;
      eBombs_[i].y += bombSpeed * dt;
      if (eBombs_[i].y >= 0.98f) {
        eBombs_[i].active = false;
        continue;
      }

      if (hitShield(eBombs_[i].x, eBombs_[i].y)) {
        eBombs_[i].active = false;
        continue;
      }

      if (invulnMs_ == 0 && eBombs_[i].y >= 0.84f && eBombs_[i].y <= 0.97f &&
          fabsf(eBombs_[i].x - playerX_) <= 0.055f) {
        eBombs_[i].active = false;
        boomX_ = playerX_;
        boomY_ = 0.90f;
        boomMs_ = 220;
        if (lives_ > 1) {
          --lives_;
          invulnMs_ = 1300;
          if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
        } else {
          lives_ = 0;
          triggerGameOver(ctx);
          return;
        }
      }
    }
  }

  void spawnEnemyBomb() {
    uint8_t slot = MAX_EBOMBS;
    for (uint8_t i = 0; i < MAX_EBOMBS; ++i) {
      if (!eBombs_[i].active) { slot = i; break; }
    }
    if (slot == MAX_EBOMBS) return;

    // Pick a random living column, fire from its lowest surviving alien
    uint8_t startCol = static_cast<uint8_t>(nextRand() % ALIEN_COLS);
    for (uint8_t attempt = 0; attempt < ALIEN_COLS; ++attempt) {
      uint8_t col = static_cast<uint8_t>((startCol + attempt) % ALIEN_COLS);
      for (int8_t row = ALIEN_ROWS - 1; row >= 0; --row) {
        if (alienMask_ & (1UL << (static_cast<uint8_t>(row) * ALIEN_COLS + col))) {
          eBombs_[slot].active = true;
          eBombs_[slot].x = alienCellX(col);
          eBombs_[slot].y = alienCellY(static_cast<uint8_t>(row)) + 0.05f;
          return;
        }
      }
    }
  }

  void triggerGameOver(SystemContext& ctx) {
    phase_ = INV_GAME_OVER;
    endTimerMs_ = 0;
    uint32_t c = score_ / 25u + static_cast<uint32_t>(wave_ > 1 ? (wave_ - 1) * 3u : 0u);
    if (c == 0 && score_ >= 20u) c = 1;
    if (c > 250u) c = 250u;
    coinsEarned_ = static_cast<uint16_t>(c);
    isNewHigh_ = (score_ > prevHighScore_);
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
  }
};

static_assert(sizeof(GameSpaceInvaders) <= 320, "GameSpaceInvaders static state exceeds 320 bytes");

} // namespace

IGame* getGame_SpaceInvaders() {
  static GameSpaceInvaders instance;
  return &instance;
}
