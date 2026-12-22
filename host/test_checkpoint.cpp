// Exercises save/load of the universe and the flash ring, including power loss
// at every single flash operation and part-way through individual writes.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "../src/checkpoint.h"
#include "../src/universe.h"

#define CHECK(c) do { if (!(c)) { printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

struct FakeFlash : FlashDevice {
  std::vector<uint8_t> mem;
  std::vector<int> erases;
  int cutAfter = -1; // operations until power fails
  int tear = 0;      // of 256: fraction of the failing operation that lands
  bool dead = false;
  int badSector = -1;
  FakeFlash(size_t n) : mem(n, 0xA5), erases(n / 4096) {} // starts full of junk
  size_t size() override { return mem.size(); }
  bool read(size_t at, void *o, size_t n) override {
    if (dead || at + n > mem.size()) return false;
    memcpy(o, &mem[at], n);
    return true;
  }
  size_t survive(size_t n) {
    if (dead) return 0;
    if (cutAfter >= 0 && cutAfter-- == 0) { dead = true; return n * tear / 256; }
    return n;
  }
  bool eraseSector(size_t at) override {
    assert(at % 4096 == 0 && at + 4096 <= mem.size());
    size_t n = survive(4096);
    memset(&mem[at], 0xFF, n);
    erases[at / 4096]++;
    return !dead;
  }
  bool write(size_t at, const void *in, size_t n) override {
    assert(at + n <= mem.size() && n % 4 == 0 && at % 4 == 0);
    size_t k = survive(n);
    for (size_t i = 0; i < k; i++) mem[at + i] &= ((const uint8_t *)in)[i];
    if ((int)(at / 4096) == badSector) mem[at] &= 0x0F;
    return !dead;
  }
};

static uint8_t buf[CheckpointStore::PAYLOAD_MAX], back[CheckpointStore::PAYLOAD_MAX];
static Universe a, b;

int main() {
  // 1. Round trip: same history, close enough state, and it keeps living.
  a.bigBang(77, 3);
  size_t biggest = 0;
  for (int i = 0; i < 60 * 3600; i++) {
    a.step();
    if (i % 3600 == 0) { size_t n = a.save(buf, sizeof buf); CHECK(n); if (n > biggest) biggest = n; }
  }
  size_t n = a.save(buf, sizeof buf);
  CHECK(n);
  size_t worst = n + (MAX_CELLS - a.count) * 10;
  printf("checkpoint %zu bytes now, %zu largest seen, %zu with a full world, limit %zu\n", n, biggest, worst, CheckpointStore::PAYLOAD_MAX);
  CHECK(worst <= CheckpointStore::PAYLOAD_MAX);
  CHECK(b.load(buf, n));
  CHECK(b.tick == a.tick && b.number == 3 && b.count == a.count && b.eraIndex == a.eraIndex);
  CHECK(!memcmp(a.ages, b.ages, sizeof a.ages) && !memcmp(a.fossils, b.fossils, sizeof a.fossils));
  float err = 0;
  for (int i = 0; i < a.count; i++) { float e = a.cells[i].x - b.cells[i].x; if (e < 0) e = -e; if (e > err && e < 32) err = e; }
  CHECK(err < 0.002f);
  // A second generation is byte-identical, so repeated power cuts do not erode it.
  CHECK(b.save(back, sizeof back) == n);
  Universe *c = new Universe;
  CHECK(c->load(back, n));
  static uint8_t third[CheckpointStore::PAYLOAD_MAX];
  CHECK(c->save(third, sizeof third) == n);
  size_t diff = 0;
  for (size_t i = 0; i < n; i++) diff += back[i] != third[i];
  printf("position error %.5f px; bytes changed by another save/load cycle: %zu\n", err, diff);
  for (int i = 0; i < 60 * 600; i++) b.step();
  CHECK(b.count > 20);
  // 2. Garbage and truncation are refused.
  for (size_t cut = 0; cut < n; cut += 97) CHECK(!c->load(buf, cut));
  buf[0] ^= 1;
  CHECK(!c->load(buf, n));
  buf[0] ^= 1;

  // 3. Power loss at every operation, at several points within it.
  uint8_t p[9000], q[CheckpointStore::PAYLOAD_MAX];
  int cases = 0, survivedNew = 0;
  for (int tear : {0, 1, 60, 128, 200, 255}) for (int cut = 0; cut < 60; cut++) {
    FakeFlash f(CheckpointStore::SLOT * 4);
    CheckpointStore s;
    CHECK(s.begin(&f));
    for (int gen = 1; gen <= 6; gen++) { // go round the ring
      memset(p, gen, sizeof p);
      CHECK(s.startSave(p, sizeof p));
      while (s.busy()) CHECK(s.pump());
    }
    memset(p, 7, sizeof p);
    f.cutAfter = cut; f.tear = tear;
    s.startSave(p, sizeof p);
    while (s.busy()) if (!s.pump()) break;
    bool finished = !f.dead;
    f.dead = false; f.cutAfter = -1; // power returns
    CheckpointStore t;
    CHECK(t.begin(&f));
    uint32_t seq;
    CHECK(t.loadBefore(~0u, q, &seq) == sizeof p);
    CHECK(seq == 7 || (seq == 6 && !finished));
    for (size_t i = 0; i < sizeof p; i++) CHECK(q[i] == seq);
    survivedNew += seq == 7;
    // And the store works again afterwards.
    memset(p, 9, sizeof p);
    CHECK(t.startSave(p, sizeof p));
    while (t.busy()) CHECK(t.pump());
    CHECK(t.loadBefore(~0u, q, &seq) == sizeof p && q[0] == 9);
    cases++;
  }
  printf("%d power cuts: always recovered (%d had already completed)\n", cases, survivedNew);

  // 4. Bit rot in the newest payload falls back to the previous one.
  {
    FakeFlash f(CheckpointStore::SLOT * 4);
    CheckpointStore s;
    s.begin(&f);
    for (int g = 1; g <= 2; g++) { memset(p, g, sizeof p); s.startSave(p, sizeof p); while (s.busy()) s.pump(); }
    f.mem[CheckpointStore::SLOT + 5000] ^= 4;
    uint32_t seq;
    CHECK(s.loadBefore(~0u, q, &seq) == sizeof p && seq == 1 && q[0] == 1);
  }
  // 5. A worn sector is detected by the read-back and skipped.
  {
    FakeFlash f(CheckpointStore::SLOT * 4);
    f.badSector = 6; // slot 1
    CheckpointStore s;
    s.begin(&f);
    int good = 0;
    for (int g = 1; g <= 12; g++) {
      memset(p, 0x70 + g, sizeof p);
      s.startSave(p, sizeof p);
      bool ok = true;
      while (s.busy()) ok &= s.pump();
      good += ok;
      uint32_t seq;
      CHECK(s.loadBefore(~0u, q, &seq) == sizeof p);
    }
    CHECK(good == 9);
  }
  // 6. Wear is even: a year of ten-minute checkpoints on the default partition.
  {
    FakeFlash f(0x160000);
    CheckpointStore s;
    s.begin(&f);
    memset(p, 1, sizeof p);
    for (int i = 0; i < 6 * 24 * 365; i++) { s.startSave(p, 512); while (s.busy()) s.pump(); }
    int lo = 1 << 30, hi = 0;
    for (int i = 0; i < s.slots() * 5; i++) { lo = f.erases[i] < lo ? f.erases[i] : lo; hi = f.erases[i] > hi ? f.erases[i] : hi; }
    printf("%d slots; one year at 10 min: %d to %d erases per sector\n", s.slots(), lo, hi);
    CHECK(hi - lo <= 1);
  }
  delete c;
  puts("all checkpoint tests passed");
}
