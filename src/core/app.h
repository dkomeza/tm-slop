// The console itself: players, lobby, voting and the three games. Pure C++
// with no hardware or network dependencies; the network layer feeds it
// events and it renders into a Frame.
//
// Threading: every public method must be called with the same lock held.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gfx.h"
#include "proto.h"

namespace pc {

// Implemented by the network layer. `conn` is an opaque connection handle;
// its low 8 bits are the connection slot (< MAX_CONNS).
class Outbox {
 public:
  virtual void send(uint32_t conn, const uint8_t *data, size_t len) = 0;
  virtual void kick(uint32_t conn) = 0;  // flush, then close

 protected:
  ~Outbox() {}
};

enum class Button : uint8_t { Encoder, Sw1 };

extern const RGB PLAYER_COLOURS[MAX_PLAYERS];
extern const char *const PLAYER_NAMES[MAX_PLAYERS];
extern const RGB PAINT_PALETTE[PAINT_COLOURS];
extern const char *const GAME_NAMES[GAME_COUNT];

class App;

class Game {
 public:
  virtual void start(App &a, uint32_t now, bool demo) = 0;
  virtual void tick(App &a, uint32_t now) = 0;
  virtual void render(App &a, Frame &f, uint32_t now) = 0;
  virtual bool done(uint32_t now) const = 0;
  virtual void onDir(App &, int /*slot*/, int /*dir*/) {}
  virtual void onJoin(App &, int /*slot*/, uint32_t /*now*/) {}
  virtual void onLeave(App &, int /*slot*/, uint32_t /*now*/) {}
  // Fill the game-specific bytes of a player's S_STATE message.
  virtual void fillState(App &, int /*slot*/, uint8_t * /*st*/, uint32_t /*now*/) {}

 protected:
  ~Game() {}
};

struct AppConfig {
  const char *ssid = "PARTY";
  // How many players one IP address may hold. 1 on the console (one phone,
  // one player, and it lets a phone that lost its token get its player
  // back). 0 = unlimited, used by the simulator where every client is
  // 127.0.0.1.
  uint8_t maxPlayersPerIp = 1;
  bool showQr = true;
};

class App {
 public:
  void begin(uint32_t seed, Outbox *out, const AppConfig &cfg);

  // Network events.
  void onOpen(uint32_t conn, uint32_t ip);
  void onMessage(uint32_t conn, const uint8_t *p, size_t n);
  void onClose(uint32_t conn);

  // Board buttons.
  void button(Button b);

  void tick(uint32_t now);
  void render(Frame &f);

  // ---- services for games -------------------------------------------------
  uint32_t rnd();
  uint32_t rnd(uint32_t n) { return n ? rnd() % n : 0; }
  bool online(int slot) const { return players_[slot].used && players_[slot].online; }
  int onlineCount() const;
  void addScore(int slot, int n);
  uint16_t score(int slot) const { return players_[slot].score; }
  void event(int slot, uint8_t kind, uint8_t arg = 0);
  void sendTo(int slot, const uint8_t *data, size_t len);
  void broadcast(const uint8_t *data, size_t len);

  // ---- introspection (simulator / tests) ----------------------------------
  uint8_t mode() const { return mode_; }
  uint8_t gameId() const { return gameId_; }
  bool playerUsed(int slot) const { return players_[slot].used; }
  int waitingCount() const;
  bool selfCheck() const;  // internal consistency, for the soak test

 private:
  struct Player {
    bool used;
    bool online;
    uint32_t conn;
    uint32_t ip;
    uint32_t token;
    uint32_t offlineSince;
    int8_t vote;
    bool exitVote;
    uint16_t score;
    uint32_t lastStateMs;
    uint8_t lastState[ST_LEN];
  };
  struct Client {
    uint32_t conn;  // 0 = unused
    uint32_t ip;
    uint32_t openedMs;
    uint32_t queueSeq;
    int8_t slot;
    bool hello;
    bool queued;
  };

  Client *clientFor(uint32_t conn);
  void handleHello(Client &c, uint8_t ver, uint32_t token);
  void bind(Client &c, int slot);
  int findEvictableGhost(uint32_t minOfflineMs) const;
  void freePlayer(int slot);
  void promoteQueue();
  void sendFull(Client &c);

  void startGame(uint8_t g);
  void endGame();
  void enterLobby();
  void tickLobby();
  void sendStates(bool force);
  void sendScores();
  void buildState(int slot, uint8_t *st);
  int rankOf(int slot) const;
  int exitNeeded() const;
  int exitVotes() const;
  int8_t leadingGame() const;

  void renderLobby(Frame &f);
  void renderAttractJoin(Frame &f);
  void renderResults(Frame &f);
  void drawQr(Frame &f, int ox, int oy);
  void drawJoinBadge(Frame &f);

  Outbox *out_ = nullptr;
  AppConfig cfg_;
  uint32_t rng_ = 1;
  uint32_t now_ = 0;

  Player players_[MAX_PLAYERS];
  Client clients_[MAX_CONNS];
  uint32_t queueSeq_ = 0;

  uint8_t mode_ = MODE_LOBBY;
  uint8_t gameId_ = GAME_SNAKE;
  Game *game_ = nullptr;
  uint8_t lastGame_ = GAME_TRON;  // so the first auto-start is snake
  uint32_t modeSince_ = 0;
  uint32_t lobbyDeadline_ = 0;  // 0 = no countdown running
  int8_t hostPick_ = -1;
  uint32_t hostPickAt_ = 0;
  uint32_t resultsUntil_ = 0;
  int8_t winner_ = -1;
  uint32_t emptySince_ = 0;
  uint32_t lastScoresMs_ = 0;
  bool demo_ = false;  // attract mode: bots playing snake
  uint32_t attractFlipAt_ = 0;

  // QR code for joining the Wi-Fi, generated once from the SSID.
  uint8_t qr_[32][4];  // up to 29x29 modules, bit-packed rows
  int qrSize_ = 0;
};

}  // namespace pc
