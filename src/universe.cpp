#pragma GCC optimize("O3")
#include "universe.h"

#include <math.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Energy budget, per tick. One unit of energy is roughly one cell's body.
// ---------------------------------------------------------------------------
static const float UPKEEP = 1.0f / (45.0f * TICKS_PER_SECOND);
static const float BITE_RATE = 0.0042f;   // light/detritus taken, fraction of the pixel
static const float LIGHT_REGROW = 0.00040f;
static const float FLESH_RATE = 0.012f;
static const float BITE_RANGE2 = 2.4f * 2.4f;
static const float NEAR_RANGE2 = 2.6f * 2.6f;
static const float MAX_SPEED = 0.55f;
static const float MUTATION_CHANCE = 1.0f / 130.0f; // of founding a species, per birth
static const uint32_t ERA_BLEND_TICKS = 120 * TICKS_PER_SECOND;

static const int GRID = 4; // pixels per neighbour-search bucket
static const int GW = WORLD_W / GRID, GH = WORLD_H / GRID;

template <class T> static inline T clampT(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float wrapX(float x) { return x < 0 ? x + WORLD_W : (x >= WORLD_W ? x - WORLD_W : x); }
static inline float wrapY(float y) { return y < 0 ? y + WORLD_H : (y >= WORLD_H ? y - WORLD_H : y); }
// x + 64 can round up to exactly 64 for tiny negative x, so mask the pixel.
static inline int pixelAt(float x, float y) {
  return ((int)y & (WORLD_H - 1)) * WORLD_W + ((int)x & (WORLD_W - 1));
}

void Universe::initTables() {
  for (int i = 0; i < 256; i++) flowSin[i] = sinf(i * 6.2831853f / 256.0f);
}

void Universe::emit(Event::Type t, float x, float y, uint8_t hue) {
  Event &e = events[eventHead & 15];
  e.type = t; e.x = x; e.y = y; e.hue = hue;
  eventHead++;
}

// ---------------------------------------------------------------------------
// Genomes and species
// ---------------------------------------------------------------------------
static const char CONS[] = "BDFGKLMNPRSTVXZ";
static const char VOWS[] = "AEIOU";

Genome Universe::randomGenome() {
  Genome g;
  memset(&g, 0, sizeof g);
  for (int k = 0; k < KINDS; k++) {
    for (int t = 0; t < TRAITS; t++) {
      g.emit[k][t] = (int8_t)clampT(rng.gauss() * 60.0f, -127.0f, 127.0f);
      g.want[k][t] = (int8_t)clampT(rng.gauss() * 60.0f, -127.0f, 127.0f);
    }
    g.kindShare[k] = 40 + rng.below(216);
  }
  int lit = rng.below(2);
  g.diet[lit] = 120 + rng.below(136);
  g.diet[1 - lit] = rng.below(60);
  g.diet[DETRITUS] = rng.below(140);
  g.diet[FLESH] = rng.below(60);
  if (rng.unit() < 0.18f) { // a hunter
    g.diet[lit] = rng.below(100);
    g.diet[FLESH] = 150 + rng.below(106);
  }
  g.armor = rng.below(80);
  g.divideAt = 60 + rng.below(120);
  g.hue = distinctHue(rng.next() >> 24, 80);
  for (int i = 0; i < 4; i++) g.name[i] = i & 1 ? VOWS[rng.below(5)] : CONS[rng.below(15)];
  return g;
}

// Pick a hue near `around` that stands apart from what is already common.
uint8_t Universe::distinctHue(uint8_t around, float spread) {
  uint8_t best = around;
  float bestScore = -1;
  for (int n = 0; n < 4; n++) {
    uint8_t h = (uint8_t)(int)(around + rng.gauss() * spread + 512.0f);
    float score = 1e9f;
    for (int s = 0; s < MAX_SPECIES; s++) {
      if (!species[s].id || species[s].pop < 15) continue;
      int d = (int8_t)(h - species[s].g.hue);
      if (d < 0) d = -d;
      if (d < score) score = d;
    }
    if (score > bestScore) { bestScore = score; best = h; }
  }
  return best;
}

Genome Universe::mutate(const Genome &g, float strength) {
  Genome m = g;
  for (int k = 0; k < KINDS; k++) {
    for (int t = 0; t < TRAITS; t++) {
      if (rng.unit() < 0.3f) m.emit[k][t] = (int8_t)clampT(m.emit[k][t] + rng.gauss() * 28.0f * strength, -127.0f, 127.0f);
      if (rng.unit() < 0.3f) m.want[k][t] = (int8_t)clampT(m.want[k][t] + rng.gauss() * 28.0f * strength, -127.0f, 127.0f);
    }
    if (rng.unit() < 0.3f) m.kindShare[k] = (uint8_t)clampT(m.kindShare[k] + rng.gauss() * 40.0f * strength, 4.0f, 255.0f);
  }
  for (int d = 0; d < DIETS; d++)
    if (rng.unit() < 0.4f) m.diet[d] = (uint8_t)clampT(m.diet[d] + rng.gauss() * 32.0f * strength, 0.0f, 255.0f);
  if (rng.unit() < 0.4f) m.armor = (uint8_t)clampT(m.armor + rng.gauss() * 32.0f * strength, 0.0f, 255.0f);
  if (rng.unit() < 0.4f) m.divideAt = (uint8_t)clampT(m.divideAt + rng.gauss() * 24.0f * strength, 20.0f, 255.0f);
  // Hue drifts so relatives look related, with the occasional sport.
  float jump = rng.unit() < 0.2f ? 60.0f : 14.0f;
  m.hue = distinctHue(g.hue, jump);
  int i = rng.below(4);
  m.name[i] = i & 1 ? VOWS[rng.below(5)] : CONS[rng.below(15)];
  return m;
}

// Turn a genome into the numbers the inner loops use.
void Universe::derive(int s) {
  const Genome &g = species[s].g;
  float d[DIETS], sum = 1.0f;
  for (int k = 0; k < DIETS; k++) sum += d[k] = g.diet[k];
  // Specialists out-eat generalists of the same total appetite.
  for (int k = 0; k < DIETS; k++) met[s].eat[k] = powf(d[k] / sum, 1.35f);
  met[s].upkeep = UPKEEP * (1.0f + 0.7f * g.armor / 255.0f + 0.35f * met[s].eat[FLESH]);
  met[s].divideAt = 0.7f + 1.6f * g.divideAt / 255.0f;
  met[s].plague = 0;

  for (int o = 0; o < MAX_SPECIES; o++) {
    if (!species[o].id) continue;
    const Genome &h = species[o].g;
    float dist = 0;
    for (int k = 0; k < KINDS; k++)
      for (int t = 0; t < TRAITS; t++) {
        dist += fabsf((float)g.emit[k][t] - h.emit[k][t]);
        dist += fabsf((float)g.want[k][t] - h.want[k][t]);
      }
    dist /= KINDS * TRAITS * 2 * 127.0f;
    // Close kin do not eat each other.
    float alien = clampT((dist - 0.06f) * 8.0f, 0.0f, 1.0f);
    bite[s][o] = o == s ? 0 : FLESH_RATE * alien * clampT(met[s].eat[FLESH] - 0.14f, 0.0f, 1.0f) * (1.0f - 0.85f * h.armor / 255.0f);
    bite[o][s] = o == s ? 0 : FLESH_RATE * alien * clampT(met[o].eat[FLESH] - 0.14f, 0.0f, 1.0f) * (1.0f - 0.85f * g.armor / 255.0f);
    for (int a = 0; a < KINDS; a++)
      for (int b = 0; b < KINDS; b++) {
        float sh = 0, hs = 0;
        for (int t = 0; t < TRAITS; t++) {
          sh += (float)g.want[a][t] * h.emit[b][t];
          hs += (float)h.want[b][t] * g.emit[a][t];
        }
        pull[s * KINDS + a][o * KINDS + b] = tanhf(sh * (1.0f / 5000.0f));
        pull[o * KINDS + b][s * KINDS + a] = tanhf(hs * (1.0f / 5000.0f));
      }
  }
}

int Universe::freeSlot() const {
  for (int s = 0; s < MAX_SPECIES; s++) if (!species[s].id) return s;
  return -1;
}

int Universe::addSpecies(const Genome &g, uint32_t parent) {
  int s = freeSlot();
  if (s < 0) return -1;
  Species &p = species[s];
  memset(&p, 0, sizeof p);
  p.g = g;
  p.id = ++speciesEver;
  p.parent = parent;
  p.bornAt = seconds();
  derive(s);
  return s;
}

void Universe::spawn(int s, float x, float y, float vx, float vy, float energy) {
  if (count >= MAX_CELLS) return;
  const Genome &g = species[s].g;
  int total = g.kindShare[0] + g.kindShare[1] + g.kindShare[2];
  int pick = rng.below(total > 0 ? total : 1), k = 0;
  while (k < KINDS - 1 && pick >= g.kindShare[k]) pick -= g.kindShare[k++];
  Cell &c = cells[count++];
  c.x = wrapX(x); c.y = wrapY(y); c.vx = vx; c.vy = vy;
  c.energy = energy; c.age = 0; c.sp = s; c.kind = k; c.hurt = 0;
  species[s].pop++;
  if (species[s].pop > species[s].peak) species[s].peak = species[s].pop;
}

int Universe::topSpecies(int rank) const {
  bool used[MAX_SPECIES] = {false};
  int best = -1;
  for (int r = 0; r <= rank; r++) {
    best = -1;
    for (int s = 0; s < MAX_SPECIES; s++)
      if (species[s].id && species[s].pop && !used[s] && (best < 0 || species[s].pop > species[best].pop)) best = s;
    if (best < 0) return -1;
    used[best] = true;
  }
  return best;
}

// ---------------------------------------------------------------------------
// Eras
// ---------------------------------------------------------------------------
void Universe::rollLaws(Laws &l) {
  l.rmin = rng.range(1.5f, 2.3f);
  l.rmax = rng.range(4.8f, 7.4f);
  l.force = rng.range(0.010f, 0.022f);
  l.friction = rng.range(0.86f, 0.945f);
  l.noise = rng.range(0.004f, 0.016f);
  l.light = rng.range(0.75f, 1.15f);
  l.flow = rng.unit() < 0.35f ? 0.0f : rng.range(0.005f, 0.045f);
  l.rot = rng.range(0.00004f, 0.0002f);
  for (int i = 0; i < 3; i++) {
    do {
      l.kx[i] = rng.below(5) - 2;
      l.ky[i] = rng.below(3) - 1;
    } while (!l.kx[i] && !l.ky[i]);
    // One turn takes 3 to 15 minutes.
    l.speed[i] = (rng.unit() < 0.5f ? -1 : 1) / (rng.range(180, 900) * TICKS_PER_SECOND);
  }
  l.hue = rng.next() >> 24;
}

Laws Universe::laws() const {
  if (blend >= 1) return to;
  Laws l = to;
  float b = blend * blend * (3 - 2 * blend), a = 1 - b;
#define MIX(f) l.f = from.f * a + to.f * b
  MIX(rmin); MIX(rmax); MIX(force); MIX(friction); MIX(noise); MIX(light); MIX(flow); MIX(rot);
  for (int i = 0; i < 3; i++) MIX(speed[i]);
#undef MIX
  l.hue = from.hue + (int)((int8_t)(to.hue - from.hue) * b);
  return l;
}

void Universe::refreshLaws() {
  now = laws();
  // Force tables over squared distance, already divided by distance, so the
  // inner loop needs neither a square root nor a division.
  float r2 = now.rmax * now.rmax;
  lutScale = 256.0f / r2;
  for (int i = 0; i <= 256; i++) {
    float d = sqrtf((i + 0.5f) / lutScale);
    if (i == 256) {
      rep[i] = att[i] = 0;
    } else if (d < now.rmin) {
      rep[i] = -0.075f * (1 - d / now.rmin) / d;
      att[i] = 0;
    } else {
      rep[i] = 0;
      float u = (d - now.rmin) / (now.rmax - now.rmin);
      att[i] = u >= 1 ? 0 : now.force * (1 - fabsf(2 * u - 1)) / d;
    }
  }
}

void Universe::newEra(EraCause cause) {
  if (cause != ERA_GENESIS) {
    from = laws();
    // The wave pattern cannot be interpolated; climate() crossfades it.
    if (blend < 0.5f) for (int i = 0; i < 3; i++) { from.kx[i] = to.kx[i]; from.ky[i] = to.ky[i]; }
    rollLaws(to);
    blend = 0;
    eraIndex++;
    emit(Event::ERA, 0, 0, to.hue);
  }
  eraCause = cause;
  eraStart = seconds();
  eraEnd = eraStart + 2 * 3600 + rng.below(6 * 3600);
  eraNameSeed = rng.next();
  stagnation = 0;
  lastTurnover = seconds();
}

void Universe::eraName(char out[17]) const {
  static const char *const A[] = {"LONG", "PALE", "DEEP", "RED", "SLOW", "LAST", "BRIGHT", "QUIET",
                                  "WILD", "COLD", "GOLDEN", "HOLLOW", "SALT", "GREEN", "BLIND", "RISING"};
  static const char *const B[] = {"TIDE", "BLOOM", "HUNGER", "DAWN", "DRIFT", "HUNT", "THAW", "STORM",
                                  "SWARM", "ASH", "REEF", "SLEEP", "EXODUS", "SPRING", "MAZE", "CHOIR"};
  const char *a = A[eraNameSeed & 15], *b = B[(eraNameSeed >> 4) & 15];
  int n = 0;
  while (*a) out[n++] = *a++;
  out[n++] = ' ';
  while (*b) out[n++] = *b++;
  out[n] = 0;
}

// ---------------------------------------------------------------------------
// Genesis
// ---------------------------------------------------------------------------
void Universe::bigBang(uint64_t seed, uint32_t num) {
  memset((void *)this, 0, sizeof *this);
  initTables();
  rng.s = seed ? seed : 0x9E3779B97F4A7C15ULL;
  for (int i = 0; i < 8; i++) rng.next();
  number = num;
  ageSpan = 20;
  rollLaws(to);
  from = to;
  blend = 1;
  for (int i = 0; i < 3; i++) phase[i] = rng.unit();
  refreshLaws();
  for (int i = 0; i < WORLD_AREA; i++) light[0][i] = light[1][i] = 0.8f;
  newEra(ERA_GENESIS);
  nextComet = 1200 + rng.below(2400);
  for (int f = 0; f < 10; f++) {
    int s = addSpecies(randomGenome(), 0);
    for (int i = 0; i < 26; i++) {
      float a = rng.unit(), v = rng.range(0.05f, 0.55f);
      spawn(s, 32 + rng.gauss(), 16 + rng.gauss(), v * wave(a), v * wave(a + 0.25f), rng.range(0.6f, 1.2f));
    }
  }
  emit(Event::IMPACT, 32, 16, to.hue);
}

// ---------------------------------------------------------------------------
// One tick
// ---------------------------------------------------------------------------
void Universe::forces() {
  // Counting sort into buckets, so each row of a neighbourhood is one or two
  // contiguous runs in the sorted arrays.
  uint16_t start[GW * GH + 1];
  memset(start, 0, sizeof start);
  uint8_t bucket[MAX_CELLS];
  for (int i = 0; i < count; i++) {
    int gx = ((int)cells[i].x & (WORLD_W - 1)) / GRID, gy = ((int)cells[i].y & (WORLD_H - 1)) / GRID;
    bucket[i] = gy * GW + gx;
    start[bucket[i] + 1]++;
  }
  for (int b = 0; b < GW * GH; b++) start[b + 1] += start[b];
  uint16_t fillAt[GW * GH];
  memcpy(fillAt, start, sizeof fillAt);
  for (int i = 0; i < count; i++) {
    int j = fillAt[bucket[i]]++;
    order[j] = i;
    sx[j] = cells[i].x; sy[j] = cells[i].y;
    ss[j] = cells[i].sp;
    st[j] = cells[i].sp * KINDS + cells[i].kind;
    gain[j] = wound[j] = 0;
  }

  const float r2 = now.rmax * now.rmax;
  const float scale = lutScale;
  const float keep = now.friction, jitter = now.noise * 0.5f, flow = now.flow;
  // Prey is hard to find in a thin world, so hunters starve before they can
  // finish off the last of it.
  const float hunt = clampT((count - 80) * (1.0f / 160.0f), 0.0f, 1.0f);
  const bool exploding = tick < 90;
  const float w0 = phase[0], w1 = phase[1];

  for (int gy = 0; gy < GH; gy++) for (int gx = 0; gx < GW; gx++) {
    int b = gy * GW + gx;
    if (start[b] == start[b + 1]) continue;

    struct Run { uint16_t a, b; float ox, oy; } runs[10];
    int nr = 0;
    for (int dy = -2; dy <= 2; dy++) {
      int y = gy + dy; float oy = 0;
      if (y < 0) { y += GH; oy = -WORLD_H; } else if (y >= GH) { y -= GH; oy = WORLD_H; }
      int x0 = gx - 2, x1 = gx + 2, row = y * GW;
      if (x0 < 0) {
        runs[nr++] = {start[row + x0 + GW], start[row + GW], -(float)WORLD_W, oy};
        x0 = 0;
      }
      if (x1 >= GW) {
        runs[nr++] = {start[row], start[row + x1 - GW + 1], (float)WORLD_W, oy};
        x1 = GW - 1;
      }
      runs[nr++] = {start[row + x0], start[row + x1 + 1], 0, oy};
    }

    for (int i = start[b]; i < start[b + 1]; i++) {
      float xi = sx[i], yi = sy[i], fx = 0, fy = 0;
      const float *row = pull[st[i]];
      const float *teeth = bite[ss[i]];
      const uint8_t me = ss[i];
      int near = 0, kin = 0, organs = 1 << (st[i] % KINDS);
      for (int r = 0; r < nr; r++) {
        float bx = xi - runs[r].ox, by = yi - runs[r].oy;
        for (int j = runs[r].a, e = runs[r].b; j < e; j++) {
          float dx = sx[j] - bx, dy = sy[j] - by;
          float d2 = dx * dx + dy * dy;
          if (d2 >= r2) continue;
          int q = (int)(d2 * scale);
          float f = rep[q] + row[st[j]] * att[q];
          fx += f * dx; fy += f * dy;
          if (d2 < NEAR_RANGE2 && j != i) {
            near++;
            if (ss[j] == me) { kin++; organs |= 1 << (st[j] - me * KINDS); }
            float t = teeth[ss[j]] * hunt;
            if (t > 0 && d2 < BITE_RANGE2) { gain[i] += t * 0.65f; wound[j] += t; }
          }
        }
      }
      Cell &c = cells[order[i]];
      if (!exploding) { c.vx *= keep; c.vy *= keep; }
      c.vx += fx + (rng.unit() - 0.5f) * 2 * jitter;
      c.vy += fy + (rng.unit() - 0.5f) * 2 * jitter;
      float v2 = c.vx * c.vx + c.vy * c.vy;
      if (v2 > MAX_SPEED * MAX_SPEED) { float k = MAX_SPEED / sqrtf(v2); c.vx *= k; c.vy *= k; }
      float x = c.x + c.vx, y = c.y + c.vy;
      if (flow > 0) {
        // Divergence-free currents: two crossed shear waves.
        x += flow * wave(yi * (1.0f / WORLD_H) + w0 + 4);
        y += flow * wave(xi * (2.0f / WORLD_W) + w1 + 4);
      }
      c.x = wrapX(x); c.y = wrapY(y);
      // Crowding is stifling: this is what limits blob size.
      gain[i] -= near > 8 ? UPKEEP * 0.20f * (near - 8) : 0;
      // Division of labour: a cell touching the other kinds of its own species
      // lives cheaper, so bodies with several tissues out-compete lone cells.
      gain[i] += UPKEEP * (organs == 7 ? 0.55f : (organs & (organs - 1)) ? 0.15f : -0.5f);
      if (kin > 2) wound[i] *= 0.5f; // safety in numbers
    }
  }
}

void Universe::live() {
  float pressure = (float)count / MAX_CELLS;
  pressure = 1 + 4 * pressure * pressure * pressure * pressure * pressure * pressure;
  for (int j = 0; j < count; j++) {
    Cell &c = cells[order[j]];
    c.energy += gain[j] - wound[j];
    if (wound[j] > 0) c.hurt = 30; else if (c.hurt) c.hurt--;
  }

  for (int i = 0; i < count; i++) {
    Cell &c = cells[i];
    const Metabolism &m = met[c.sp];
    int p = pixelAt(c.x, c.y);
    // Moving cells sweep up more than ones that sit in their own shade.
    float v = fabsf(c.vx) + fabsf(c.vy);
    float sweep = BITE_RATE * (0.65f + (v < 0.2f ? v * 3.5f : 0.7f));
    float a0 = light[0][p] * sweep * m.eat[0], a1 = light[1][p] * sweep * m.eat[1];
    float a = a0 + a1;
    float b = detritus[p] * sweep * 1.3f * m.eat[DETRITUS];
    light[0][p] -= a0; light[1][p] -= a1;
    detritus[p] += a * 0.18f - b; // grazing leaves crumbs for scavengers
    c.energy += a * 0.82f + b * 0.8f - m.upkeep * pressure;
    if (((tick + i) & 15) == 0 && c.age < 65535) c.age++;

    // Old age starts to bite after three minutes.
    float hazard = m.plague;
    if (c.age > 675) hazard += (c.age - 675) * 4e-7f;
    bool dies = c.energy <= 0 || (hazard > 0 && rng.unit() < hazard);
    if (dies) {
      float left = clampT(c.energy, 0.0f, 2.0f) * 0.8f + 0.35f;
      float d = detritus[p] + left;
      detritus[p] = d > 3 ? 3 : d;
      if (c.energy <= 0 && c.hurt) {
        kills++;
        emit(Event::KILL, c.x, c.y, species[c.sp].g.hue);
      }
      deaths++;
      species[c.sp].pop--;
      cells[i] = cells[--count];
      i--;
      continue;
    }

    if (c.energy > m.divideAt && count < MAX_CELLS) {
      int s = c.sp;
      if (rng.unit() < MUTATION_CHANCE) {
        int n = addSpecies(mutate(species[s].g, rng.unit() < 0.1f ? 2.5f : 1.0f), species[s].id);
        if (n >= 0) { s = n; emit(Event::SPECIATION, c.x, c.y, species[n].g.hue); }
      }
      float half = c.energy * 0.46f, ang = rng.unit();
      c.energy = half;
      births++;
      spawn(s, c.x + 0.9f * wave(ang), c.y + 0.9f * wave(ang + 0.25f), c.vx, c.vy, half);
    }
  }
}

// Fields: four rows per tick, so the whole map refreshes every eight.
void Universe::climate() {
  for (int i = 0; i < 3; i++) {
    phase[i] += now.speed[i];
    if (phase[i] < 0) phase[i] += 1;
    if (phase[i] >= 1) phase[i] -= 1;
  }
  int y0 = (tick & 7) * 4;
  // An empty world lies fallow and grows rich; a crowded one is worn thin.
  float fertility = clampT(1.9f - count * (1.0f / 170.0f), 0.12f, 1.6f);
  float grow = LIGHT_REGROW * 8 * fertility, rotk = 1 - now.rot * 8;
  float b = blend * blend * (3 - 2 * blend);
  for (int y = y0; y < y0 + 4; y++) {
    float *L0 = light[0] + y * WORLD_W, *L1 = light[1] + y * WORLD_W, *D = detritus + y * WORLD_W;
    const float *Du = detritus + ((y + WORLD_H - 1) & (WORLD_H - 1)) * WORLD_W;
    const float *Dd = detritus + ((y + 1) & (WORLD_H - 1)) * WORLD_W;
    float left = D[WORLD_W - 1], first = D[0];
    for (int x = 0; x < WORLD_W; x++) {
      float w[3];
      for (int i = 0; i < 3; i++) {
        w[i] = wave(to.kx[i] * x * (1.0f / WORLD_W) + to.ky[i] * y * (1.0f / WORLD_H) + phase[i] + 8);
        if (b < 1) w[i] = w[i] * b + (1 - b) * wave(from.kx[i] * x * (1.0f / WORLD_W) + from.ky[i] * y * (1.0f / WORLD_H) + phase[i] + 8);
      }
      // Two colours of sunlight. Each falls in bright islands on a dim sea,
      // mostly where the other does not, so there are two ways to be a plant.
      for (int k = 0; k < 2; k++) {
        float s = k ? w[2] - w[0] - 0.5f * w[1] : w[0] + w[1] + 0.3f * w[2];
        float u = clampT(0.36f + 0.38f * s, 0.0f, 1.0f);
        float cap = now.light * (0.05f + 1.0f * u * u * (3 - 2 * u));
        float *L = k ? L1 : L0;
        L[x] += (cap - L[x]) * grow;
      }
      float right = x + 1 < WORLD_W ? D[x + 1] : first, mid = D[x];
      D[x] = (mid + 0.012f * (left + right + Du[x] + Dd[x] - 4 * mid)) * rotk;
      left = mid;
    }
  }
}

// ---------------------------------------------------------------------------
// Meteors and comets
// ---------------------------------------------------------------------------
void Universe::throwMeteor() {
  if (meteor.ticksLeft) return;
  memset(&meteor, 0, sizeof meteor);
  meteor.ticksLeft = 70;
  float tx = rng.range(0, WORLD_W), ty = rng.range(6, WORLD_H - 2);
  meteor.vx = rng.range(0.35f, 0.8f) * (rng.unit() < 0.5f ? -1 : 1);
  meteor.vy = rng.range(0.25f, 0.5f);
  meteor.x = tx - meteor.vx * 70;
  meteor.y = ty - meteor.vy * 70;
  meteor.hue = 18;
}

// Life from elsewhere: a descendant of the fossil record, or something new.
void Universe::sendComet(float strength) {
  if (meteor.ticksLeft) return;
  throwMeteor();
  meteor.carriesLife = 1;
  meteor.seed = fossilCount && rng.unit() < 0.7f ? mutate(fossils[rng.below(fossilCount)], strength) : randomGenome();
  meteor.hue = meteor.seed.hue;
}

void Universe::moveMeteor() {
  if (!meteor.ticksLeft) return;
  meteor.x += meteor.vx; meteor.y += meteor.vy;
  if (--meteor.ticksLeft) return;
  float mx = wrapX(fmodf(meteor.x + 4 * WORLD_W, WORLD_W)), my = wrapY(fmodf(meteor.y + 4 * WORLD_H, WORLD_H));
  bool life = meteor.carriesLife;
  float killR = life ? 2.5f : 5.0f, pushR = life ? 7.0f : 15.0f;
  int mutants = life ? 0 : 3;
  for (int i = 0; i < count; i++) {
    Cell &c = cells[i];
    float dx = c.x - mx, dy = c.y - my;
    if (dx > 32) dx -= 64;
    if (dx < -32) dx += 64;
    if (dy > 16) dy -= 32;
    if (dy < -16) dy += 32;
    float d = sqrtf(dx * dx + dy * dy) + 0.01f;
    if (d < killR) c.energy = -0.001f;
    else if (d < pushR) {
      float k = 1.6f * (1 - d / pushR) / d;
      c.vx += dx * k; c.vy += dy * k;
      // Radiation: survivors near the crater found new species.
      if (mutants && d < 9 && rng.unit() < 0.2f) {
        int s = addSpecies(mutate(species[c.sp].g, 2.0f), species[c.sp].id);
        if (s >= 0) {
          species[c.sp].pop--;
          c.sp = s;
          species[s].pop = species[s].peak = 1;
          c.energy = 1.2f;
          emit(Event::SPECIATION, c.x, c.y, species[s].g.hue);
        }
        mutants--;
      }
    }
  }
  for (int y = -5; y <= 5; y++) for (int x = -5; x <= 5; x++) {
    float d2 = x * x + y * y;
    if (d2 > 25) continue;
    int p = pixelAt(mx + x + WORLD_W, my + y + WORLD_H);
    detritus[p] += life ? 0.2f : 0.5f;
    for (int k = 0; k < 2; k++) light[k][p] = life ? light[k][p] + 0.3f : light[k][p] * 0.3f;
  }
  if (life) {
    int s = addSpecies(meteor.seed, 0);
    if (s >= 0) for (int i = 0; i < 22; i++) {
      float a = rng.unit(), v = rng.range(0.05f, 0.4f);
      spawn(s, mx + rng.gauss(), my + rng.gauss(), v * wave(a), v * wave(a + 0.25f), 1.0f);
    }
  }
  emit(life ? Event::SEEDED : Event::IMPACT, mx, my, meteor.hue);
}

// ---------------------------------------------------------------------------
// Housekeeping, once a second
// ---------------------------------------------------------------------------
void Universe::chartColumn(uint8_t *col) const {
  // Stack by hue so relatives form coherent bands; height is population.
  int idx[MAX_SPECIES], n = 0;
  for (int s = 0; s < MAX_SPECIES; s++) if (species[s].id && species[s].pop) idx[n++] = s;
  for (int i = 1; i < n; i++)
    for (int j = i; j > 0 && species[idx[j]].g.hue < species[idx[j - 1]].g.hue; j--) { int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t; }
  memset(col, 0, CHART_ROWS);
  int h = clampT(count * CHART_ROWS / 330, count ? 1 : 0, CHART_ROWS);
  int y0 = (CHART_ROWS - h) / 2, acc = 0, i = 0;
  for (int y = 0; y < h; y++) {
    int target = (2 * y + 1) * count / (2 * h);
    while (i < n - 1 && acc + species[idx[i]].pop <= target) acc += species[idx[i++]].pop;
    uint8_t hue = species[idx[i]].g.hue;
    col[y0 + y] = hue ? hue : 1;
  }
}

void Universe::everySecond() {
  uint32_t t = seconds();

  // Vital signs
  float sp = 0;
  for (int i = 0; i < count; i++) sp += fabsf(cells[i].vx) + fabsf(cells[i].vy);
  sp = count ? sp / count : 0;
  speedAvg += (sp - speedAvg) * 0.05f;
  int top = 0;
  livingSpecies = 0;
  for (int s = 0; s < MAX_SPECIES; s++) {
    Species &p = species[s];
    if (!p.id) continue;
    if (p.pop == 0) {
      if (p.peak >= 60) {
        int f = fossilCount < FOSSILS ? fossilCount++ : rng.below(FOSSILS);
        fossils[f] = p.g;
      }
      p.id = 0;
      continue;
    }
    if (p.pop >= 5) livingSpecies++;
    if (p.pop > top) top = p.pop;
    // Kill-the-winner: disease finds whoever is most common.
    float share = (float)p.pop / (count > 100 ? count : 100);
    float over = share - 0.20f;
    met[s].plague = over > 0 ? over * over * 0.0018f : 0;
    if (!p.prominent && p.pop >= 40 && p.pop * 8 > count) {
      p.prominent = 1;
      lastTurnover = t;
    }
  }
  topShare += ((count ? (float)top / count : 1) - topShare) * 0.05f;

  // Charts
  if (t % 60 == 0) {
    if (hourCols == CHART_COLS) { memmove(hour[0], hour[1], sizeof hour - CHART_ROWS); hourCols--; }
    chartColumn(hour[hourCols++]);
  }
  if (t % ageSpan == 0) {
    if (ageCols == CHART_COLS) {
      for (int c = 0; c < CHART_COLS / 2; c++) memcpy(ages[c], ages[c * 2 + 1], CHART_ROWS);
      ageCols = CHART_COLS / 2;
      ageSpan *= 2;
    }
    if (t % ageSpan == 0) chartColumn(ages[ageCols++]);
  }

  // Dullness accumulates and decays; enough of it ends the era.
  bool still = speedAvg < 0.012f, monopoly = topShare > 0.72f, stale = t - lastTurnover > 3600;
  stagnation += (still || monopoly || stale) ? 1 : -2;
  if (stagnation < 0) stagnation = 0;

  uint32_t eraAge = t - eraStart;
  if (count < 40) {
    // Near extinction. Life arrives from outside, again and again if needed;
    // if it gets worse than that, the old order is over.
    if (count < 26 && eraAge > 600) newEra(ERA_COLLAPSE);
    if (!meteor.ticksLeft) sendComet(1.5f);
  } else if (eraAge > 600 && stagnation > 600) {
    newEra(monopoly ? ERA_MONOPOLY : ERA_STASIS);
    nextComet = t + 60;
  } else if (t >= eraEnd) {
    newEra(ERA_AGE);
    nextComet = t + 90;
  }
  if (t >= nextComet) {
    if (rng.unit() < 0.7f) sendComet(2.0f); else throwMeteor();
    nextComet = t + 1200 + rng.below(3000);
  }
}

void Universe::step() {
  if (blend < 1) {
    blend += 1.0f / ERA_BLEND_TICKS;
    if (blend > 1) blend = 1;
    if ((tick & 63) == 0 || blend == 1) refreshLaws();
  }
  climate();
  forces();
  live();
  moveMeteor();
  tick++;
  if (tick % TICKS_PER_SECOND == 0) everySecond();
}

// ---------------------------------------------------------------------------
// Save and load. Structs go in as laid out in memory; the host tools and the
// ESP32-S3 agree on that (both little-endian, natural alignment). Bump
// SAVE_VERSION whenever a stored struct or the order below changes.
// ---------------------------------------------------------------------------
static const uint32_t SAVE_VERSION = 1;

namespace {
struct Out {
  uint8_t *p; size_t cap, n; bool ok;
  void raw(const void *d, size_t l) { if (n + l > cap) { ok = false; return; } memcpy(p + n, d, l); n += l; }
  template <class T> void v(const T &x) { raw(&x, sizeof x); }
};
struct In {
  const uint8_t *p; size_t cap, n; bool ok;
  void raw(void *d, size_t l) { if (n + l > cap) { ok = false; memset(d, 0, l); return; } memcpy(d, p + n, l); n += l; }
  template <class T> void v(T &x) { raw(&x, sizeof x); }
};
} // namespace

// Everything stored verbatim, listed once for both directions.
template <class IO, class U> static void header(IO &io, U &u) {
  io.v(u.number); io.v(u.tick); io.v(u.eraIndex); io.v(u.eraStart); io.v(u.eraEnd);
  io.v(u.eraCause); io.v(u.eraNameSeed);
  io.v(u.births); io.v(u.deaths); io.v(u.kills); io.v(u.speciesEver);
  io.v(u.from); io.v(u.to); io.v(u.blend);
  io.v(u.fossils); io.v(u.fossilCount);
  io.v(u.hour); io.v(u.ages); io.v(u.hourCols); io.v(u.ageCols); io.v(u.ageSpan);
  io.v(u.speedAvg); io.v(u.topShare); io.v(u.stagnation);
}

size_t Universe::save(uint8_t *out, size_t cap) const {
  Out o = {out, cap, 0, true};
  o.v(SAVE_VERSION);
  header(o, *this);
  o.v(rng.s); o.v(phase); o.v(lastTurnover); o.v(nextComet);
  for (int s = 0; s < MAX_SPECIES; s++) o.v(species[s]);
  uint16_t n = count;
  o.v(n);
  for (int i = 0; i < count; i++) {
    const Cell &c = cells[i];
    uint16_t x = (uint16_t)(c.x * 1023.0f), y = (uint16_t)(c.y * 2047.0f);
    int8_t vx = (int8_t)clampT(c.vx * 220.0f, -127.0f, 127.0f), vy = (int8_t)clampT(c.vy * 220.0f, -127.0f, 127.0f);
    uint8_t e = (uint8_t)clampT(c.energy * 100.0f + 0.5f, 0.0f, 255.0f), t = c.sp * KINDS + c.kind;
    o.v(x); o.v(y); o.v(vx); o.v(vy); o.v(e); o.v(t); o.v(c.age);
  }
  for (int k = 0; k < 2; k++) for (int i = 0; i < WORLD_AREA; i++) { uint8_t q = (uint8_t)clampT(light[k][i] * 128.0f + 0.5f, 0.0f, 255.0f); o.v(q); }
  for (int i = 0; i < WORLD_AREA; i++) { uint8_t q = (uint8_t)clampT(detritus[i] * 80.0f + 0.5f, 0.0f, 255.0f); o.v(q); }
  return o.ok ? o.n : 0;
}

bool Universe::load(const uint8_t *in, size_t len) {
  memset((void *)this, 0, sizeof *this);
  initTables();
  In r = {in, len, 0, true};
  uint32_t version;
  r.v(version);
  if (version != SAVE_VERSION) return false;
  header(r, *this);
  r.v(rng.s); r.v(phase); r.v(lastTurnover); r.v(nextComet);
  for (int s = 0; s < MAX_SPECIES; s++) { r.v(species[s]); species[s].pop = 0; }
  uint16_t n;
  r.v(n);
  if (!r.ok || n > MAX_CELLS || hourCols > CHART_COLS || ageCols > CHART_COLS || !ageSpan || fossilCount > FOSSILS || !rng.s) return false;
  for (int i = 0; i < n; i++) {
    uint16_t x, y, age; int8_t vx, vy; uint8_t e, t;
    r.v(x); r.v(y); r.v(vx); r.v(vy); r.v(e); r.v(t); r.v(age);
    if (!r.ok || t >= MAX_TYPES || !species[t / KINDS].id) return false;
    Cell &c = cells[count++];
    c.x = x / 1023.0f; c.y = y / 2047.0f; c.vx = vx / 220.0f; c.vy = vy / 220.0f;
    c.x = wrapX(c.x); c.y = wrapY(c.y);
    c.energy = e / 100.0f; c.age = age; c.sp = t / KINDS; c.kind = t % KINDS;
    species[c.sp].pop++;
  }
  for (int k = 0; k < 2; k++) for (int i = 0; i < WORLD_AREA; i++) { uint8_t q; r.v(q); light[k][i] = q / 128.0f; }
  for (int i = 0; i < WORLD_AREA; i++) { uint8_t q; r.v(q); detritus[i] = q / 80.0f; }
  if (!r.ok) return false;
  for (int s = 0; s < MAX_SPECIES; s++) if (species[s].id) derive(s);
  refreshLaws();
  return true;
}
