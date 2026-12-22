// Host harness: run the universe far faster than real time, log its vital
// signs and dump rendered frames.
//   sim <seed> <days> [log_minutes] [frame_dir frame_minutes] [clip_start_min clip_frames clip_step]
#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "../src/renderer.h"

static Universe u;
static Renderer r;

// Mean behavioural genome of everything alive.
struct Mean { float t[KINDS * TRAITS * 2 + DIETS]; };
static Mean meanGenome() {
  Mean m = {};
  for (int i = 0; i < u.count; i++) {
    const Genome &g = u.species[u.cells[i].sp].g;
    int n = 0;
    for (int k = 0; k < KINDS; k++) for (int t = 0; t < TRAITS; t++) { m.t[n++] += g.emit[k][t]; m.t[n++] += g.want[k][t]; }
    for (int d = 0; d < DIETS; d++) m.t[n++] += g.diet[d];
  }
  for (float &x : m.t) x /= u.count + 1e-6f;
  return m;
}
// Distance to the most similar world seen at least three hours earlier. If the
// universe only ever revisited old states this would fall to zero.
static float novelty(std::vector<Mean> &past, int lag) {
  Mean m = meanGenome();
  float best = -1;
  for (int i = 0; i + lag < (int)past.size(); i++) {
    float d = 0;
    for (size_t k = 0; k < sizeof m.t / sizeof m.t[0]; k++) d += fabsf(m.t[k] - past[i].t[k]);
    d /= sizeof m.t / sizeof m.t[0];
    if (best < 0 || d < best) best = d;
  }
  past.push_back(m);
  return best;
}

static void ppm(const std::string &path) {
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) { perror(path.c_str()); exit(1); }
  fprintf(f, "P6 %d %d 255\n", WORLD_W, WORLD_H);
  fwrite(r.frame, 1, sizeof r.frame, f);
  fclose(f);
}

int main(int c, char **v) {
  setvbuf(stdout, 0, _IOLBF, 0);
  uint64_t seed = c > 1 ? strtoull(v[1], 0, 0) : 1;
  double days = c > 2 ? atof(v[2]) : 0.1;
  double logMin = c > 3 ? atof(v[3]) : 10;
  const char *dir = c > 5 ? v[4] : nullptr;
  uint64_t every = c > 5 ? (uint64_t)(atof(v[5]) * 60 * 60) : 0;
  uint64_t clipAt = c > 8 ? (uint64_t)(atof(v[6]) * 3600) : ~0ull;
  int clipN = c > 8 ? atoi(v[7]) : 0, clipStep = c > 8 ? atoi(v[8]) : 1;
  static const char *cause[] = {"genesis", "age", "stasis", "monopoly", "collapse"};

  u.bigBang(seed * 7919 + 13, 1);
  r.begin();
  r.bang();
  uint64_t total = (uint64_t)(days * 86400 * TICKS_PER_SECOND), logT = (uint64_t)(logMin * 3600);
  uint32_t era = 0, clip = 0;
  int minPop = 9999;
  double popSum = 0; uint64_t popN = 0;
  auto t0 = std::chrono::steady_clock::now();
  BangPrompt none = {0, false, 0};
  char name[256];
  std::vector<Mean> past;
  for (uint64_t i = 0; i < total; i++) {
    u.step();
    if (u.count < minPop) minPop = u.count;
    popSum += u.count; popN++;
    // Warm the renderer up for two seconds before every still.
    if (every && u.tick > 200 && (u.tick % every) > every - 120) {
      r.capture(u); r.draw(none);
      if (u.tick % every == every - 1) { snprintf(name, sizeof name, "%s/s%llu_%08llu.ppm", dir, (unsigned long long)seed, (unsigned long long)(u.tick / 60)); ppm(name); }
    }
    if (u.tick + 120 >= clipAt && clip < (uint32_t)clipN * clipStep + 120) {
      r.capture(u); r.draw(none);
      if (clip >= 120 && (clip - 120) % clipStep == 0) { snprintf(name, sizeof name, "%s/clip%llu_%05u.ppm", dir, (unsigned long long)seed, (clip - 120) / clipStep); ppm(name); }
      clip++;
    }
    if (u.eraIndex != era) {
      era = u.eraIndex;
      char n[17]; u.eraName(n);
      printf("%7.2fh  ERA %u '%s' cause=%s\n", u.tick / 216000.0, era + 1, n, cause[u.eraCause]);
    }
    if (u.tick % logT == 0) {
      float L = 0, D = 0;
      for (int k = 0; k < WORLD_AREA; k++) { L += u.light[0][k] + u.light[1][k]; D += u.detritus[k]; }
      int a = u.topSpecies(0);
      float eat[4] = {0, 0, 0, 0}, arm = 0;
      for (int k = 0; k < u.count; k++) { const Genome &g = u.species[u.cells[k].sp].g; float s = g.diet[0] + g.diet[1] + g.diet[2] + g.diet[3] + 1.f; for (int d = 0; d < 4; d++) eat[d] += g.diet[d] / s; arm += g.armor; }
      printf("%7.2fh pop=%3d (min %3d avg %3.0f) sp=%2d top=%.2f %s v=%.3f stag=%4.0f L=%.2f D=%.2f diet=%.2f/%.2f/%.2f/%.2f arm=%.0f nov=%.1f births=%u kills=%u ever=%u\n",
             u.tick / 216000.0, u.count, minPop, popSum / popN, u.livingSpecies, u.topShare, a >= 0 ? u.species[a].g.name : "-", u.speedAvg, u.stagnation,
             L / WORLD_AREA, D / WORLD_AREA, eat[0] / (u.count + .01f), eat[1] / (u.count + .01f), eat[2] / (u.count + .01f), eat[3] / (u.count + .01f), arm / (u.count + .01f), novelty(past, (int)(180 / logMin)), u.births, u.kills, u.speciesEver);
      minPop = 9999; popSum = popN = 0;
    }
  }
  double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  printf("%.0f steps/s, %.0fx real time\n", total / s, total / s / 60);
}
