#include "contracts/scene.h"
#include "contracts/nvs_keys.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {

constexpr uint8_t TET_GAME_ID = 6;
constexpr uint8_t BOARD_W     = 10;
constexpr uint8_t BOARD_H     = 16;
constexpr uint16_t FULL_ROW   = (1u << BOARD_W) - 1u; // 0x03FF

// 7 classic tetrominoes x 4 CW rotations packed in 4x4 bitmasks (bit = r*4 + c)
static const uint16_t TET_SHAPES[7][4] = {
  // I
  { 0x00F0u, 0x4444u, 0x0F00u, 0x2222u },
  // O
  { 0x0066u, 0x0066u, 0x0066u, 0x0066u },
  // T
  { 0x0072u, 0x0262u, 0x0270u, 0x0232u },
  // S
  { 0x0036u, 0x0462u, 0x0360u, 0x0231u },
  // Z
  { 0x0063u, 0x0264u, 0x0630u, 0x0132u },
  // J
  { 0x0071u, 0x0226u, 0x0470u, 0x0322u },
  // L
  { 0x0074u, 0x0622u, 0x0170u, 0x0223u }
};

enum TetPhase : uint8_t {
  TET_PLAYING = 0,
  TET_FLASH   = 1,
  TET_OVER    = 2
};

class GameTetris final : public IGame {
public:
  uint8_t gameId() const override { return TET_GAME_ID; }
  const char* name() const override { return "Pet Tetris"; }
  uint8_t controlSchemes() const override {
    return static_cast<uint8_t>(CTRL_TOUCH_2BTN | CTRL_TILT_X);
  }
  const char* controlHint() const override { return "L/R:Move Chord:Rot"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    (void)twoPlayerMode;
    memset(rows_, 0, sizeof(rows_));
    phase_        = TET_PLAYING;
    finished_     = false;
    isNewHigh_    = false;

    score_        = 0;
    coinsEarned_  = 0;
    linesCleared_ = 0;
    level_        = 1;

    dropAccMs_    = 0;
    flashMs_      = 0;
    happyMs_      = 0;
    endTimerMs_   = 0;
    dasHoldMs_    = 0;
    dasDir_       = 0;
    tiltCoolMs_   = 0;
    clearRowMask_ = 0;

    uint32_t seed = 0x54455452u ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this));
    if (ctx.pet) {
      seed ^= ctx.pet->state().xp ^ (ctx.pet->state().coins << 3);
    }
    rngState_ = (seed == 0) ? 0xCAFEBABEu : seed;

    prevHighScore_ = 0;
    if (ctx.storage) {
      prevHighScore_ = ctx.storage->getU32(NvsNs::SCORES, "g06", 0);
    }

    refillBag();
    nextType_ = popBag();
    spawnNextPiece(ctx);
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (ev.type != EventType::INPUT_GESTURE) return;
    rngState_ ^= ev.timestampMs + 0x9E3779B9u;
    InputGesture g = ev.data.input.gesture;

    if (phase_ == TET_OVER) {
      if (endTimerMs_ >= 450 &&
          (g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH)) {
        finished_ = true;
      }
      return;
    }

    if (phase_ != TET_PLAYING) return;

    switch (g) {
      case InputGesture::TAP_L:
      case InputGesture::DOUBLE_TAP_L:
        tryMove(ctx, -1, 0);
        break;
      case InputGesture::TAP_R:
      case InputGesture::DOUBLE_TAP_R:
        tryMove(ctx, 1, 0);
        break;
      case InputGesture::CHORD_BOTH:
        tryRotateCW(ctx);
        break;
      case InputGesture::SWIPE_L_TO_R:
      case InputGesture::SWIPE_R_TO_L:
        hardDrop(ctx);
        break;
      default:
        break;
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 100) dtMs = 100;

    if (happyMs_ > 0) {
      happyMs_ = (happyMs_ > dtMs) ? static_cast<uint16_t>(happyMs_ - dtMs) : 0;
    }

    if (phase_ == TET_OVER) {
      endTimerMs_ += dtMs;
      if (endTimerMs_ >= 2200) {
        finished_ = true;
      }
      return;
    }

    if (phase_ == TET_FLASH) {
      if (flashMs_ > dtMs) {
        flashMs_ -= dtMs;
      } else {
        flashMs_ = 0;
        collapseClearedRows();
        phase_ = TET_PLAYING;
        spawnNextPiece(ctx);
      }
      return;
    }

    // Touch DAS (Delayed Auto Shift) for holding L or R
    bool lHeld = ctx.input ? ctx.input->isLeftHeld() : false;
    bool rHeld = ctx.input ? ctx.input->isRightHeld() : false;
    int8_t holdDir = (lHeld && !rHeld) ? -1 : ((rHeld && !lHeld) ? 1 : 0);

    if (holdDir != 0) {
      if (holdDir != dasDir_) {
        dasDir_ = holdDir;
        dasHoldMs_ = 0;
      } else {
        dasHoldMs_ += dtMs;
        if (dasHoldMs_ >= 220) {
          dasHoldMs_ -= 95;
          tryMove(ctx, holdDir, 0);
        }
      }
    } else {
      dasDir_ = 0;
      dasHoldMs_ = 0;
    }

    // Optional Tilt-X steering & forward-tilt soft drop when not holding buttons
    bool softDrop = false;
    if (tiltCoolMs_ > 0) {
      tiltCoolMs_ = (tiltCoolMs_ > dtMs) ? static_cast<uint16_t>(tiltCoolMs_ - dtMs) : 0;
    }
    if (holdDir == 0 && ctx.motion) {
      ImuSnapshot imu = ctx.motion->getSnapshot();
      if (imu.sensorHealthy) {
        if (tiltCoolMs_ == 0) {
          if (imu.rollDeg < -18.0f) {
            tryMove(ctx, -1, 0);
            tiltCoolMs_ = 165;
          } else if (imu.rollDeg > 18.0f) {
            tryMove(ctx, 1, 0);
            tiltCoolMs_ = 165;
          }
        }
        if (imu.pitchDeg > 28.0f) {
          softDrop = true;
        }
      }
    }

    // Gravity step (speeds up with level)
    uint16_t dropMs = currentDropIntervalMs();
    if (softDrop && dropMs > 90) {
      dropMs = static_cast<uint16_t>(dropMs / 3);
      if (dropMs < 75) dropMs = 75;
    }

    dropAccMs_ += dtMs;
    if (dropAccMs_ >= dropMs) {
      dropAccMs_ = 0;
      if (canPlace(curType_, curRot_, curX_, curY_ + 1)) {
        ++curY_;
        if (softDrop) score_ += 1u;
      } else {
        lockCurrentPiece(ctx);
      }
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    const int16_t W = r.width();
    const int16_t H = r.height();
    r.clear(Color::OFF);

    // Scale board cells from renderer height (16 rows)
    int16_t cell = H / BOARD_H;
    if (cell < 2) cell = 2;
    const int16_t boardW = cell * BOARD_W;
    const int16_t boardH = cell * BOARD_H;
    const int16_t boardX = (W - boardW) / 2;
    const int16_t boardY = (H - boardH) / 2;

    // Board side rails and bottom floor
    r.drawLine(boardX - 2, boardY, boardX - 2, boardY + boardH - 1, Color::ON);
    r.drawLine(boardX + boardW, boardY, boardX + boardW, boardY + boardH - 1, Color::ON);
    r.drawLine(boardX - 2, boardY + boardH - 1, boardX + boardW, boardY + boardH - 1, Color::ON);

    const int16_t blk = (cell >= 3) ? (cell - 1) : cell;

    // Draw locked board blocks (flash cleared lines during TET_FLASH)
    const bool flashInvert = (phase_ == TET_FLASH) && (((flashMs_ / 55u) & 1u) != 0);
    for (uint8_t row = 0; row < BOARD_H; ++row) {
      bool isClearing = (phase_ == TET_FLASH) && ((clearRowMask_ & (1u << row)) != 0);
      uint16_t bits = rows_[row];
      if (bits == 0) continue;
      for (uint8_t col = 0; col < BOARD_W; ++col) {
        if (bits & (1u << col)) {
          if (isClearing && flashInvert) continue;
          int16_t px = boardX + col * cell;
          int16_t py = boardY + row * cell;
          r.fillRect(px, py, blk, blk, Color::ON);
        }
      }
    }

    // Draw ghost landing preview & active piece
    if (phase_ == TET_PLAYING) {
      int8_t ghostY = curY_;
      while (canPlace(curType_, curRot_, curX_, ghostY + 1)) {
        ++ghostY;
      }
      const uint16_t mask = TET_SHAPES[curType_][curRot_];

      // Ghost outline (subtle corner pixels)
      if (ghostY != curY_) {
        for (int8_t rr = 0; rr < 4; ++rr) {
          for (int8_t cc = 0; cc < 4; ++cc) {
            if (!(mask & (1u << (rr * 4 + cc)))) continue;
            int8_t by = ghostY + rr;
            int8_t bx = curX_ + cc;
            if (by < 0 || by >= BOARD_H || bx < 0 || bx >= BOARD_W) continue;
            int16_t px = boardX + bx * cell;
            int16_t py = boardY + by * cell;
            r.drawPixel(px, py, Color::ON);
            r.drawPixel(px + blk - 1, py + blk - 1, Color::ON);
          }
        }
      }

      // Active piece (filled with tiny inner dot if cell >= 4 so it reads distinctly)
      for (int8_t rr = 0; rr < 4; ++rr) {
        for (int8_t cc = 0; cc < 4; ++cc) {
          if (!(mask & (1u << (rr * 4 + cc)))) continue;
          int8_t by = curY_ + rr;
          int8_t bx = curX_ + cc;
          if (by < 0 || by >= BOARD_H || bx < 0 || bx >= BOARD_W) continue;
          int16_t px = boardX + bx * cell;
          int16_t py = boardY + by * cell;
          r.fillRect(px, py, blk, blk, Color::ON);
          if (blk >= 3) {
            r.drawPixel(px + 1, py + 1, Color::OFF);
          }
        }
      }
    }

    // Left HUD Panel: Pet mascot + Level + Lines
    if (boardX >= 28) {
      drawMiniPetMascot(r, boardX / 2, 13);
      char buf[12];
      snprintf(buf, sizeof(buf), "LV%u", static_cast<unsigned>(level_));
      r.drawText(2, H - 22, buf, 1, Color::ON);
      snprintf(buf, sizeof(buf), "LN%u", static_cast<unsigned>(linesCleared_));
      r.drawText(2, H - 11, buf, 1, Color::ON);
    }

    // Right HUD Panel: Score + Next Piece Preview
    const int16_t rightX = boardX + boardW + 4;
    if (W - rightX >= 26) {
      r.drawText(rightX, 2, "SCR", 1, Color::ON);
      char buf[12];
      snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score_));
      r.drawText(rightX, 11, buf, 1, Color::ON);

      r.drawText(rightX, H / 2 - 4, "NXT", 1, Color::ON);
      const int16_t pCell = (cell >= 4) ? 3 : 2;
      const int16_t boxW = pCell * 4 + 4;
      const int16_t boxH = pCell * 4 + 4;
      const int16_t boxY = H / 2 + 6;
      r.drawRoundRect(rightX, boxY, boxW, boxH, 2, Color::ON);

      const uint16_t nextMask = TET_SHAPES[nextType_][0];
      for (uint8_t rr = 0; rr < 4; ++rr) {
        for (uint8_t cc = 0; cc < 4; ++cc) {
          if (nextMask & (1u << (rr * 4 + cc))) {
            r.fillRect(rightX + 2 + cc * pCell, boxY + 2 + rr * pCell,
                       pCell - 1 > 0 ? pCell - 1 : 1,
                       pCell - 1 > 0 ? pCell - 1 : 1, Color::ON);
          }
        }
      }
    }

    // Game Over Overlay
    if (phase_ == TET_OVER) {
      int16_t bw = (W * 3) / 4;
      int16_t bh = (H >= 56) ? 30 : 24;
      int16_t bx = (W - bw) / 2;
      int16_t by = (H - bh) / 2;
      r.fillRect(bx, by, bw, bh, Color::OFF);
      r.drawRoundRect(bx, by, bw, bh, 3, Color::ON);
      r.drawTextCentered(by + 4, "GAME OVER", 1, Color::ON);
      char buf[20];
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
  uint16_t rows_[BOARD_H]  = {}; // 32 bytes
  uint32_t rngState_       = 1;
  uint32_t score_          = 0;
  uint32_t prevHighScore_  = 0;

  uint16_t dropAccMs_      = 0;
  uint16_t flashMs_        = 0;
  uint16_t happyMs_        = 0;
  uint16_t endTimerMs_     = 0;
  uint16_t dasHoldMs_      = 0;
  uint16_t tiltCoolMs_     = 0;
  uint16_t clearRowMask_   = 0;
  uint16_t linesCleared_   = 0;
  uint16_t coinsEarned_    = 0;

  uint8_t  bag_[7]         = {0, 1, 2, 3, 4, 5, 6};
  uint8_t  bagIdx_         = 7;
  uint8_t  curType_        = 0;
  uint8_t  curRot_         = 0;
  uint8_t  nextType_       = 0;
  uint8_t  level_          = 1;
  uint8_t  phase_          = TET_PLAYING;
  int8_t   curX_           = 3;
  int8_t   curY_           = 0;
  int8_t   dasDir_         = 0;

  bool     finished_       = false;
  bool     isNewHigh_      = false;

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  void refillBag() {
    for (uint8_t i = 0; i < 7; ++i) bag_[i] = i;
    // Fisher-Yates shuffle
    for (uint8_t i = 6; i > 0; --i) {
      uint8_t j = static_cast<uint8_t>(nextRand() % (i + 1u));
      uint8_t tmp = bag_[i];
      bag_[i] = bag_[j];
      bag_[j] = tmp;
    }
    bagIdx_ = 0;
  }

  uint8_t popBag() {
    if (bagIdx_ >= 7) refillBag();
    return bag_[bagIdx_++];
  }

  uint16_t currentDropIntervalMs() const {
    int32_t ms = 640 - static_cast<int32_t>(level_ - 1) * 58;
    if (ms < 110) ms = 110;
    return static_cast<uint16_t>(ms);
  }

  bool canPlace(uint8_t type, uint8_t rot, int8_t px, int8_t py) const {
    const uint16_t mask = TET_SHAPES[type][rot & 3u];
    for (int8_t r = 0; r < 4; ++r) {
      for (int8_t c = 0; c < 4; ++c) {
        if (!(mask & (1u << (r * 4 + c)))) continue;
        int8_t bx = px + c;
        int8_t by = py + r;
        if (bx < 0 || bx >= BOARD_W || by >= BOARD_H) return false;
        if (by >= 0 && (rows_[by] & (1u << bx))) return false;
      }
    }
    return true;
  }

  bool tryMove(SystemContext& ctx, int8_t dx, int8_t dy) {
    if (canPlace(curType_, curRot_, curX_ + dx, curY_ + dy)) {
      curX_ += dx;
      curY_ += dy;
      if (dx != 0 && ctx.audio) ctx.audio->play(SoundEffect::UI_CLICK);
      return true;
    }
    return false;
  }

  void tryRotateCW(SystemContext& ctx) {
    uint8_t nextRot = static_cast<uint8_t>((curRot_ + 1u) & 3u);
    static const int8_t kicks[6][2] = {
      { 0, 0 }, { -1, 0 }, { 1, 0 }, { -2, 0 }, { 2, 0 }, { 0, -1 }
    };
    for (uint8_t i = 0; i < 6; ++i) {
      int8_t nx = curX_ + kicks[i][0];
      int8_t ny = curY_ + kicks[i][1];
      if (canPlace(curType_, nextRot, nx, ny)) {
        curRot_ = nextRot;
        curX_ = nx;
        curY_ = ny;
        if (ctx.audio) ctx.audio->play(SoundEffect::GAME_JUMP);
        return;
      }
    }
  }

  void hardDrop(SystemContext& ctx) {
    uint8_t dropped = 0;
    while (canPlace(curType_, curRot_, curX_, curY_ + 1)) {
      ++curY_;
      ++dropped;
    }
    score_ += static_cast<uint32_t>(dropped) * 2u;
    lockCurrentPiece(ctx);
  }

  void lockCurrentPiece(SystemContext& ctx) {
    const uint16_t mask = TET_SHAPES[curType_][curRot_];
    bool toppedOut = false;
    for (int8_t r = 0; r < 4; ++r) {
      for (int8_t c = 0; c < 4; ++c) {
        if (!(mask & (1u << (r * 4 + c)))) continue;
        int8_t bx = curX_ + c;
        int8_t by = curY_ + r;
        if (by < 0) {
          toppedOut = true;
        } else if (by < BOARD_H && bx >= 0 && bx < BOARD_W) {
          rows_[by] |= static_cast<uint16_t>(1u << bx);
        }
      }
    }

    if (toppedOut) {
      triggerGameOver(ctx);
      return;
    }

    // Check full lines
    clearRowMask_ = 0;
    uint8_t cleared = 0;
    for (uint8_t row = 0; row < BOARD_H; ++row) {
      if ((rows_[row] & FULL_ROW) == FULL_ROW) {
        clearRowMask_ |= static_cast<uint16_t>(1u << row);
        ++cleared;
      }
    }

    if (cleared > 0) {
      static const uint16_t linePts[5] = { 0, 100, 300, 500, 800 };
      score_ += static_cast<uint32_t>(linePts[cleared > 4 ? 4 : cleared]) * static_cast<uint32_t>(level_);
      linesCleared_ += cleared;
      level_ = static_cast<uint8_t>(1u + (linesCleared_ / 5u));
      if (level_ > 12) level_ = 12;
      happyMs_ = 900;
      phase_ = TET_FLASH;
      flashMs_ = 190;
      if (ctx.audio) {
        ctx.audio->play(cleared >= 4 ? SoundEffect::GAME_WIN : SoundEffect::GAME_SCORE);
      }
    } else {
      if (ctx.audio) ctx.audio->play(SoundEffect::GAME_HIT);
      spawnNextPiece(ctx);
    }
  }

  void collapseClearedRows() {
    int8_t writeRow = BOARD_H - 1;
    for (int8_t readRow = BOARD_H - 1; readRow >= 0; --readRow) {
      if ((clearRowMask_ & (1u << readRow)) == 0) {
        rows_[writeRow] = rows_[readRow];
        --writeRow;
      }
    }
    while (writeRow >= 0) {
      rows_[writeRow] = 0;
      --writeRow;
    }
    clearRowMask_ = 0;
  }

  void spawnNextPiece(SystemContext& ctx) {
    curType_ = nextType_;
    nextType_ = popBag();
    curRot_ = 0;
    curX_ = 3;
    curY_ = (curType_ == 0) ? -1 : 0; // I-piece spawns at top cleanly
    dropAccMs_ = 0;

    if (!canPlace(curType_, curRot_, curX_, curY_)) {
      triggerGameOver(ctx);
    }
  }

  void triggerGameOver(SystemContext& ctx) {
    phase_ = TET_OVER;
    endTimerMs_ = 0;
    uint32_t c = static_cast<uint32_t>(linesCleared_) * 2u + score_ / 150u;
    if (c == 0 && (linesCleared_ >= 1 || score_ >= 40u)) c = 1;
    if (c > 250u) c = 250u;
    coinsEarned_ = static_cast<uint16_t>(c);
    isNewHigh_ = (score_ > prevHighScore_);
    if (ctx.audio) ctx.audio->play(SoundEffect::GAME_OVER);
  }

  void drawMiniPetMascot(IRenderer& r, int16_t cx, int16_t cy) const {
    // Cute reactive mochi-cat face in the left panel
    r.drawRoundRect(cx - 8, cy - 6, 17, 13, 3, Color::ON);
    // Cat ears
    r.drawTriangle(cx - 7, cy - 6, cx - 5, cy - 10, cx - 2, cy - 6, Color::ON);
    r.drawTriangle(cx + 2, cy - 6, cx + 5, cy - 10, cx + 7, cy - 6, Color::ON);

    bool danger = (rows_[0] | rows_[1] | rows_[2] | rows_[3] | rows_[4]) != 0;
    if (happyMs_ > 0) {
      // Happy ^ ^ eyes
      r.drawLine(cx - 5, cy - 1, cx - 4, cy - 2, Color::ON);
      r.drawLine(cx - 4, cy - 2, cx - 3, cy - 1, Color::ON);
      r.drawLine(cx + 3, cy - 1, cx + 4, cy - 2, Color::ON);
      r.drawLine(cx + 4, cy - 2, cx + 5, cy - 1, Color::ON);
      // Big smile
      r.drawLine(cx - 2, cy + 2, cx + 2, cy + 2, Color::ON);
      r.drawPixel(cx - 3, cy + 1, Color::ON);
      r.drawPixel(cx + 3, cy + 1, Color::ON);
    } else if (danger) {
      // Wide worried O O eyes + wavy mouth
      r.drawCircle(cx - 4, cy - 1, 1, Color::ON);
      r.drawCircle(cx + 4, cy - 1, 1, Color::ON);
      r.drawLine(cx - 2, cy + 3, cx + 2, cy + 3, Color::ON);
      // Sweat drop
      r.drawPixel(cx + 10, cy - 4, Color::ON);
      r.drawPixel(cx + 10, cy - 3, Color::ON);
    } else {
      // Focused cute eyes
      r.fillRect(cx - 5, cy - 2, 2, 2, Color::ON);
      r.fillRect(cx + 3, cy - 2, 2, 2, Color::ON);
      r.drawPixel(cx - 1, cy + 2, Color::ON);
      r.drawPixel(cx, cy + 3, Color::ON);
      r.drawPixel(cx + 1, cy + 2, Color::ON);
    }
  }
};

static_assert(sizeof(GameTetris) <= 320, "GameTetris static state exceeds 320 bytes");

} // namespace

IGame* getGame_Tetris() {
  static GameTetris instance;
  return &instance;
}
