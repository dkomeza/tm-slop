#include <math.h>
#include <stdio.h>
#include <string.h>

#include "games.h"

namespace pc {

static const RGB TRON_BOT_COLOURS[TronGame::BOTS] = {
    {90, 90, 120}, {120, 80, 80}, {80, 115, 85}};

RGB TronGame::colourOf(int i) const {
  return i < MAX_PLAYERS ? PLAYER_COLOURS[i] : TRON_BOT_COLOURS[i - MAX_PLAYERS];
}

int TronGame::aliveCount() const {
  int n = 0;
  for (int i = 0; i < ENTS; i++) n += ents_[i].alive ? 1 : 0;
  return n;
}

void TronGame::start(App &a, uint32_t now, bool) {
  round_ = 0;
  finished_ = false;
  startRound(a, now);
}

void TronGame::startRound(App &a, uint32_t now) {
  memset(grid_, 0, sizeof(grid_));
  memset(ents_, 0, sizeof(ents_));
  round_++;
  roundWinner_ = -1;

  int order[ENTS];
  int n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (a.online(i)) order[n++] = i;
  humansAtStart_ = n > 0;
  int bots = n >= 4 ? 0 : 4 - n;
  if (bots > BOTS) bots = BOTS;
  for (int b = 0; b < bots; b++) order[n++] = MAX_PLAYERS + b;
  for (int k = n - 1; k > 0; k--) {
    int j = (int)a.rnd((uint32_t)k + 1);
    int t = order[k];
    order[k] = order[j];
    order[j] = t;
  }

  // Riders start on an ellipse, facing the middle.
  float offset = (float)a.rnd(628) / 100.0f;
  for (int k = 0; k < n; k++) {
    float ang = offset + 6.2831853f * (float)k / (float)n;
    float cx = cosf(ang), sy = sinf(ang);
    int x = (int)lroundf(31.5f + cx * 26.0f);
    int y = (int)lroundf(15.5f + sy * 12.0f);
    if (x < 1) x = 1;
    if (x > W - 2) x = W - 2;
    if (y < 1) y = 1;
    if (y > H - 2) y = H - 2;
    while (grid_[y * W + x]) x = (x + 1) % W;  // never share a start cell
    Ent &e = ents_[order[k]];
    e.in = true;
    e.alive = true;
    e.pos = (uint16_t)(y * W + x);
    if (fabsf(cx) >= fabsf(sy)) {
      e.dir = cx > 0 ? DIR_LEFT : DIR_RIGHT;
    } else {
      e.dir = sy > 0 ? DIR_UP : DIR_DOWN;
    }
    grid_[e.pos] = (uint8_t)(order[k] + 1);
  }

  phase_ = PH_COUNT;
  phaseUntil_ = now + 3000;
  lastCount_ = 4;
}

void TronGame::onDir(App &, int slot, int dir) {
  Ent &e = ents_[slot];
  if (!e.in || !e.alive || e.qn >= 2) return;
  int ref = e.qn ? e.q[e.qn - 1] : e.dir;
  if (dir == ref || dir == dirOpp(ref)) return;
  e.q[e.qn++] = (uint8_t)dir;
}

void TronGame::onLeave(App &a, int slot, uint32_t now) {
  if (ents_[slot].alive) kill(a, slot, now);
  ents_[slot].in = false;
}

void TronGame::fillState(App &a, int slot, uint8_t *st, uint32_t) {
  const Ent &e = ents_[slot];
  st[ST_PHASE] = phase_;
  if (e.alive) st[ST_FLAGS] |= FL_ALIVE;
  if (!e.in && a.online(slot)) st[ST_FLAGS] |= FL_WAITING;
  st[ST_ROUND] = round_;
  st[ST_ROUNDS] = ROUNDS;
}

void TronGame::kill(App &a, int i, uint32_t now) {
  Ent &e = ents_[i];
  e.alive = false;
  e.diedAt = now;
  for (int c = 0; c < CELLS; c++)
    if (grid_[c] == i + 1) grid_[c] = 0;
  if (i < MAX_PLAYERS) a.event(i, EV_DIE);
  // Everyone still riding outlived this one.
  for (int j = 0; j < MAX_PLAYERS; j++)
    if (ents_[j].alive) a.addScore(j, 1);
}

int TronGame::flood(uint16_t from, int limit) {
  int cap = (int)(sizeof(queue_) / sizeof(queue_[0])) - 4;
  if (limit > cap) limit = cap;
  if (++stampGen_ == 0) {
    memset(stamp_, 0, sizeof(stamp_));
    stampGen_ = 1;
  }
  int qh = 0, qt = 0, count = 1;
  stamp_[from] = stampGen_;
  queue_[qt++] = from;
  while (qh < qt) {
    uint16_t c = queue_[qh++];
    int x = c % W, y = c / W;
    for (int d = 0; d < 4; d++) {
      int nx = x + dirDx(d), ny = y + dirDy(d);
      if (!freeCell(nx, ny)) continue;
      uint16_t n = (uint16_t)(ny * W + nx);
      if (stamp_[n] == stampGen_) continue;
      if (count >= limit) return count;
      stamp_[n] = stampGen_;
      queue_[qt++] = n;
      count++;
    }
  }
  return count;
}

void TronGame::botThink(App &a, int i) {
  Ent &e = ents_[i];
  int x = e.pos % W, y = e.pos / W;
  int run = 0;
  for (int k = 1; k <= 4; k++) {
    if (!freeCell(x + dirDx(e.dir) * k, y + dirDy(e.dir) * k)) break;
    run++;
  }
  if (run >= 3 && a.rnd(45) != 0) return;
  int cands[3] = {e.dir, dirLeft(e.dir), dirRight(e.dir)};
  int bestScore = -1, bestDir = e.dir;
  for (int k = 0; k < 3; k++) {
    int nx = x + dirDx(cands[k]), ny = y + dirDy(cands[k]);
    if (!freeCell(nx, ny)) continue;
    int s = flood((uint16_t)(ny * W + nx), 200) * 2 + (k == 0 ? 3 : 0) + (int)a.rnd(4);
    for (int j = 0; j < ENTS; j++) {
      if (j == i || !ents_[j].alive) continue;
      int dx = ents_[j].pos % W - nx, dy = ents_[j].pos / W - ny;
      if (dx * dx + dy * dy <= 1) s -= 12;
    }
    if (s < 0) s = 0;
    if (s > bestScore) {
      bestScore = s;
      bestDir = cands[k];
    }
  }
  e.dir = (uint8_t)bestDir;
}

void TronGame::stepAll(App &a, uint32_t now) {
  int tx[ENTS], ty[ENTS];
  bool die[ENTS];
  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    die[i] = false;
    tx[i] = ty[i] = -1;
    if (!e.alive) continue;
    if (i >= MAX_PLAYERS) {
      botThink(a, i);
    } else if (e.qn) {
      uint8_t nd = e.q[0];
      e.q[0] = e.q[1];
      e.qn--;
      if (nd != dirOpp(e.dir)) e.dir = nd;
    }
    tx[i] = e.pos % W + dirDx(e.dir);
    ty[i] = e.pos / W + dirDy(e.dir);
  }
  for (int i = 0; i < ENTS; i++) {
    if (!ents_[i].alive) continue;
    if (!freeCell(tx[i], ty[i])) die[i] = true;
    for (int j = i + 1; j < ENTS; j++) {
      if (ents_[j].alive && tx[j] == tx[i] && ty[j] == ty[i]) die[i] = die[j] = true;
    }
  }
  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    if (!e.alive || die[i]) continue;
    e.pos = (uint16_t)(ty[i] * W + tx[i]);
    grid_[e.pos] = (uint8_t)(i + 1);
  }
  // Mark everyone who crashed this step dead before scoring, so two riders
  // crashing together do not score off each other.
  bool any = false;
  for (int i = 0; i < ENTS; i++) {
    if (ents_[i].alive && die[i]) {
      ents_[i].alive = false;
      any = true;
    }
  }
  if (any) {
    for (int i = 0; i < ENTS; i++) {
      if (die[i]) kill(a, i, now);
    }
  }
}

void TronGame::tick(App &a, uint32_t now) {
  if (finished_) return;
  if (phase_ == PH_COUNT) {
    uint32_t left = phaseUntil_ > now ? phaseUntil_ - now : 0;
    uint8_t secs = (uint8_t)((left + 999) / 1000);
    if (secs != lastCount_ && secs > 0) {
      lastCount_ = secs;
      for (int i = 0; i < MAX_PLAYERS; i++)
        if (ents_[i].in) a.event(i, EV_COUNT, secs);
    }
    if (left == 0) {
      phase_ = PH_RACE;
      raceStart_ = now;
      nextStep_ = now + 70;
      for (int i = 0; i < MAX_PLAYERS; i++)
        if (ents_[i].in) a.event(i, EV_GO);
    }
    return;
  }
  if (phase_ == PH_RACE) {
    uint32_t stepMs = 70 - (now - raceStart_) / 2000;
    if ((now - raceStart_) / 2000 > 22) stepMs = 48;
    int guard = 0;
    while ((int32_t)(now - nextStep_) >= 0 && guard++ < 3) {
      stepAll(a, now);
      nextStep_ += stepMs;
    }
    if ((int32_t)(now - nextStep_) >= 0) nextStep_ = now + stepMs;

    int alive = 0, aliveHumans = 0, last = -1;
    for (int i = 0; i < ENTS; i++) {
      if (!ents_[i].alive) continue;
      alive++;
      last = i;
      if (i < MAX_PLAYERS) aliveHumans++;
    }
    bool over = alive <= 1 || (humansAtStart_ && aliveHumans == 0);
    if (over) {
      if (alive == 1) {
        roundWinner_ = (int8_t)last;
        if (last < MAX_PLAYERS) {
          a.addScore(last, 2);
          a.event(last, EV_ROUND_WIN);
        }
      }
      phase_ = PH_OVER;
      phaseUntil_ = now + 2600;
    }
    return;
  }
  if ((int32_t)(now - phaseUntil_) >= 0) {
    if (round_ >= ROUNDS) {
      finished_ = true;
    } else {
      startRound(a, now);
    }
  }
}

void TronGame::render(App &, Frame &f, uint32_t now) {
  if (phase_ == PH_COUNT) {
    uint32_t left = phaseUntil_ > now ? phaseUntil_ - now : 0;
    char buf[12];
    snprintf(buf, sizeof(buf), "%u", (unsigned)((left + 999) / 1000));
    f.text5c(W / 2 + 1, 6, buf, RGB{60, 60, 60}, 3);
    char rb[12];
    snprintf(rb, sizeof(rb), "ROUND %u/%u", (unsigned)round_, (unsigned)ROUNDS);
    f.text3c(W / 2, 0, rb, RGB{70, 70, 70});
  }
  for (int c = 0; c < CELLS; c++) {
    uint8_t g = grid_[c];
    if (!g) continue;
    RGB col = scale(colourOf(g - 1), 130);
    if (phase_ == PH_OVER && roundWinner_ == g - 1 && ((now / 150) & 1))
      col = mix(col, RGB{255, 255, 255}, 120);
    f.setCell(c, col);
  }
  for (int i = 0; i < ENTS; i++) {
    const Ent &e = ents_[i];
    if (!e.in) continue;
    int x = e.pos % W, y = e.pos / W;
    RGB col = colourOf(i);
    if (e.alive) {
      RGB head = mix(col, RGB{255, 255, 255}, 150);
      if (phase_ == PH_COUNT) {
        // Blink and ring the rider so its player can find it.
        if ((now / 160) & 1) head = col;
        if (i < MAX_PLAYERS) {
          int r = 1 + (int)((now / 110) % 3);
          f.box(x - r, y - r, 2 * r + 1, 2 * r + 1, scale(col, 90));
        }
      }
      f.set(x, y, head);
    } else if (now - e.diedAt < 450) {
      int r = 1 + (int)((now - e.diedAt) / 110);
      int v = 255 - (int)((now - e.diedAt) * 255 / 450);
      f.box(x - r, y - r, 2 * r + 1, 2 * r + 1, scale(col, v));
    }
  }
  if (phase_ == PH_OVER) {
    if (roundWinner_ >= 0 && roundWinner_ < MAX_PLAYERS) {
      char buf[16];
      snprintf(buf, sizeof(buf), "%s WINS", PLAYER_NAMES[roundWinner_]);
      int w = Frame::width3(buf);
      f.fill(W / 2 - w / 2 - 2, 12, w + 4, 9, RGB{0, 0, 0});
      f.text3c(W / 2, 14, buf, colourOf(roundWinner_));
    } else {
      const char *msg = roundWinner_ >= 0 ? "BOT WINS" : "DRAW";
      int w = Frame::width3(msg);
      f.fill(W / 2 - w / 2 - 2, 12, w + 4, 9, RGB{0, 0, 0});
      f.text3c(W / 2, 14, msg, RGB{150, 150, 150});
    }
  }
}

}  // namespace pc
