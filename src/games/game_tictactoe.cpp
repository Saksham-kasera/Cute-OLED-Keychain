#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "contracts/scene.h"
#include "contracts/nvs_keys.h"

namespace {

constexpr uint8_t kGameId = 15;

// Board cell values
constexpr uint8_t kEmpty = 0;
constexpr uint8_t kMarkX = 1;
constexpr uint8_t kMarkO = 2;

// ESP-NOW packet opcodes (payload[0])
constexpr uint8_t kPktHello    = 0x01;
constexpr uint8_t kPktHelloAck = 0x02;
constexpr uint8_t kPktMove     = 0x03;
constexpr uint8_t kPktMoveAck  = 0x04;

static const uint8_t kWinLines[8][3] = {
  {0, 1, 2}, {3, 4, 5}, {6, 7, 8},
  {0, 3, 6}, {1, 4, 7}, {2, 5, 8},
  {0, 4, 8}, {2, 4, 6}
};

static inline uint32_t readU32LE(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void writeU32LE(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
  p[2] = (uint8_t)((v >> 16) & 0xFF);
  p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static inline void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) ctx.audio->play(fx);
}

static uint8_t checkWinner(const uint8_t b[9], int8_t* outLineIdx = nullptr) {
  for (uint8_t i = 0; i < 8; ++i) {
    const uint8_t a = b[kWinLines[i][0]];
    if (a != kEmpty && a == b[kWinLines[i][1]] && a == b[kWinLines[i][2]]) {
      if (outLineIdx) *outLineIdx = (int8_t)i;
      return a;
    }
  }
  if (outLineIdx) *outLineIdx = -1;
  return kEmpty;
}

static bool isBoardFull(const uint8_t b[9]) {
  for (uint8_t i = 0; i < 9; ++i) {
    if (b[i] == kEmpty) return false;
  }
  return true;
}

static int8_t minimax(uint8_t b[9], uint8_t depth, bool isMax, uint8_t aiMark, uint8_t humMark,
                      int8_t alpha, int8_t beta) {
  const uint8_t w = checkWinner(b);
  if (w == aiMark)  return (int8_t)(10 - depth);
  if (w == humMark) return (int8_t)(depth - 10);
  if (isBoardFull(b)) return 0;

  if (isMax) {
    int8_t best = -20;
    for (uint8_t i = 0; i < 9; ++i) {
      if (b[i] != kEmpty) continue;
      b[i] = aiMark;
      const int8_t val = minimax(b, (uint8_t)(depth + 1), false, aiMark, humMark, alpha, beta);
      b[i] = kEmpty;
      if (val > best) best = val;
      if (best > alpha) alpha = best;
      if (beta <= alpha) break;
    }
    return best;
  } else {
    int8_t best = 20;
    for (uint8_t i = 0; i < 9; ++i) {
      if (b[i] != kEmpty) continue;
      b[i] = humMark;
      const int8_t val = minimax(b, (uint8_t)(depth + 1), true, aiMark, humMark, alpha, beta);
      b[i] = kEmpty;
      if (val < best) best = val;
      if (best < beta) beta = best;
      if (beta <= alpha) break;
    }
    return best;
  }
}

enum class SidePetMood : uint8_t {
  FOCUS = 0,
  THINKING,
  WIN,
  LOSE,
  DRAW
};

static void drawSidePet(IRenderer& r, int16_t cx, int16_t cy, SidePetMood mood, uint32_t animMs) {
  const int16_t rad = 9;
  r.drawTriangle(cx - 8, cy - 6, cx - 7, cy - 13, cx - 2, cy - 8, Color::ON);
  r.drawTriangle(cx + 8, cy - 6, cx + 7, cy - 13, cx + 2, cy - 8, Color::ON);
  r.drawCircle(cx, cy, rad, Color::ON);

  switch (mood) {
    case SidePetMood::THINKING: {
      const int8_t look = ((animMs / 350) & 1) ? 1 : -1;
      r.fillCircle(cx - 3 + look, cy - 2, 1, Color::ON);
      r.fillCircle(cx + 3 + look, cy - 2, 1, Color::ON);
      r.drawLine(cx - 2, cy + 3, cx + 2, cy + 3, Color::ON);
      // Thought bubble dot
      r.drawPixel(cx + 12, cy - 8, Color::ON);
      r.drawCircle(cx + 15, cy - 11, 2, Color::ON);
      break;
    }
    case SidePetMood::WIN:
      r.drawLine(cx - 5, cy - 1, cx - 3, cy - 3, Color::ON);
      r.drawLine(cx - 3, cy - 3, cx - 1, cy - 1, Color::ON);
      r.drawLine(cx + 1, cy - 1, cx + 3, cy - 3, Color::ON);
      r.drawLine(cx + 3, cy - 3, cx + 5, cy - 1, Color::ON);
      r.drawLine(cx - 3, cy + 2, cx, cy + 5, Color::ON);
      r.drawLine(cx, cy + 5, cx + 3, cy + 2, Color::ON);
      break;
    case SidePetMood::LOSE:
      r.drawLine(cx - 5, cy - 3, cx - 2, cy, Color::ON);
      r.drawLine(cx - 2, cy - 3, cx - 5, cy, Color::ON);
      r.drawLine(cx + 2, cy - 3, cx + 5, cy, Color::ON);
      r.drawLine(cx + 5, cy - 3, cx + 2, cy, Color::ON);
      r.drawLine(cx - 3, cy + 4, cx, cy + 2, Color::ON);
      r.drawLine(cx, cy + 2, cx + 3, cy + 4, Color::ON);
      break;
    case SidePetMood::DRAW:
      r.drawLine(cx - 5, cy - 2, cx - 2, cy - 2, Color::ON);
      r.drawLine(cx + 2, cy - 2, cx + 5, cy - 2, Color::ON);
      r.drawLine(cx - 3, cy + 3, cx + 3, cy + 3, Color::ON);
      break;
    case SidePetMood::FOCUS:
    default:
      r.fillCircle(cx - 3, cy - 2, 1, Color::ON);
      r.fillCircle(cx + 3, cy - 2, 1, Color::ON);
      r.drawLine(cx - 2, cy + 3, cx, cy + 4, Color::ON);
      r.drawLine(cx, cy + 4, cx + 2, cy + 3, Color::ON);
      break;
  }
}

class TicTacToeGame final : public IGame {
public:
  uint8_t gameId() const override { return kGameId; }
  const char* name() const override { return "TicTacToe"; }
  uint8_t controlSchemes() const override { return CTRL_TOUCH_2BTN | CTRL_ESPNOW_2P; }
  const char* controlHint() const override { return "L/R:Cell Chord:Place"; }

  void init(SystemContext& ctx, bool twoPlayerMode) override {
    memset(board_, kEmpty, sizeof(board_));
    rngState_ = esp_random() ^ millis() ^ 0x71C7AC0EUL;
    if (rngState_ == 0) rngState_ = 0x336699CCUL;

    prevBest_ = ctx.storage ? ctx.storage->getU32(NvsNs::SCORES, "g15", 0) : 0;

    cursor_ = 4;  // Start on center cell
    myMark_ = kMarkX;
    peerMark_ = kMarkO;
    currentTurnMark_ = kMarkX;
    turnCount_ = 0;
    winner_ = kEmpty;
    winLineIdx_ = -1;
    seq_ = 1;
    lastSentTurn_ = 0xFF;
    lastSentCell_ = 0xFF;
    lastMoveAcked_ = true;
    phaseElapsedMs_ = 0;
    netTxAccumMs_ = 0;
    peerQuietMs_ = 0;
    finished_ = false;
    result_ = {0, 0, false};

    localId_ = nextRand() | 1UL;
    peerId_ = 0;
    twoPlayerActive_ = false;

    if (twoPlayerMode && ctx.espnow) {
      if (!ctx.espnow->isRunning()) {
        ctx.espnow->start();
      }
      if (ctx.espnow->isRunning()) {
        EspNowGamePacket junk;
        while (ctx.espnow->popGamePacket(junk)) {}
        twoPlayerActive_ = true;
        phase_ = Phase::WAIT_PEER;
        sendHello(ctx);
        return;
      }
    }

    phase_ = Phase::MY_TURN;
  }

  void onEvent(SystemContext& ctx, const Event& ev) override {
    if (finished_ || ev.type != EventType::INPUT_GESTURE) return;
    const InputGesture g = ev.data.input.gesture;

    if (phase_ == Phase::WAIT_PEER) {
      if (g == InputGesture::TAP_L || g == InputGesture::LONG_PRESS_L) {
        // Drop to Solo vs Smart AI
        twoPlayerActive_ = false;
        myMark_ = kMarkX;
        peerMark_ = kMarkO;
        currentTurnMark_ = kMarkX;
        phase_ = Phase::MY_TURN;
        phaseElapsedMs_ = 0;
        playFx(ctx, SoundEffect::UI_CLICK);
      }
      return;
    }

    if (phase_ == Phase::PEER_TURN) {
      // Escape hatch if peer vanished for > 15s
      if (peerQuietMs_ >= 15000 && (g == InputGesture::TAP_L || g == InputGesture::LONG_PRESS_L)) {
        winner_ = myMark_;
        enterMatchEnd(ctx);
      }
      return;
    }

    if (phase_ == Phase::SUMMARY) {
      if ((g == InputGesture::TAP_L || g == InputGesture::TAP_R || g == InputGesture::CHORD_BOTH) &&
          phaseElapsedMs_ >= 650) {
        finished_ = true;
        playFx(ctx, SoundEffect::UI_CONFIRM);
      }
      return;
    }

    if (phase_ != Phase::MY_TURN) return;

    if (g == InputGesture::TAP_L || g == InputGesture::SWIPE_R_TO_L) {
      moveCursor(-1);
      playFx(ctx, SoundEffect::UI_CLICK);
    } else if (g == InputGesture::TAP_R || g == InputGesture::SWIPE_L_TO_R) {
      moveCursor(+1);
      playFx(ctx, SoundEffect::UI_CLICK);
    } else if (g == InputGesture::CHORD_BOTH ||
               g == InputGesture::DOUBLE_TAP_L ||
               g == InputGesture::DOUBLE_TAP_R) {
      placeMyMark(ctx);
    }
  }

  void update(SystemContext& ctx, uint32_t dtMs) override {
    if (finished_) return;
    if (dtMs > 200) dtMs = 200;

    phaseElapsedMs_ += dtMs;
    netTxAccumMs_ += dtMs;

    if (twoPlayerActive_) {
      pollEspNow(ctx);
      // Periodically retransmit unacked move until peer confirms or advances turn
      if (!lastMoveAcked_ && lastSentCell_ < 9 && netTxAccumMs_ >= 400 &&
          (phase_ == Phase::PEER_TURN || phase_ == Phase::MATCH_END)) {
        netTxAccumMs_ = 0;
        sendMove(ctx, lastSentTurn_, lastSentCell_, myMark_);
      }
    }

    switch (phase_) {
      case Phase::WAIT_PEER:
        if (netTxAccumMs_ >= 350) {
          netTxAccumMs_ = 0;
          sendHello(ctx);
        }
        break;

      case Phase::MY_TURN:
        break;

      case Phase::AI_THINK:
        if (phaseElapsedMs_ >= 450) {
          const uint8_t move = pickAiMove();
          applyMove(ctx, move, peerMark_);
        }
        break;

      case Phase::PEER_TURN:
        peerQuietMs_ += dtMs;
        break;

      case Phase::MATCH_END:
        if (phaseElapsedMs_ >= 1650) {
          finalizeMatch(ctx);
        }
        break;

      case Phase::SUMMARY:
        if (phaseElapsedMs_ >= 3800) {
          finished_ = true;
        }
        break;
    }
  }

  void draw(SystemContext& ctx, IRenderer& r) override {
    (void)ctx;
    r.clear(Color::OFF);
    const int16_t w = r.width();
    const int16_t h = r.height();

    if (phase_ == Phase::WAIT_PEER) {
      drawSidePet(r, w / 2, h / 2 - 8, SidePetMood::THINKING, phaseElapsedMs_);
      r.drawTextCentered(h - 21, "2P WAIT PEER..", 1);
      r.drawTextCentered(h - 10, "L: Play vs AI", 1);
      return;
    }

    if (phase_ == Phase::SUMMARY) {
      drawSummary(r, w, h);
      return;
    }

    // Dynamic 3x3 board scaled from r.height()
    const int16_t cell = (h - 6) / 3;
    const int16_t bSize = cell * 3;
    const int16_t bx = 4;
    const int16_t by = (h - bSize) / 2;

    // Outer frame + grid dividers
    r.drawRect(bx, by, bSize + 1, bSize + 1, Color::ON);
    r.drawLine(bx + cell, by, bx + cell, by + bSize, Color::ON);
    r.drawLine(bx + cell * 2, by, bx + cell * 2, by + bSize, Color::ON);
    r.drawLine(bx, by + cell, bx + bSize, by + cell, Color::ON);
    r.drawLine(bx, by + cell * 2, bx + bSize, by + cell * 2, Color::ON);

    // Draw cells
    for (uint8_t i = 0; i < 9; ++i) {
      const uint8_t col = i % 3;
      const uint8_t row = i / 3;
      const int16_t cx = bx + col * cell;
      const int16_t cy = by + row * cell;
      const bool isCur = (phase_ == Phase::MY_TURN && i == cursor_);

      if (isCur) {
        // Highlight empty cursor cell with bold blinking corner box
        r.fillRect(cx + 2, cy + 2, cell - 3, cell - 3, Color::ON);
        if (board_[i] == kEmpty) {
          drawMark(r, cx, cy, cell, myMark_, Color::OFF);
        } else {
          drawMark(r, cx, cy, cell, board_[i], Color::OFF);
        }
      } else if (board_[i] != kEmpty) {
        drawMark(r, cx, cy, cell, board_[i], Color::ON);
      }
    }

    // Flashing winning strike-through line
    if (winLineIdx_ >= 0 && (((phaseElapsedMs_ / 160) & 1) == 0)) {
      const uint8_t c0 = kWinLines[winLineIdx_][0];
      const uint8_t c2 = kWinLines[winLineIdx_][2];
      const int16_t x0 = bx + (c0 % 3) * cell + cell / 2;
      const int16_t y0 = by + (c0 / 3) * cell + cell / 2;
      const int16_t x1 = bx + (c2 % 3) * cell + cell / 2;
      const int16_t y1 = by + (c2 / 3) * cell + cell / 2;
      r.drawLine(x0, y0, x1, y1, Color::ON);
      r.drawLine(x0 + 1, y0, x1 + 1, y1, Color::ON);
      r.drawLine(x0, y0 + 1, x1, y1 + 1, Color::ON);
    }

    // Right info panel
    const int16_t px = bx + bSize + 6;
    const int16_t pw = w - px - 2;
    const int16_t pcx = px + pw / 2;

    const char* statusTxt = "";
    SidePetMood mood = SidePetMood::FOCUS;

    if (phase_ == Phase::MY_TURN) {
      statusTxt = (myMark_ == kMarkX) ? "YOU (X)" : "YOU (O)";
      mood = SidePetMood::FOCUS;
    } else if (phase_ == Phase::AI_THINK) {
      statusTxt = "AI...";
      mood = SidePetMood::THINKING;
    } else if (phase_ == Phase::PEER_TURN) {
      statusTxt = (peerQuietMs_ >= 15000) ? "L:END" : "PEER...";
      mood = SidePetMood::THINKING;
    } else if (phase_ == Phase::MATCH_END) {
      if (winner_ == myMark_) {
        statusTxt = "YOU WIN!";
        mood = SidePetMood::WIN;
      } else if (winner_ == peerMark_) {
        statusTxt = twoPlayerActive_ ? "PEER WIN" : "AI WINS";
        mood = SidePetMood::LOSE;
      } else {
        statusTxt = "DRAW!";
        mood = SidePetMood::DRAW;
      }
    }

    r.drawText(px, 3, statusTxt, 1);
    drawSidePet(r, pcx, h / 2 + 2, mood, phaseElapsedMs_);

    if (phase_ == Phase::MY_TURN) {
      r.drawText(px, h - 10, "L+R:Put", 1);
    } else if (twoPlayerActive_) {
      r.drawText(px, h - 10, "2P LINK", 1);
    } else {
      r.drawText(px, h - 10, "VS AI", 1);
    }
  }

  void exit(SystemContext& ctx) override {
    (void)ctx;
  }

  bool isFinished() const override { return finished_; }
  GameScoreResult result() const override { return result_; }

private:
  enum class Phase : uint8_t {
    WAIT_PEER = 0,
    MY_TURN,
    AI_THINK,
    PEER_TURN,
    MATCH_END,
    SUMMARY
  };

  uint32_t nextRand() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
  }

  static void drawMark(IRenderer& r, int16_t cx, int16_t cy, int16_t cell, uint8_t mark, Color c) {
    const int16_t pad = 4;
    const int16_t x0 = cx + pad;
    const int16_t y0 = cy + pad;
    const int16_t x1 = cx + cell - pad;
    const int16_t y1 = cy + cell - pad;
    if (mark == kMarkX) {
      r.drawLine(x0, y0, x1, y1, c);
      r.drawLine(x0 + 1, y0, x1, y1 - 1, c);
      r.drawLine(x1, y0, x0, y1, c);
      r.drawLine(x1 - 1, y0, x0, y1 - 1, c);
    } else if (mark == kMarkO) {
      const int16_t mx = cx + cell / 2;
      const int16_t my = cy + cell / 2;
      const int16_t rad = (cell / 2) - pad;
      r.drawCircle(mx, my, rad, c);
      if (rad > 2) r.drawCircle(mx, my, rad - 1, c);
    }
  }

  void moveCursor(int8_t delta) {
    for (uint8_t tries = 0; tries < 9; ++tries) {
      cursor_ = (uint8_t)((cursor_ + 9 + delta) % 9);
      if (board_[cursor_] == kEmpty) return;
    }
  }

  void snapCursorToEmpty() {
    if (board_[cursor_] == kEmpty) return;
    for (uint8_t i = 0; i < 9; ++i) {
      if (board_[i] == kEmpty) {
        cursor_ = i;
        return;
      }
    }
  }

  void placeMyMark(SystemContext& ctx) {
    if (board_[cursor_] != kEmpty) {
      playFx(ctx, SoundEffect::UI_BACK);
      return;
    }
    const uint8_t moveTurn = turnCount_;
    const uint8_t cell = cursor_;
    applyMove(ctx, cell, myMark_);

    if (twoPlayerActive_) {
      lastSentTurn_ = moveTurn;
      lastSentCell_ = cell;
      lastMoveAcked_ = false;
      netTxAccumMs_ = 0;
      sendMove(ctx, moveTurn, cell, myMark_);
    }
  }

  void applyMove(SystemContext& ctx, uint8_t cell, uint8_t mark) {
    if (cell >= 9 || board_[cell] != kEmpty) return;
    board_[cell] = mark;
    turnCount_++;
    playFx(ctx, (mark == myMark_) ? SoundEffect::UI_CONFIRM : SoundEffect::UI_CLICK);

    int8_t line = -1;
    const uint8_t w = checkWinner(board_, &line);
    if (w != kEmpty) {
      winner_ = w;
      winLineIdx_ = line;
      enterMatchEnd(ctx);
      return;
    }
    if (isBoardFull(board_)) {
      winner_ = kEmpty;
      winLineIdx_ = -1;
      enterMatchEnd(ctx);
      return;
    }

    currentTurnMark_ = (mark == kMarkX) ? kMarkO : kMarkX;
    if (currentTurnMark_ == myMark_) {
      snapCursorToEmpty();
      phase_ = Phase::MY_TURN;
      phaseElapsedMs_ = 0;
    } else if (twoPlayerActive_) {
      phase_ = Phase::PEER_TURN;
      phaseElapsedMs_ = 0;
      peerQuietMs_ = 0;
    } else {
      phase_ = Phase::AI_THINK;
      phaseElapsedMs_ = 0;
    }
  }

  uint8_t pickAiMove() {
    // Opening variety on AI's first move (turnCount_ == 1):
    // 20% playful non-center corner response so sharp players can occasionally win,
    // 80% optimal minimax with random tie-breaking across equally optimal moves!
    if (turnCount_ == 1 && (nextRand() % 5U) == 0U) {
      static const uint8_t kCorners[4] = {0, 2, 6, 8};
      uint8_t openCorners[4];
      uint8_t cnt = 0;
      for (uint8_t i = 0; i < 4; ++i) {
        if (board_[kCorners[i]] == kEmpty) openCorners[cnt++] = kCorners[i];
      }
      if (cnt > 0) {
        return openCorners[nextRand() % cnt];
      }
    }

    int8_t bestScore = -20;
    uint8_t bestMoves[9];
    uint8_t bestCount = 0;

    for (uint8_t i = 0; i < 9; ++i) {
      if (board_[i] != kEmpty) continue;
      board_[i] = peerMark_;
      const int8_t val = minimax(board_, 0, false, peerMark_, myMark_, -20, 20);
      board_[i] = kEmpty;

      if (val > bestScore) {
        bestScore = val;
        bestMoves[0] = i;
        bestCount = 1;
      } else if (val == bestScore && bestCount < 9) {
        bestMoves[bestCount++] = i;
      }
    }

    if (bestCount == 0) return 0;
    return bestMoves[nextRand() % bestCount];
  }

  void enterMatchEnd(SystemContext& ctx) {
    phase_ = Phase::MATCH_END;
    phaseElapsedMs_ = 0;
    if (winner_ == myMark_)      playFx(ctx, SoundEffect::GAME_WIN);
    else if (winner_ == peerMark_) playFx(ctx, SoundEffect::GAME_OVER);
    else                         playFx(ctx, SoundEffect::GAME_SCORE);
  }

  void finalizeMatch(SystemContext& ctx) {
    (void)ctx;
    uint8_t emptyCells = 0;
    for (uint8_t i = 0; i < 9; ++i) {
      if (board_[i] == kEmpty) emptyCells++;
    }

    uint32_t score = 0;
    uint16_t coins = 0;
    if (winner_ == myMark_) {
      score = (twoPlayerActive_ ? 1200UL : 1000UL) + (uint32_t)emptyCells * 100UL;
      coins = twoPlayerActive_ ? 30 : 25;
    } else if (winner_ == kEmpty) {
      score = 400UL;
      coins = 10;
    } else {
      score = 100UL;
      coins = 4;
    }

    result_.score = score;
    result_.coinsEarned = coins;
    result_.isNewHighScore = (score > prevBest_ && score > 0);
    phase_ = Phase::SUMMARY;
    phaseElapsedMs_ = 0;
  }

  void drawSummary(IRenderer& r, int16_t w, int16_t h) const {
    (void)w;
    SidePetMood mood = SidePetMood::DRAW;
    const char* title = "DRAW GAME!";
    if (winner_ == myMark_) {
      mood = SidePetMood::WIN;
      title = result_.isNewHighScore ? "NEW BEST WIN!" : "VICTORY!";
    } else if (winner_ == peerMark_) {
      mood = SidePetMood::LOSE;
      title = twoPlayerActive_ ? "PEER WINS!" : "AI WINS!";
    }

    drawSidePet(r, 20, h / 2 + 2, mood, phaseElapsedMs_);
    char b2[22], b3[22];
    snprintf(b2, sizeof(b2), "SCORE: %lu", (unsigned long)result_.score);
    snprintf(b3, sizeof(b3), "COINS: +%u", (unsigned)result_.coinsEarned);
    r.drawText(38, 12, title, 1);
    r.drawText(38, 28, b2, 1);
    r.drawText(38, 42, b3, 1);
  }

  void sendHello(SystemContext& ctx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktHello;
    writeU32LE(&pkt.payload[1], localId_);
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendHelloAck(SystemContext& ctx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktHelloAck;
    writeU32LE(&pkt.payload[1], localId_);
    writeU32LE(&pkt.payload[5], peerId_);
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendMove(SystemContext& ctx, uint8_t turnIdx, uint8_t cell, uint8_t mark) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktMove;
    pkt.payload[1] = turnIdx;
    pkt.payload[2] = cell;
    pkt.payload[3] = mark;
    ctx.espnow->sendGamePacket(pkt);
  }

  void sendMoveAck(SystemContext& ctx, uint8_t turnIdx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    pkt.gameId = kGameId;
    pkt.seq = seq_++;
    pkt.payload[0] = kPktMoveAck;
    pkt.payload[1] = turnIdx;
    ctx.espnow->sendGamePacket(pkt);
  }

  void start2PMatch(SystemContext& ctx, uint32_t pid) {
    peerId_ = pid;
    const bool iAmX = (localId_ > peerId_);
    myMark_ = iAmX ? kMarkX : kMarkO;
    peerMark_ = iAmX ? kMarkO : kMarkX;
    currentTurnMark_ = kMarkX;
    phase_ = iAmX ? Phase::MY_TURN : Phase::PEER_TURN;
    phaseElapsedMs_ = 0;
    peerQuietMs_ = 0;
    sendHelloAck(ctx);
    playFx(ctx, SoundEffect::UI_CONFIRM);
  }

  void pollEspNow(SystemContext& ctx) {
    if (!ctx.espnow) return;
    EspNowGamePacket pkt{};
    while (ctx.espnow->popGamePacket(pkt)) {
      if (pkt.gameId != kGameId) continue;
      const uint8_t op = pkt.payload[0];

      if (op == kPktHello || op == kPktHelloAck) {
        const uint32_t pid = readU32LE(&pkt.payload[1]);
        if (pid == 0) continue;
        if (pid == localId_) {
          localId_ = nextRand() | 1UL;
          sendHello(ctx);
          continue;
        }
        if (phase_ == Phase::WAIT_PEER) {
          start2PMatch(ctx, pid);
        } else if (op == kPktHello && pid == peerId_) {
          // Peer missed our ack; re-send it
          sendHelloAck(ctx);
        }
      } else if (op == kPktMove) {
        const uint8_t turnIdx = pkt.payload[1];
        const uint8_t cell = pkt.payload[2];
        const uint8_t mark = pkt.payload[3];
        sendMoveAck(ctx, turnIdx);
        peerQuietMs_ = 0;
        if (phase_ == Phase::PEER_TURN && turnIdx == turnCount_ && mark == peerMark_ && cell < 9) {
          lastMoveAcked_ = true;
          applyMove(ctx, cell, peerMark_);
        }
      } else if (op == kPktMoveAck) {
        const uint8_t turnIdx = pkt.payload[1];
        if (turnIdx == lastSentTurn_) {
          lastMoveAcked_ = true;
        }
      }
    }
  }

  uint32_t rngState_ = 1;
  uint32_t prevBest_ = 0;
  uint32_t phaseElapsedMs_ = 0;
  uint32_t netTxAccumMs_ = 0;
  uint32_t peerQuietMs_ = 0;
  uint32_t localId_ = 1;
  uint32_t peerId_ = 0;

  GameScoreResult result_{0, 0, false};

  uint8_t board_[9]{};
  Phase phase_ = Phase::MY_TURN;
  uint8_t cursor_ = 4;
  uint8_t myMark_ = kMarkX;
  uint8_t peerMark_ = kMarkO;
  uint8_t currentTurnMark_ = kMarkX;
  uint8_t turnCount_ = 0;
  uint8_t winner_ = kEmpty;
  int8_t winLineIdx_ = -1;
  uint8_t seq_ = 1;
  uint8_t lastSentTurn_ = 0xFF;
  uint8_t lastSentCell_ = 0xFF;
  bool lastMoveAcked_ = true;
  bool twoPlayerActive_ = false;
  bool finished_ = false;
};

static_assert(sizeof(TicTacToeGame) <= 320, "TicTacToeGame exceeds 320B state budget");

static TicTacToeGame s_gameTicTacToe;

}  // namespace

IGame* getGame_TicTacToe() {
  return &s_gameTicTacToe;
}
