#include <stdio.h>
#include <string.h>

#include "games.h"

namespace pc {

static const RGB BOT_COLOURS[SnakeGame::BOTS] = {
    {70, 70, 100}, {100, 64, 64}, {60, 96, 66}, {96, 84, 50}};

uint16_t SnakeGame::step(uint16_t cell, int dir) {
  int x = cell % W + dirDx(dir);
  int y = cell / W + dirDy(dir);
  if (x < 0) x += W;
  if (x >= W) x -= W;
  if (y < 0) y += H;
  if (y >= H) y -= H;
  return (uint16_t)(y * W + x);
}

int SnakeGame::torusDist(uint16_t a, uint16_t b) {
  int dx = a % W - b % W;
  int dy = a / W - b / W;
  if (dx < 0) dx = -dx;
  if (dy < 0) dy = -dy;
  if (dx > W / 2) dx = W - dx;
  if (dy > H / 2) dy = H - dy;
  return dx + dy;
}

RGB SnakeGame::colourOf(int i) const {
  return i < MAX_PLAYERS ? PLAYER_COLOURS[i] : BOT_COLOURS[i - MAX_PLAYERS];
}

int SnakeGame::aliveCount() const {
  int n = 0;
  for (int i = 0; i < ENTS; i++) n += ents_[i].alive ? 1 : 0;
  return n;
}

void SnakeGame::start(App &a, uint32_t now, bool demo) {
  memset(grid_, 0, sizeof(grid_));
  memset(ents_, 0, sizeof(ents_));
  nRemains_ = 0;
  nFood_ = 0;
  demo_ = demo;
  endAt_ = now + ROUND_MS;
  nextStep_ = now + STEP_MS;
  if (!demo) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (a.online(i)) {
        ents_[i].in = true;
        ents_[i].respawnAt = now + 300 + (uint32_t)i * 120;
      }
    }
  }
}

void SnakeGame::onDir(App &, int slot, int dir) {
  Ent &e = ents_[slot];
  if (!e.in || !e.alive || e.qn >= 2) return;
  int ref = e.qn ? e.q[e.qn - 1] : e.dir;
  if (dir == ref || dir == dirOpp(ref)) return;
  e.q[e.qn++] = (uint8_t)dir;
}

void SnakeGame::onJoin(App &, int slot, uint32_t now) {
  Ent &e = ents_[slot];
  if (e.in) return;
  e.in = true;
  e.alive = false;
  e.respawnAt = now + 400;
}

void SnakeGame::onLeave(App &a, int slot, uint32_t now) {
  Ent &e = ents_[slot];
  if (e.alive) kill(a, slot, -1, now);
  e.in = false;
}

void SnakeGame::fillState(App &, int slot, uint8_t *st, uint32_t now) {
  const Ent &e = ents_[slot];
  if (e.alive) st[ST_FLAGS] |= FL_ALIVE;
  if (e.in && !e.alive) st[ST_FLAGS] |= FL_WAITING;
  uint32_t left = endAt_ > now ? (endAt_ - now + 999) / 1000 : 0;
  st[ST_TIME] = (uint8_t)(left > 254 ? 254 : left);
}

void SnakeGame::addRemain(uint16_t cell, uint32_t now) {
  if (nRemains_ < (int)(sizeof(remains_) / sizeof(remains_[0]))) {
    grid_[cell] = REMAINS;
    remains_[nRemains_].cell = cell;
    remains_[nRemains_].expire = now + 9000 + (uint32_t)(cell * 7 % 4000);
    nRemains_++;
  } else {
    grid_[cell] = 0;
  }
}

void SnakeGame::kill(App &a, int i, int killer, uint32_t now) {
  Ent &e = ents_[i];
  for (int k = 0; k < e.len; k++) {
    uint16_t c = seg(e, k);
    if (grid_[c] != i + 1) continue;
    if ((k & 1) == 0) {
      addRemain(c, now);
    } else {
      grid_[c] = 0;
    }
  }
  e.alive = false;
  e.len = 0;
  e.qn = 0;
  e.respawnAt = now + 2500;
  if (i < MAX_PLAYERS) a.event(i, EV_DIE);
  if (killer >= 0 && killer < MAX_PLAYERS) {
    a.addScore(killer, 3);
    a.event(killer, EV_KILL);
  }
}

bool SnakeGame::spawn(App &a, int i, uint32_t now) {
  Ent &e = ents_[i];
  for (int attempt = 0; attempt < 30; attempt++) {
    uint16_t head = (uint16_t)a.rnd(CELLS);
    int dir = (int)a.rnd(4);
    uint16_t b1 = step(head, dirOpp(dir));
    uint16_t b2 = step(b1, dirOpp(dir));
    if (grid_[head] || grid_[b1] || grid_[b2]) continue;
    bool ok = true;
    uint16_t c = head;
    for (int k = 0; k < 12 && ok; k++) {
      c = step(c, dir);
      if (isSnake(c)) ok = false;
    }
    for (int j = 0; j < ENTS && ok; j++) {
      if (j != i && ents_[j].alive && torusDist(seg(ents_[j], 0), head) < 6) ok = false;
    }
    if (!ok) continue;
    e.body[0] = b2;
    e.body[1] = b1;
    e.body[2] = head;
    e.head = 2;
    e.len = 3;
    e.grow = 2;
    e.dir = (uint8_t)dir;
    e.qn = 0;
    e.alive = true;
    e.spawnedAt = now;
    e.target = head;
    grid_[b2] = grid_[b1] = grid_[head] = (uint8_t)(i + 1);
    if (i < MAX_PLAYERS) a.event(i, EV_SPAWN);
    return true;
  }
  return false;
}

// Count cells reachable from `from` without crossing a snake, up to `limit`.
int SnakeGame::flood(uint16_t from, int limit) {
  if (limit > 60) limit = 60;
  if (++stampGen_ == 0) {
    memset(stamp_, 0, sizeof(stamp_));
    stampGen_ = 1;
  }
  int qh = 0, qt = 0, count = 0;
  stamp_[from] = stampGen_;
  queue_[qt++] = from;
  count = 1;
  while (qh < qt) {
    uint16_t c = queue_[qh++];
    for (int d = 0; d < 4; d++) {
      uint16_t n = step(c, d);
      if (stamp_[n] == stampGen_ || isSnake(n)) continue;
      if (count >= limit) return count;
      stamp_[n] = stampGen_;
      queue_[qt++] = n;
      count++;
    }
  }
  return count;
}

void SnakeGame::botThink(App &a, int i) {
  Ent &e = ents_[i];
  uint16_t head = seg(e, 0);
  uint8_t tv = grid_[e.target];
  if ((tv != FOOD && tv != REMAINS) || a.rnd(24) == 0) {
    int best = 1 << 30;
    for (int c = 0; c < CELLS; c++) {
      if (grid_[c] != FOOD && grid_[c] != REMAINS) continue;
      int d = torusDist(head, (uint16_t)c) * 4 + (int)a.rnd(6);
      if (d < best) {
        best = d;
        e.target = (uint16_t)c;
      }
    }
  }
  int cands[3] = {e.dir, dirLeft(e.dir), dirRight(e.dir)};
  int bestScore = -(1 << 30);
  int bestDir = e.dir;
  for (int k = 0; k < 3; k++) {
    uint16_t c = step(head, cands[k]);
    if (isSnake(c)) continue;
    int s = (k == 0 ? 2 : 0) + (int)a.rnd(3);
    s -= torusDist(c, e.target) * 3;
    for (int j = 0; j < ENTS; j++) {
      if (j != i && ents_[j].alive && torusDist(c, seg(ents_[j], 0)) <= 1) s -= 40;
    }
    int area = flood(c, 36);
    if (area < 36) s -= (36 - area) * 12;
    if (s > bestScore) {
      bestScore = s;
      bestDir = cands[k];
    }
  }
  e.dir = (uint8_t)bestDir;
}

void SnakeGame::stepAll(App &a, uint32_t now) {
  uint16_t target[ENTS];
  bool die[ENTS];
  int8_t killer[ENTS];

  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    die[i] = false;
    killer[i] = -1;
    target[i] = 0;
    if (!e.alive) continue;
    if (i >= MAX_PLAYERS) {
      botThink(a, i);
    } else if (e.qn) {
      uint8_t nd = e.q[0];
      e.q[0] = e.q[1];
      e.qn--;
      if (nd != dirOpp(e.dir)) e.dir = nd;
    }
    target[i] = step(seg(e, 0), e.dir);
  }

  // Tails move first, so chasing a tail is legal.
  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    if (!e.alive) continue;
    if (e.grow && e.len < MAXLEN - 1) {
      e.grow--;
    } else {
      uint16_t tail = seg(e, e.len - 1);
      if (grid_[tail] == i + 1) grid_[tail] = 0;
      e.len--;
    }
  }

  for (int i = 0; i < ENTS; i++) {
    if (!ents_[i].alive) continue;
    uint8_t g = grid_[target[i]];
    if (g >= 1 && g <= ENTS) {
      die[i] = true;
      if (g - 1 != i) killer[i] = (int8_t)(g - 1);
    }
    for (int j = i + 1; j < ENTS; j++) {
      if (ents_[j].alive && target[j] == target[i]) die[i] = die[j] = true;
    }
  }

  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    if (!e.alive || die[i]) continue;
    uint16_t c = target[i];
    uint8_t g = grid_[c];
    if (g == FOOD || g == REMAINS) {
      if (g == FOOD) {
        nFood_--;
        e.grow = (uint8_t)(e.grow + 2);
      } else {
        e.grow = (uint8_t)(e.grow + 1);
      }
      if (i < MAX_PLAYERS) {
        a.addScore(i, 1);
        a.event(i, EV_EAT);
      }
    }
    e.head = (uint16_t)((e.head + 1) % MAXLEN);
    e.body[e.head] = c;
    e.len++;
    grid_[c] = (uint8_t)(i + 1);
  }
  for (int i = 0; i < ENTS; i++) {
    if (ents_[i].alive && die[i]) kill(a, i, killer[i], now);
  }
}

void SnakeGame::tick(App &a, uint32_t now) {
  // Bots keep the field lively when there are few humans.
  int humans = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) humans += ents_[i].in ? 1 : 0;
  int want = demo_ ? BOTS : (humans >= 3 ? 0 : 3 - humans);
  int have = 0;
  for (int i = MAX_PLAYERS; i < ENTS; i++) have += ents_[i].in ? 1 : 0;
  for (int i = MAX_PLAYERS; i < ENTS && have < want; i++) {
    if (!ents_[i].in) {
      ents_[i].in = true;
      ents_[i].alive = false;
      ents_[i].respawnAt = now + 300 + (uint32_t)(i - MAX_PLAYERS) * 200;
      have++;
    }
  }
  for (int i = ENTS - 1; i >= MAX_PLAYERS && have > want; i--) {
    if (ents_[i].in) {
      if (ents_[i].alive) kill(a, i, -1, now);
      ents_[i].in = false;
      have--;
    }
  }

  for (int i = 0; i < ENTS; i++) {
    Ent &e = ents_[i];
    if (e.in && !e.alive && (int32_t)(now - e.respawnAt) >= 0) {
      if (!spawn(a, i, now)) e.respawnAt = now + 200;
    }
  }

  int guard = 0;
  while ((int32_t)(now - nextStep_) >= 0 && guard++ < 3) {
    stepAll(a, now);
    nextStep_ += STEP_MS;
  }
  if ((int32_t)(now - nextStep_) >= 0) nextStep_ = now + STEP_MS;

  for (int k = 0; k < nRemains_;) {
    if ((int32_t)(now - remains_[k].expire) >= 0) {
      if (grid_[remains_[k].cell] == REMAINS) grid_[remains_[k].cell] = 0;
      remains_[k] = remains_[--nRemains_];
    } else {
      k++;
    }
  }

  int wantFood = 5 + aliveCount();
  for (int k = 0; k < 4 && nFood_ < wantFood; k++) {
    uint16_t c = (uint16_t)a.rnd(CELLS);
    if (grid_[c] == 0) {
      grid_[c] = FOOD;
      nFood_++;
    }
  }
}

void SnakeGame::render(App &, Frame &f, uint32_t now) {
  if (!demo_) {
    uint32_t left = endAt_ > now ? endAt_ - now : 0;
    if (left <= 10000) {
      char buf[12];
      snprintf(buf, sizeof(buf), "%u", (unsigned)((left + 999) / 1000));
      int v = 26 + tri(now, 1000) / 12;
      f.text5c(W / 2 + 1, 6, buf, RGB{(uint8_t)v, (uint8_t)v, (uint8_t)v}, 3);
    }
  }
  for (int c = 0; c < CELLS; c++) {
    if (grid_[c] == FOOD) {
      int v = 120 + tri(now + (uint32_t)c * 37u, 900) * 135 / 255;
      f.setCell(c, RGB{(uint8_t)v, (uint8_t)v, (uint8_t)(v * 3 / 4)});
    } else if (grid_[c] == REMAINS) {
      f.setCell(c, RGB{56, 56, 56});
    }
  }
  for (int i = 0; i < ENTS; i++) {
    const Ent &e = ents_[i];
    if (!e.alive) continue;
    RGB col = colourOf(i);
    uint32_t age = now - e.spawnedAt;
    bool blink = age < 1500 && ((age / 125) & 1);
    for (int k = e.len - 1; k >= 0; k--) {
      int b = 256 - k * 150 / (e.len > 1 ? e.len : 1);
      RGB c = scale(col, b);
      if (k == 0) c = mix(col, RGB{255, 255, 255}, 130);
      if (blink) c = mix(c, RGB{255, 255, 255}, 170);
      f.setCell(seg(e, k), c);
    }
    if (age < 720 && i < MAX_PLAYERS) {
      int r = 2 + (int)(age / 120);
      uint16_t h = seg(e, 0);
      f.box(h % W - r, h / W - r, 2 * r + 1, 2 * r + 1, scale(col, 130));
    }
  }
}

bool SnakeGame::selfCheck() const {
  int counts[ENTS + 1];
  memset(counts, 0, sizeof(counts));
  int food = 0;
  for (int c = 0; c < CELLS; c++) {
    uint8_t g = grid_[c];
    if (g >= 1 && g <= ENTS) counts[g]++;
    else if (g == FOOD) food++;
    else if (g != 0 && g != REMAINS) return false;
  }
  if (food != nFood_) return false;
  for (int i = 0; i < ENTS; i++) {
    const Ent &e = ents_[i];
    if (!e.alive) {
      if (counts[i + 1] != 0) return false;
      continue;
    }
    if (e.len < 1 || e.len >= MAXLEN) return false;
    if (counts[i + 1] != e.len) return false;
    for (int k = 0; k < e.len; k++)
      if (grid_[seg(e, k)] != i + 1) return false;
  }
  return true;
}

}  // namespace pc
