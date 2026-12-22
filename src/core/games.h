// The three games. All state is statically sized: nothing here allocates.
#pragma once

#include "app.h"

namespace pc {

inline int dirDx(int d) { return d == DIR_RIGHT ? 1 : d == DIR_LEFT ? -1 : 0; }
inline int dirDy(int d) { return d == DIR_DOWN ? 1 : d == DIR_UP ? -1 : 0; }
inline int dirOpp(int d) { return (d + 2) & 3; }
inline int dirLeft(int d) { return (d + 3) & 3; }
inline int dirRight(int d) { return (d + 1) & 3; }

// ---------------------------------------------------------------------------
// Snake: everyone at once on a wrap-around field. Eat to grow and score,
// make others crash into you for a bonus, respawn after dying.
// ---------------------------------------------------------------------------
class SnakeGame : public Game {
 public:
  static constexpr int BOTS = 4;
  static constexpr int ENTS = MAX_PLAYERS + BOTS;
  static constexpr int MAXLEN = 240;
  static constexpr uint32_t ROUND_MS = 120000;
  static constexpr uint32_t STEP_MS = 85;

  void start(App &a, uint32_t now, bool demo) override;
  void tick(App &a, uint32_t now) override;
  void render(App &a, Frame &f, uint32_t now) override;
  bool done(uint32_t now) const override { return !demo_ && now >= endAt_; }
  void onDir(App &a, int slot, int dir) override;
  void onJoin(App &a, int slot, uint32_t now) override;
  void onLeave(App &a, int slot, uint32_t now) override;
  void fillState(App &a, int slot, uint8_t *st, uint32_t now) override;

  // Test hooks.
  int aliveCount() const;
  bool selfCheck() const;

 private:
  enum : uint8_t { FOOD = 200, REMAINS = 201 };
  struct Ent {
    bool in;
    bool alive;
    uint8_t dir;
    uint8_t q[2];
    uint8_t qn;
    uint8_t grow;
    uint16_t head;  // ring index of the head in body[]
    uint16_t len;
    uint32_t respawnAt;
    uint32_t spawnedAt;
    uint16_t target;  // bots: food cell being chased
    uint16_t body[MAXLEN];
  };
  struct Remain {
    uint16_t cell;
    uint32_t expire;
  };

  uint16_t seg(const Ent &e, int i) const {
    return e.body[(e.head + MAXLEN - i) % MAXLEN];
  }
  static uint16_t step(uint16_t cell, int dir);
  static int torusDist(uint16_t a, uint16_t b);
  bool isSnake(uint16_t cell) const { return grid_[cell] >= 1 && grid_[cell] <= ENTS; }
  void stepAll(App &a, uint32_t now);
  bool spawn(App &a, int i, uint32_t now);
  void kill(App &a, int i, int killer, uint32_t now);
  void botThink(App &a, int i);
  int flood(uint16_t from, int limit);
  void addRemain(uint16_t cell, uint32_t now);
  RGB colourOf(int i) const;

  Ent ents_[ENTS];
  uint8_t grid_[CELLS];
  Remain remains_[160];
  int nRemains_ = 0;
  int nFood_ = 0;
  bool demo_ = false;
  uint32_t endAt_ = 0;
  uint32_t nextStep_ = 0;
  // flood-fill scratch
  uint16_t stamp_[CELLS];
  uint16_t stampGen_ = 0;
  uint16_t queue_[64];
};

// ---------------------------------------------------------------------------
// Tron: light cycles, walls are deadly, last one riding wins the round.
// ---------------------------------------------------------------------------
class TronGame : public Game {
 public:
  static constexpr int BOTS = 3;
  static constexpr int ENTS = MAX_PLAYERS + BOTS;
  static constexpr int ROUNDS = 5;
  enum : uint8_t { PH_COUNT = 0, PH_RACE = 1, PH_OVER = 2 };

  void start(App &a, uint32_t now, bool demo) override;
  void tick(App &a, uint32_t now) override;
  void render(App &a, Frame &f, uint32_t now) override;
  bool done(uint32_t) const override { return finished_; }
  void onDir(App &a, int slot, int dir) override;
  void onLeave(App &a, int slot, uint32_t now) override;
  void fillState(App &a, int slot, uint8_t *st, uint32_t now) override;

  int aliveCount() const;
  uint8_t phase() const { return phase_; }

 private:
  struct Ent {
    bool in;  // riding this round
    bool alive;
    uint8_t dir;
    uint8_t q[2];
    uint8_t qn;
    uint16_t pos;
    uint32_t diedAt;
  };

  void startRound(App &a, uint32_t now);
  void stepAll(App &a, uint32_t now);
  void kill(App &a, int i, uint32_t now);
  void botThink(App &a, int i);
  int flood(uint16_t from, int limit);
  bool freeCell(int x, int y) const {
    return (unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H && grid_[y * W + x] == 0;
  }
  RGB colourOf(int i) const;

  Ent ents_[ENTS];
  uint8_t grid_[CELLS];
  uint8_t phase_ = PH_COUNT;
  uint32_t phaseUntil_ = 0;
  uint32_t raceStart_ = 0;
  uint32_t nextStep_ = 0;
  uint8_t round_ = 0;
  uint8_t lastCount_ = 0;
  int8_t roundWinner_ = -1;
  bool finished_ = false;
  bool humansAtStart_ = false;
  uint16_t stamp_[CELLS];
  uint16_t stampGen_ = 0;
  uint16_t queue_[256];
};

// ---------------------------------------------------------------------------
// Paint: one shared 64x32 canvas, everybody draws at once. The canvas
// survives switching games (but not a power cycle).
// ---------------------------------------------------------------------------
class PaintGame : public Game {
 public:
  static constexpr uint32_t IDLE_EXIT_MS = 120000;

  void init();  // once at boot: clear canvas, draw the hint
  void start(App &a, uint32_t now, bool demo) override;
  void tick(App &a, uint32_t now) override;
  void render(App &a, Frame &f, uint32_t now) override;
  bool done(uint32_t now) const override { return now - lastActivity_ > IDLE_EXIT_MS; }
  void onJoin(App &a, int slot, uint32_t now) override;

  // Returns how many of the pixels were accepted.
  int onPixels(App &a, int slot, const uint8_t *xyc, int n, uint32_t now);
  void sendSnapshot(App &a, int slot);
  uint8_t at(int x, int y) const { return canvas_[y * W + x]; }

 private:
  struct Delta {
    uint8_t x, y, c;
  };
  void flush(App &a);

  uint8_t canvas_[CELLS];
  uint8_t flash_[CELLS];  // frames of "just painted" sparkle left
  int32_t ink_[MAX_PLAYERS];  // milli-pixels
  uint32_t lastInkMs_ = 0;
  uint32_t lastActivity_ = 0;
  uint32_t lastFlush_ = 0;
  uint32_t lastFade_ = 0;
  Delta pending_[256];
  int nPending_ = 0;
};

}  // namespace pc
