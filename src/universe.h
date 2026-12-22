// The simulation. Portable C++: no Arduino or ESP32 dependency, so the same
// code runs on the panel and in the host tools (see host/).
//
// The world is a 64x32 torus holding up to MAX_CELLS living cells. Each cell
// belongs to a species; a species is a genome. Cells push and pull on each
// other as their genomes dictate, eat, divide, mutate and die.
#pragma once

#include <stddef.h>
#include <stdint.h>

static const int WORLD_W = 64;
static const int WORLD_H = 32;
static const int WORLD_AREA = WORLD_W * WORLD_H;
static const int MAX_CELLS = 600;
static const int MAX_SPECIES = 24;
static const int KINDS = 3;  // cell types inside one organism
enum Diet { LIGHT_A, LIGHT_B, DETRITUS, FLESH, DIETS };
static const int TRAITS = 4; // dimensions of "smell" space
static const int MAX_TYPES = MAX_SPECIES * KINDS;
static const int FOSSILS = 12;
static const int CHART_COLS = 64;
static const int CHART_ROWS = 32;
static const uint32_t TICKS_PER_SECOND = 60;

// Heritable. Everything is a byte so checkpoints reproduce it exactly.
struct Genome {
  int8_t emit[KINDS][TRAITS]; // what each kind of cell smells like
  int8_t want[KINDS][TRAITS]; // what each kind is drawn to (negative: flees)
  uint8_t kindShare[KINDS];   // how often a daughter becomes each kind
  uint8_t diet[DIETS];        // relative investment in each food
  uint8_t armor;              // resists predators, costs upkeep
  uint8_t divideAt;           // energy needed to divide
  uint8_t hue;
  char name[6];               // drifts along with the genes
};

struct Species {
  Genome g;
  uint32_t id; // 0 = free slot
  uint32_t parent;
  uint32_t bornAt; // seconds of universe age
  uint16_t pop;
  uint16_t peak;
  uint8_t prominent; // has ever been an eighth of all life
};

struct Cell {
  float x, y, vx, vy;
  float energy;
  uint16_t age; // units of 16 ticks
  uint8_t sp;
  uint8_t kind;
  uint8_t hurt; // ticks since bitten, counting down from 30
};

// The physics and climate of an era. Eras blend from one set to the next.
struct Laws {
  float rmin, rmax;  // repulsion core and interaction range, pixels
  float force;       // strength of attraction
  float friction;    // velocity kept per tick
  float noise;       // thermal jitter
  float light;       // energy supply
  float flow;        // strength of the currents
  float rot;         // detritus decay per tick
  int8_t kx[3], ky[3]; // climate waves (integers, so they fit the torus)
  float speed[3];    // their phase speed, turns per tick
  uint8_t hue;       // tint of the light field
};

enum EraCause : uint8_t { ERA_GENESIS, ERA_AGE, ERA_STASIS, ERA_MONOPOLY, ERA_COLLAPSE };

struct Meteor {
  float x, y, vx, vy;
  int16_t ticksLeft; // 0 = none
  uint8_t carriesLife;
  uint8_t hue;
  Genome seed;
};

struct Event {
  enum Type : uint8_t { NONE, IMPACT, SEEDED, SPECIATION, KILL, ERA } type;
  uint8_t hue;
  float x, y;
};

struct RNG {
  uint64_t s;
  uint32_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return (uint32_t)((s * 0x2545F4914F6CDD1DULL) >> 32);
  }
  float unit() { return (next() >> 8) * (1.0f / 16777216.0f); } // [0,1)
  float range(float a, float b) { return a + (b - a) * unit(); }
  float gauss() { return (unit() + unit() + unit() + unit() - 2.0f) * 1.732f; }
  int below(int n) { return (int)(((uint64_t)next() * (uint32_t)n) >> 32); }
};

class Universe {
public:
  // --- control -----------------------------------------------------------
  void bigBang(uint64_t seed, uint32_t number);
  void step();
  void throwMeteor(); // the gentle button

  // --- persistence -------------------------------------------------------
  static const size_t SAVE_MAX = 20000;
  size_t save(uint8_t *out, size_t cap) const; // 0 if cap is too small
  bool load(const uint8_t *in, size_t len);    // false leaves an unusable world

  // --- state the renderer and the host tools read ------------------------
  uint32_t number;       // which universe this is, counting big bangs
  uint64_t tick;         // simulation steps since the big bang
  uint32_t eraIndex;
  uint32_t eraStart;     // second the era began
  uint32_t eraEnd;       // latest second it will last to
  EraCause eraCause;
  uint32_t eraNameSeed;
  uint32_t births, deaths, kills, speciesEver;

  Cell cells[MAX_CELLS];
  int count;
  Species species[MAX_SPECIES];
  int livingSpecies;     // species with at least 5 cells
  float light[2][WORLD_AREA];
  float detritus[WORLD_AREA];
  Laws from, to;
  float blend;           // 0..1 progress from `from` to `to`
  Meteor meteor;

  Genome fossils[FOSSILS];
  uint8_t fossilCount;

  // Stacked population by hue; 0 = empty. Oldest column first.
  uint8_t hour[CHART_COLS][CHART_ROWS];
  uint8_t ages[CHART_COLS][CHART_ROWS];
  uint8_t hourCols, ageCols;
  uint32_t ageSpan;      // seconds per column of `ages`; doubles when full

  // Vital signs, smoothed
  float speedAvg, topShare;
  float stagnation;      // seconds of accumulated dullness

  Event events[16];
  uint8_t eventHead;     // total events written, wraps

  uint32_t seconds() const { return (uint32_t)(tick / TICKS_PER_SECOND); }
  int topSpecies(int rank) const; // slot of the rank-th most populous, or -1
  void eraName(char out[17]) const;
  Laws laws() const;

private:
  RNG rng;
  float phase[3];
  uint32_t lastTurnover; // second a new species last became prominent
  uint32_t nextComet;

  // Derived, rebuilt from genomes
  float pull[MAX_TYPES][MAX_TYPES];
  float bite[MAX_SPECIES][MAX_SPECIES];
  struct Metabolism { float eat[DIETS]; float upkeep; float divideAt; float plague; } met[MAX_SPECIES];
  Laws now;
  float rep[257], att[257], lutScale;
  float flowSin[256];

  // Scratch for the neighbour search
  float sx[MAX_CELLS], sy[MAX_CELLS], gain[MAX_CELLS], wound[MAX_CELLS];
  uint8_t st[MAX_CELLS], ss[MAX_CELLS];
  uint16_t order[MAX_CELLS];

  void refreshLaws();
  void rollLaws(Laws &l);
  void newEra(EraCause cause);
  void derive(int slot);
  int freeSlot() const;
  int addSpecies(const Genome &g, uint32_t parent);
  Genome randomGenome();
  uint8_t distinctHue(uint8_t around, float spread);
  Genome mutate(const Genome &g, float strength);
  void spawn(int slot, float x, float y, float vx, float vy, float energy);
  void forces();
  void live();
  void climate();
  void everySecond();
  void moveMeteor();
  void sendComet(float strength);
  void chartColumn(uint8_t *col) const;
  void emit(Event::Type t, float x, float y, uint8_t hue);
  float wave(float turns) const { return flowSin[(uint8_t)(int)(turns * 256.0f)]; }
  void initTables();
};
