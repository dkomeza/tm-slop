#include "app.h"

#include <stdio.h>
#include <string.h>

#include "../third_party/qrcodegen/qrcodegen.h"
#include "games.h"

namespace pc {

const RGB PLAYER_COLOURS[MAX_PLAYERS] = {
    {255, 30, 30},  {30, 90, 255},  {30, 230, 50}, {255, 210, 0},
    {255, 50, 180}, {0, 220, 220}, {255, 110, 0}, {230, 230, 230}};
const char *const PLAYER_NAMES[MAX_PLAYERS] = {"RED",  "BLUE", "GREEN",  "YELLOW",
                                               "PINK", "CYAN", "ORANGE", "WHITE"};
const char *const GAME_NAMES[GAME_COUNT] = {"SNAKE", "PAINT", "TRON"};

// One console per process: the games are big, so they live in .bss rather
// than inside App.
static SnakeGame g_snake;
static PaintGame g_paint;
static TronGame g_tron;

static constexpr uint32_t HELLO_TIMEOUT_MS = 4000;
static constexpr uint32_t GHOST_KEEP_MS = 5 * 60 * 1000;  // slot kept for a phone that dropped
static constexpr uint32_t GHOST_EVICT_MS = 20000;         // ...unless someone else is waiting
static constexpr uint32_t VOTE_COUNTDOWN_MS = 12000;
static constexpr uint32_t VOTE_ALL_IN_MS = 3000;
static constexpr uint32_t LOBBY_AUTOSTART_MS = 45000;
static constexpr uint32_t RESULTS_MS = 9000;
static constexpr uint32_t EMPTY_EXIT_MS = 20000;
static constexpr uint32_t HOST_PICK_MS = 20000;

static Game *gameFor(uint8_t id) {
  switch (id) {
    case GAME_SNAKE: return &g_snake;
    case GAME_PAINT: return &g_paint;
    default: return &g_tron;
  }
}

// ---------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------

void App::begin(uint32_t seed, Outbox *out, const AppConfig &cfg) {
  out_ = out;
  cfg_ = cfg;
  rng_ = seed ? seed : 0x1234567u;
  now_ = 0;
  memset(players_, 0, sizeof(players_));
  memset(clients_, 0, sizeof(clients_));
  mode_ = MODE_LOBBY;
  game_ = nullptr;
  demo_ = false;
  attractFlipAt_ = 0;
  hostPick_ = -1;
  winner_ = -1;
  lobbyDeadline_ = 0;
  g_paint.init();

  // Wi-Fi join QR code. Version 2 (25x25 modules) is the largest that keeps
  // a 3 pixel quiet zone on a 32 pixel tall panel at one LED per module.
  qrSize_ = 0;
  memset(qr_, 0, sizeof(qr_));
  if (cfg_.showQr) {
    char text[64];
    size_t n = (size_t)snprintf(text, sizeof(text), "WIFI:T:nopass;S:");
    for (const char *s = cfg_.ssid; *s && n + 4 < sizeof(text); s++) {
      if (*s == '\\' || *s == ';' || *s == ',' || *s == ':' || *s == '"') text[n++] = '\\';
      text[n++] = *s;
    }
    text[n++] = ';';
    text[n++] = ';';
    text[n] = 0;
    uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(2)];
    uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(2)];
    bool ok = qrcodegen_encodeText(text, tmp, code, qrcodegen_Ecc_MEDIUM, 1, 2,
                                   qrcodegen_Mask_AUTO, true);
    if (!ok)
      ok = qrcodegen_encodeText(text, tmp, code, qrcodegen_Ecc_LOW, 1, 2,
                                qrcodegen_Mask_AUTO, true);
    if (ok) {
      qrSize_ = qrcodegen_getSize(code);
      for (int y = 0; y < qrSize_; y++)
        for (int x = 0; x < qrSize_; x++)
          if (qrcodegen_getModule(code, x, y)) qr_[y][x >> 3] |= (uint8_t)(1u << (x & 7));
    }
  }
}

uint32_t App::rnd() {
  uint32_t x = rng_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng_ = x ? x : 0x9E3779B9u;
  return rng_;
}

// ---------------------------------------------------------------------------
// players and connections
// ---------------------------------------------------------------------------

int App::onlineCount() const {
  int n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) n += (players_[i].used && players_[i].online) ? 1 : 0;
  return n;
}

int App::waitingCount() const {
  int n = 0;
  for (int i = 0; i < MAX_CONNS; i++) n += (clients_[i].conn && clients_[i].queued) ? 1 : 0;
  return n;
}

bool App::selfCheck() const {
  if (onlineCount() > MAX_PLAYERS) return false;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    const Player &p = players_[i];
    if (!p.used) continue;
    if (p.online) {
      uint32_t idx = p.conn & 0xFF;
      if (idx >= (uint32_t)MAX_CONNS || clients_[idx].conn != p.conn || clients_[idx].slot != i)
        return false;
    }
    for (int j = i + 1; j < MAX_PLAYERS; j++)
      if (players_[j].used && players_[j].token == p.token) return false;
  }
  for (int i = 0; i < MAX_CONNS; i++) {
    const Client &c = clients_[i];
    if (!c.conn || c.slot < 0) continue;
    if (c.slot >= MAX_PLAYERS || !players_[c.slot].used || players_[c.slot].conn != c.conn)
      return false;
  }
  if (mode_ == MODE_GAME && !game_) return false;
  if ((mode_ == MODE_GAME && gameId_ == GAME_SNAKE) || (mode_ == MODE_LOBBY && demo_))
    return g_snake.selfCheck();
  return true;
}

App::Client *App::clientFor(uint32_t conn) {
  uint32_t idx = conn & 0xFF;
  if (!conn || idx >= (uint32_t)MAX_CONNS) return nullptr;
  return clients_[idx].conn == conn ? &clients_[idx] : nullptr;
}

void App::onOpen(uint32_t conn, uint32_t ip) {
  uint32_t idx = conn & 0xFF;
  if (!conn || idx >= (uint32_t)MAX_CONNS) return;
  if (clients_[idx].conn) onClose(clients_[idx].conn);  // should not happen
  Client &c = clients_[idx];
  memset(&c, 0, sizeof(c));
  c.conn = conn;
  c.ip = ip;
  c.openedMs = now_;
  c.slot = -1;
}

void App::onClose(uint32_t conn) {
  Client *c = clientFor(conn);
  if (!c) return;
  int slot = c->slot;
  memset(c, 0, sizeof(*c));
  c->slot = -1;
  if (slot >= 0 && players_[slot].used && players_[slot].online && players_[slot].conn == conn) {
    Player &p = players_[slot];
    p.online = false;
    p.conn = 0;
    p.offlineSince = now_;
    p.vote = -1;
    p.exitVote = false;
    if (mode_ == MODE_GAME && game_) game_->onLeave(*this, slot, now_);
  }
  promoteQueue();
}

void App::freePlayer(int slot) { memset(&players_[slot], 0, sizeof(players_[slot])); }

int App::findEvictableGhost(uint32_t minOfflineMs) const {
  int best = -1;
  uint32_t bestAge = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    const Player &p = players_[i];
    if (!p.used || p.online) continue;
    uint32_t age = now_ - p.offlineSince;
    if (age >= minOfflineMs && (best < 0 || age > bestAge)) {
      best = i;
      bestAge = age;
    }
  }
  return best;
}

void App::sendFull(Client &c) {
  uint8_t pos = 1;
  for (int i = 0; i < MAX_CONNS; i++)
    if (clients_[i].conn && clients_[i].queued && clients_[i].queueSeq < c.queueSeq) pos++;
  uint8_t msg[2] = {S_FULL, pos};
  out_->send(c.conn, msg, sizeof(msg));
}

void App::handleHello(Client &c, uint8_t, uint32_t token) {
  if (c.hello) return;
  c.hello = true;
  rng_ ^= now_ * 2654435761u + c.ip;
  rnd();

  int slot = -1;
  if (token) {
    for (int i = 0; i < MAX_PLAYERS; i++)
      if (players_[i].used && players_[i].token == token) slot = i;
  }
  if (slot < 0 && cfg_.maxPlayersPerIp > 0) {
    // No (valid) token. If this address already has its share of players it
    // is the same phone coming back - e.g. a captive-portal sheet that has
    // no storage - so hand it its player back instead of a second one.
    int count = 0, pick = -1;
    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (!players_[i].used || players_[i].ip != c.ip) continue;
      count++;
      if (pick < 0 || !players_[i].online) pick = i;
    }
    if (count >= cfg_.maxPlayersPerIp) slot = pick;
  }
  if (slot < 0) {
    for (int i = 0; i < MAX_PLAYERS && slot < 0; i++)
      if (!players_[i].used) slot = i;
  }
  if (slot < 0) {
    slot = findEvictableGhost(GHOST_EVICT_MS);
    if (slot >= 0) freePlayer(slot);
  }
  if (slot < 0) {
    c.queued = true;
    c.queueSeq = ++queueSeq_;
    sendFull(c);
    return;
  }
  bind(c, slot);
}

void App::bind(Client &c, int slot) {
  Player &p = players_[slot];
  bool wasOnline = p.used && p.online;
  if (wasOnline && p.conn != c.conn) {
    // Same player on a new connection: retire the old one.
    Client *old = clientFor(p.conn);
    if (old) old->slot = -1;
    uint8_t msg[1] = {S_REPLACED};
    out_->send(p.conn, msg, 1);
    out_->kick(p.conn);
  }
  if (!p.used) {
    memset(&p, 0, sizeof(p));
    p.used = true;
    p.vote = -1;
    do {
      p.token = rnd();
      for (int i = 0; i < MAX_PLAYERS; i++)
        if (i != slot && players_[i].used && players_[i].token == p.token) p.token = 0;
    } while (p.token == 0);
  }
  p.online = true;
  p.conn = c.conn;
  p.ip = c.ip;
  p.lastStateMs = 0;
  memset(p.lastState, 0xFF, sizeof(p.lastState));
  c.slot = (int8_t)slot;
  c.queued = false;

  const RGB col = PLAYER_COLOURS[slot];
  uint8_t msg[11] = {S_WELCOME,
                     PROTO_VERSION,
                     (uint8_t)slot,
                     col.r,
                     col.g,
                     col.b,
                     (uint8_t)p.token,
                     (uint8_t)(p.token >> 8),
                     (uint8_t)(p.token >> 16),
                     (uint8_t)(p.token >> 24),
                     (uint8_t)MAX_PLAYERS};
  out_->send(c.conn, msg, sizeof(msg));

  if (mode_ == MODE_GAME && game_) {
    if (!wasOnline) game_->onJoin(*this, slot, now_);
    if (gameId_ == GAME_PAINT) g_paint.sendSnapshot(*this, slot);
  }
  uint8_t st[ST_LEN];
  buildState(slot, st);
  memcpy(p.lastState, st, ST_LEN);
  p.lastStateMs = now_;
  out_->send(c.conn, st, ST_LEN);
  if (mode_ != MODE_LOBBY) sendScores();
}

void App::promoteQueue() {
  for (;;) {
    Client *next = nullptr;
    for (int i = 0; i < MAX_CONNS; i++) {
      Client &c = clients_[i];
      if (c.conn && c.queued && (!next || c.queueSeq < next->queueSeq)) next = &c;
    }
    if (!next) return;
    int slot = -1;
    for (int i = 0; i < MAX_PLAYERS && slot < 0; i++)
      if (!players_[i].used) slot = i;
    if (slot < 0) {
      slot = findEvictableGhost(GHOST_EVICT_MS);
      if (slot >= 0) freePlayer(slot);
    }
    if (slot < 0) return;
    bind(*next, slot);
  }
}

void App::onMessage(uint32_t conn, const uint8_t *p, size_t n) {
  Client *c = clientFor(conn);
  if (!c || n < 1 || n > (size_t)MAX_CLIENT_MSG) return;
  switch (p[0]) {
    case C_HELLO:
      if (n != 6) return;
      handleHello(*c, p[1],
                  (uint32_t)p[2] | ((uint32_t)p[3] << 8) | ((uint32_t)p[4] << 16) |
                      ((uint32_t)p[5] << 24));
      return;
    case C_PING: {
      if (n != 3) return;
      uint8_t msg[3] = {S_PONG, p[1], p[2]};
      out_->send(conn, msg, sizeof(msg));
      return;
    }
    default:
      break;
  }
  // Everything else needs a bound, live player.
  int slot = c->slot;
  if (slot < 0 || !players_[slot].used || players_[slot].conn != conn) return;
  Player &pl = players_[slot];
  switch (p[0]) {
    case C_DIR:
      if (n != 2 || p[1] > 3) return;
      if (mode_ == MODE_GAME && game_) game_->onDir(*this, slot, p[1]);
      return;
    case C_VOTE:
      if (n != 2 || p[1] >= GAME_COUNT) return;
      if (mode_ == MODE_LOBBY) pl.vote = (int8_t)p[1];
      return;
    case C_EXIT:
      if (n != 2) return;
      if (mode_ == MODE_GAME) pl.exitVote = p[1] != 0;
      return;
    case C_PIX: {
      if (n < 5) return;
      int cnt = p[1];
      if (cnt < 1 || cnt > MAX_PIX_PER_MSG || n != (size_t)(2 + 3 * cnt)) return;
      if (mode_ == MODE_GAME && gameId_ == GAME_PAINT) g_paint.onPixels(*this, slot, p + 2, cnt, now_);
      return;
    }
    default:
      return;
  }
}

void App::addScore(int slot, int n) {
  if (slot < 0 || slot >= MAX_PLAYERS || !players_[slot].used) return;
  uint32_t s = (uint32_t)players_[slot].score + (uint32_t)n;
  players_[slot].score = (uint16_t)(s > 65535 ? 65535 : s);
}

void App::sendTo(int slot, const uint8_t *data, size_t len) {
  if (slot >= 0 && slot < MAX_PLAYERS && online(slot)) out_->send(players_[slot].conn, data, len);
}

void App::event(int slot, uint8_t kind, uint8_t arg) {
  uint8_t msg[3] = {S_EVENT, kind, arg};
  sendTo(slot, msg, sizeof(msg));
}

void App::broadcast(const uint8_t *data, size_t len) {
  for (int i = 0; i < MAX_PLAYERS; i++) sendTo(i, data, len);
}

// ---------------------------------------------------------------------------
// modes
// ---------------------------------------------------------------------------

int8_t App::leadingGame() const {
  int votes[GAME_COUNT] = {0, 0, 0};
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (online(i) && players_[i].vote >= 0) votes[players_[i].vote]++;
  int best = -1, bestVotes = 0;
  for (int g = 0; g < GAME_COUNT; g++)
    if (votes[g] > bestVotes) {
      bestVotes = votes[g];
      best = g;
    }
  return (int8_t)best;
}

int App::exitVotes() const {
  int n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) n += (online(i) && players_[i].exitVote) ? 1 : 0;
  return n;
}

int App::exitNeeded() const { return onlineCount() / 2 + 1; }

void App::startGame(uint8_t g) {
  if (g >= GAME_COUNT) g = GAME_SNAKE;
  demo_ = false;
  mode_ = MODE_GAME;
  gameId_ = g;
  lastGame_ = g;
  game_ = gameFor(g);
  modeSince_ = now_;
  lobbyDeadline_ = 0;
  hostPick_ = -1;
  winner_ = -1;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    players_[i].score = 0;
    players_[i].vote = -1;
    players_[i].exitVote = false;
  }
  game_->start(*this, now_, false);
  uint8_t ev[3] = {S_EVENT, EV_GAME_START, g};
  broadcast(ev, sizeof(ev));
  if (g == GAME_PAINT)
    for (int i = 0; i < MAX_PLAYERS; i++)
      if (online(i)) g_paint.sendSnapshot(*this, i);
  sendStates(true);
}

void App::endGame() {
  if (gameId_ == GAME_PAINT) {
    enterLobby();
    return;
  }
  winner_ = -1;
  int best = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (players_[i].used && players_[i].score > best) {
      best = players_[i].score;
      winner_ = (int8_t)i;
    }
  if (winner_ < 0) {  // nobody scored: nothing to celebrate
    enterLobby();
    return;
  }
  mode_ = MODE_RESULTS;
  modeSince_ = now_;
  resultsUntil_ = now_ + RESULTS_MS;
  game_ = nullptr;
  for (int i = 0; i < MAX_PLAYERS; i++) players_[i].exitVote = false;
  event(winner_, EV_YOU_WIN);
  sendScores();
  sendStates(true);
}

void App::enterLobby() {
  mode_ = MODE_LOBBY;
  modeSince_ = now_;
  lobbyDeadline_ = 0;
  hostPick_ = -1;
  game_ = nullptr;
  demo_ = false;
  attractFlipAt_ = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    players_[i].vote = -1;
    players_[i].exitVote = false;
  }
  sendStates(true);
}

void App::tickLobby() {
  int n = onlineCount();
  if (n == 0) {
    // Attract mode: alternate the join screen with bots playing snake.
    lobbyDeadline_ = 0;
    modeSince_ = now_;
    if (!attractFlipAt_) attractFlipAt_ = now_ + 12000;
    if ((int32_t)(now_ - attractFlipAt_) >= 0) {
      demo_ = !demo_;
      attractFlipAt_ = now_ + (demo_ ? 15000 : 12000);
      if (demo_) g_snake.start(*this, now_, true);
    }
    if (demo_) g_snake.tick(*this, now_);
    return;
  }
  demo_ = false;
  attractFlipAt_ = 0;

  int votes[GAME_COUNT] = {0, 0, 0};
  int nVotes = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (online(i) && players_[i].vote >= 0) {
      votes[players_[i].vote]++;
      nVotes++;
    }
  if (nVotes == 0) {
    lobbyDeadline_ = 0;
    if (now_ - modeSince_ > LOBBY_AUTOSTART_MS) startGame((uint8_t)((lastGame_ + 1) % GAME_COUNT));
    return;
  }
  if (!lobbyDeadline_) lobbyDeadline_ = (now_ + VOTE_COUNTDOWN_MS) | 1;
  if (nVotes == n && (int32_t)(lobbyDeadline_ - now_) > (int32_t)VOTE_ALL_IN_MS)
    lobbyDeadline_ = (now_ + VOTE_ALL_IN_MS) | 1;
  if ((int32_t)(now_ - lobbyDeadline_) >= 0) {
    int best = 0;
    for (int g = 0; g < GAME_COUNT; g++)
      if (votes[g] > best) best = votes[g];
    int tied[GAME_COUNT], nt = 0;
    for (int g = 0; g < GAME_COUNT; g++)
      if (votes[g] == best) tied[nt++] = g;
    startGame((uint8_t)tied[rnd((uint32_t)nt)]);
  }
}

void App::button(Button b) {
  switch (mode_) {
    case MODE_LOBBY:
      if (b == Button::Encoder) {
        hostPick_ = (int8_t)((hostPick_ + 1) % GAME_COUNT);
        hostPickAt_ = now_;
      } else {
        int8_t g = hostPick_ >= 0 ? hostPick_ : leadingGame();
        if (g < 0) g = (int8_t)((lastGame_ + 1) % GAME_COUNT);
        startGame((uint8_t)g);
      }
      break;
    case MODE_GAME:
      if (b == Button::Encoder) {
        startGame((uint8_t)((gameId_ + 1) % GAME_COUNT));
      } else {
        endGame();
      }
      break;
    default:
      enterLobby();
      break;
  }
}

void App::tick(uint32_t now) {
  now_ = now;

  for (int i = 0; i < MAX_CONNS; i++) {
    Client &c = clients_[i];
    if (c.conn && !c.hello && now_ - c.openedMs > HELLO_TIMEOUT_MS) {
      c.hello = true;  // only kick once
      out_->kick(c.conn);
    }
  }
  for (int i = 0; i < MAX_PLAYERS; i++) {
    Player &p = players_[i];
    if (p.used && !p.online && now_ - p.offlineSince > GHOST_KEEP_MS) freePlayer(i);
  }
  promoteQueue();

  if (onlineCount() == 0) {
    if (!emptySince_) emptySince_ = now_ | 1;
  } else {
    emptySince_ = 0;
  }
  if (hostPick_ >= 0 && now_ - hostPickAt_ > HOST_PICK_MS) hostPick_ = -1;

  switch (mode_) {
    case MODE_LOBBY:
      tickLobby();
      break;
    case MODE_GAME:
      game_->tick(*this, now_);
      if (game_->done(now_)) {
        endGame();
      } else if (exitVotes() >= exitNeeded()) {
        endGame();
      } else if (emptySince_ && now_ - emptySince_ > EMPTY_EXIT_MS) {
        enterLobby();
      }
      break;
    default:
      if ((int32_t)(now_ - resultsUntil_) >= 0) enterLobby();
      break;
  }

  sendStates(false);
  if (now_ - lastScoresMs_ >= 1000) {
    lastScoresMs_ = now_;
    if (mode_ != MODE_LOBBY) sendScores();
    for (int i = 0; i < MAX_CONNS; i++)
      if (clients_[i].conn && clients_[i].queued) sendFull(clients_[i]);
  }
}

int App::rankOf(int slot) const {
  int rank = 1;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (i != slot && players_[i].used && players_[i].score > players_[slot].score) rank++;
  return rank;
}

void App::buildState(int slot, uint8_t *st) {
  const Player &p = players_[slot];
  memset(st, 0, ST_LEN);
  st[ST_TYPE] = S_STATE;
  st[ST_MODE] = mode_;
  st[ST_GAME] = gameId_;
  st[ST_SCORE_LO] = (uint8_t)p.score;
  st[ST_SCORE_HI] = (uint8_t)(p.score >> 8);
  st[ST_RANK] = (uint8_t)rankOf(slot);
  st[ST_NPLAYERS] = (uint8_t)onlineCount();
  st[ST_TIME] = 255;
  st[ST_MYVOTE] = 255;
  st[ST_WINNER] = 255;
  uint8_t mask = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    if (!online(i)) continue;
    mask |= (uint8_t)(1u << i);
    if (players_[i].vote >= 0 && players_[i].vote < GAME_COUNT) st[ST_VOTES + players_[i].vote]++;
  }
  st[ST_ONLINE] = mask;
  if (mode_ == MODE_LOBBY) {
    int8_t lead = leadingGame();
    st[ST_GAME] = lead >= 0 ? (uint8_t)lead : 255;
    st[ST_MYVOTE] = p.vote >= 0 ? (uint8_t)p.vote : 255;
    if (lobbyDeadline_) {
      int32_t left = (int32_t)(lobbyDeadline_ - now_);
      st[ST_TIME] = (uint8_t)(left <= 0 ? 0 : (left + 999) / 1000);
    }
  } else if (mode_ == MODE_GAME) {
    st[ST_EXITVOTES] = (uint8_t)exitVotes();
    st[ST_EXITNEED] = (uint8_t)exitNeeded();
    if (p.exitVote) st[ST_FLAGS] |= FL_EXIT;
    if (game_) game_->fillState(*this, slot, st, now_);
  } else {
    st[ST_WINNER] = winner_ >= 0 ? (uint8_t)winner_ : 255;
  }
}

void App::sendStates(bool force) {
  for (int i = 0; i < MAX_PLAYERS; i++) {
    Player &p = players_[i];
    if (!p.used || !p.online) continue;
    uint32_t age = now_ - p.lastStateMs;
    if (!force && age < 80) continue;
    uint8_t st[ST_LEN];
    buildState(i, st);
    if (force || age >= 1000 || memcmp(st, p.lastState, ST_LEN) != 0) {
      memcpy(p.lastState, st, ST_LEN);
      p.lastStateMs = now_;
      out_->send(p.conn, st, ST_LEN);
    }
  }
}

void App::sendScores() {
  int order[MAX_PLAYERS], n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (players_[i].used && (players_[i].online || players_[i].score > 0)) order[n++] = i;
  for (int a = 1; a < n; a++)
    for (int b = a; b > 0 && players_[order[b]].score > players_[order[b - 1]].score; b--) {
      int t = order[b];
      order[b] = order[b - 1];
      order[b - 1] = t;
    }
  uint8_t msg[3 + 3 * MAX_PLAYERS];
  msg[0] = S_SCORES;
  msg[1] = (mode_ == MODE_RESULTS && winner_ >= 0) ? (uint8_t)winner_ : 255;
  msg[2] = (uint8_t)n;
  for (int k = 0; k < n; k++) {
    msg[3 + 3 * k] = (uint8_t)order[k];
    msg[4 + 3 * k] = (uint8_t)players_[order[k]].score;
    msg[5 + 3 * k] = (uint8_t)(players_[order[k]].score >> 8);
  }
  broadcast(msg, (size_t)(3 + 3 * n));
}

// ---------------------------------------------------------------------------
// rendering
// ---------------------------------------------------------------------------

static constexpr int QR_QUIET = 3;

void App::drawQr(Frame &f, int ox, int oy) {
  int side = qrSize_ + 2 * QR_QUIET;
  f.fill(ox, oy, side, side, RGB{210, 210, 210});
  for (int y = 0; y < qrSize_; y++)
    for (int x = 0; x < qrSize_; x++)
      if (qr_[y][x >> 3] & (1u << (x & 7))) f.set(ox + QR_QUIET + x, oy + QR_QUIET + y, RGB{0, 0, 0});
}

// Draw the SSID as large as fits in [x0, x0+w).
static void drawSsid(Frame &f, int x0, int w, int y, const char *ssid, RGB c) {
  if (Frame::width5(ssid, 2) <= w) {
    f.text5(x0 + (w - Frame::width5(ssid, 2)) / 2, y - 3, ssid, c, 2);
  } else if (Frame::width5(ssid) <= w) {
    f.text5(x0 + (w - Frame::width5(ssid)) / 2, y, ssid, c);
  } else {
    f.text3(x0 + (w - Frame::width3(ssid)) / 2, y + 1, ssid, c);
  }
}

void App::renderAttractJoin(Frame &f) {
  RGB grey{130, 130, 130};
  RGB hot = hsv((uint8_t)(now_ / 40), 200, 255);
  int x0 = 0, w = W;
  if (qrSize_) {
    drawQr(f, 0, 0);
    x0 = qrSize_ + 2 * QR_QUIET + 1;
    w = W - x0;
    f.text3c(x0 + w / 2, 1, "JOIN", grey);
    f.text3c(x0 + w / 2, 7, "WIFI", grey);
    drawSsid(f, x0, w, 14, cfg_.ssid, hot);
  } else {
    f.text3c(W / 2, 1, "JOIN WIFI", grey);
    drawSsid(f, 0, W, 11, cfg_.ssid, hot);
  }
  // Eight empty seats, with a light running along them.
  int cx = x0 + (w - (MAX_PLAYERS * 4 - 1)) / 2;
  int lit = (int)((now_ / 180) % MAX_PLAYERS);
  for (int i = 0; i < MAX_PLAYERS; i++)
    f.fill(cx + i * 4, 26, 3, 4, scale(PLAYER_COLOURS[i], i == lit ? 255 : 60));
}

void App::renderLobby(Frame &f) {
  int x0 = 0, w = W;
  if (qrSize_) {
    drawQr(f, 0, 0);
    x0 = qrSize_ + 2 * QR_QUIET + 2;
    w = W - x0;
  }
  // Header: network name, and the countdown once someone has voted.
  f.text3(x0, 0, cfg_.ssid, RGB{0, 120, 140});
  if (lobbyDeadline_) {
    int32_t left = (int32_t)(lobbyDeadline_ - now_);
    char buf[12];
    snprintf(buf, sizeof(buf), "%d", (int)(left <= 0 ? 0 : (left + 999) / 1000));
    f.text3(W - Frame::width3(buf), 0, buf, RGB{255, 255, 255});
  }
  int8_t lead = leadingGame();
  for (int g = 0; g < GAME_COUNT; g++) {
    int y = 7 + g * 6;
    RGB c{95, 95, 95};
    if (g == lead) c = RGB{255, 255, 255};
    if (g == hostPick_) c = ((now_ / 250) & 1) ? RGB{255, 220, 0} : RGB{150, 130, 0};
    f.text3(x0, y, GAME_NAMES[g], c);
    int px = x0 + 21;
    for (int i = 0; i < MAX_PLAYERS; i++)
      if (online(i) && players_[i].vote == g) {
        f.fill(px, y, 1, 5, PLAYER_COLOURS[i]);
        px++;
      }
  }
  int cx = x0 + (w - (MAX_PLAYERS * 4 - 1)) / 2;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    RGB c{22, 22, 22};
    if (players_[i].used) c = scale(PLAYER_COLOURS[i], players_[i].online ? 255 : 50);
    f.fill(cx + i * 4, 27, 3, 4, c);
  }
}

void App::drawJoinBadge(Frame &f) {
  char buf[24];
  snprintf(buf, sizeof(buf), "WIFI:%s", cfg_.ssid);
  int w = Frame::width3(buf);
  f.fill(W / 2 - w / 2 - 2, H - 8, w + 4, 8, RGB{0, 0, 0});
  f.text3c(W / 2, H - 6, buf, hsv((uint8_t)(now_ / 40), 160, 230));
}

void App::renderResults(Frame &f) {
  if (winner_ < 0) {
    f.text5c(W / 2, 8, "GAME OVER", RGB{200, 200, 200});
    return;
  }
  RGB wc = PLAYER_COLOURS[winner_];
  f.text3c(W / 2, 0, "WINNER", RGB{120, 120, 120});
  int pulse = 150 + tri(now_, 700) * 105 / 255;
  f.text5c(W / 2, 7, PLAYER_NAMES[winner_], scale(wc, pulse));

  int order[MAX_PLAYERS], n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (players_[i].used && (players_[i].online || players_[i].score > 0)) order[n++] = i;
  for (int a = 1; a < n; a++)
    for (int b = a; b > 0 && players_[order[b]].score > players_[order[b - 1]].score; b--) {
      int t = order[b];
      order[b] = order[b - 1];
      order[b - 1] = t;
    }
  int top = players_[winner_].score ? players_[winner_].score : 1;
  int grow = (int)((now_ - modeSince_) * 256 / 900);  // bars rise over 0.9 s
  if (grow > 256) grow = 256;
  int x = (W - (n * 7 - 2)) / 2;
  for (int k = 0; k < n; k++) {
    int h = 2 + players_[order[k]].score * 12 / top;
    h = 1 + ((h - 1) * grow >> 8);
    f.fill(x + k * 7, H - h, 5, h, PLAYER_COLOURS[order[k]]);
  }
}

void App::render(Frame &f) {
  f.clear();
  switch (mode_) {
    case MODE_LOBBY:
      if (onlineCount() == 0) {
        if (demo_) {
          g_snake.render(*this, f, now_);
          drawJoinBadge(f);
        } else {
          renderAttractJoin(f);
        }
      } else {
        renderLobby(f);
      }
      break;
    case MODE_GAME:
      if (game_) game_->render(*this, f, now_);
      break;
    default:
      renderResults(f);
      break;
  }
}

}  // namespace pc
