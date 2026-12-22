// Kills every cell and checks that life returns and a new era is declared.
#include <stdio.h>
#include "../src/universe.h"
static Universe u;
int main() {
  int bad = 0;
  for (int seed = 1; seed <= 8; seed++) {
    u.bigBang(seed * 101, 1);
    for (int i = 0; i < 60 * 700; i++) u.step();
    for (int i = 0; i < u.count; i++) u.cells[i].energy = -10;
    u.step();
    int after = u.count, back = -1;
    uint32_t era = u.eraIndex;
    for (int s = 1; s <= 3600 && back < 0; s++) {
      for (int i = 0; i < 60; i++) u.step();
      if (u.count >= 60) back = s;
    }
    printf("seed %d: %d cells left, 60 again after %d s, new era: %s\n", seed, after, back, u.eraIndex > era && u.eraCause == ERA_COLLAPSE ? "yes" : "NO");
    bad += back < 0 || u.eraIndex == era;
  }
  return bad;
}
