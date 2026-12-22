// Desktop checks for the parts that must not go wrong in the field: parsing
// whatever is in the air, and keeping the population bounded.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../src/aquarium.h"
#include "../../src/demo.h"
#include "../../src/views.h"

#define CHECK(x) \
  do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

using Frame = std::vector<uint8_t>;

static Frame header(uint8_t fc, std::vector<uint8_t> ta, size_t size = 24) {
  Frame f(size, 0);
  f[0] = fc;
  for (int i = 0; i < 6; i++) f[10 + i] = ta[i];
  return f;
}

static bool parse(const Frame &f, Sighting &s) { return parseFrame(f.data(), f.size(), s); }

static void parser() {
  const std::vector<uint8_t> real = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
  const std::vector<uint8_t> random = {0xda, 0x11, 0x22, 0x33, 0x44, 0x55};
  Sighting s, t;

  CHECK(parse(header(0x08, real), s) && s.kind == FrameKind::Data && !s.randomised);
  CHECK(parse(header(0x88, random), t) && t.randomised && t.id != s.id);
  CHECK(parse(header(0x40, real), t) && t.kind == FrameKind::ProbeRequest && t.id == s.id);
  CHECK(parse(header(0xc0, real), t) && t.kind == FrameKind::Deauth);
  CHECK(parse(header(0xb4, {0x01, 0x11, 0x22, 0x33, 0x44, 0x55}, 16), t)); // RTS, group bit set
  CHECK(t.kind == FrameKind::Control && t.id == s.id);
  CHECK(!parse(header(0xd4, real, 16), t));                      // ACK has no transmitter
  CHECK(!parse(header(0x08, {1, 0, 0x5e, 0, 0, 1}), t));         // group address
  CHECK(!parse(header(0x08, {0, 0, 0, 0, 0, 0}), t));
  CHECK(!parse(header(0x09, real), t));                          // unknown version
  CHECK(!parse(header(0x08, real, 20), t));                      // truncated

  Frame beacon = header(0x80, real, 38 + 4);
  beacon[37] = 4;
  for (int i = 0; i < 4; i++) beacon[38 + i] = 'a' + i;
  CHECK(parse(beacon, s) && s.kind == FrameKind::Beacon && s.nameHash);
  beacon[37] = 5; // name claims to run past the end
  CHECK(parse(beacon, s) && s.nameHash == 0);
  beacon[37] = 0; // hidden
  CHECK(parse(beacon, s) && s.nameHash == 0);

  // Arbitrary bytes of every length, in exact-size buffers for the sanitizer.
  for (int i = 0; i < 300000; i++) {
    Frame f(rand() % 80);
    for (uint8_t &b : f) b = rand();
    if (f.size() > 37 && i % 2) f[0] = 0x80, f[10] &= ~1, f[36] = 0;
    parse(f, s);
  }
}

static Sighting from(uint32_t id, int rssi, FrameKind kind = FrameKind::Data) {
  Sighting s{};
  s.id = id;
  s.rssi = rssi;
  s.kind = kind;
  s.length = 100;
  s.channel = 1;
  return s;
}

static void population() {
  static DeviceTable t;
  t.observe(from(1, -40), 1000);
  for (int i = 0; i < 10; i++) t.observe(from(2, -50), 1000);
  t.observe(from(3, -50, FrameKind::Beacon), 1000);
  t.observe(from(4, -50, FrameKind::Deauth), 1000);
  t.tick(1100);
  CHECK(t.world().count == 3 && t.world().corals == 1 && t.world().deauths == 1);
  t.tick(30000); // the one-frame visitor leaves first
  CHECK(t.world().count == 2);
  t.tick(95000);
  CHECK(t.world().count == 1);
  t.tick(130000);
  CHECK(t.world().count == 0);

  for (int i = 0; i < 1000; i++) t.observe(from(100 + i, -80 + i % 30), 130000 + i);
  CHECK(t.world().count == MAX_DEVICES);
  t.observe(from(5, -30), 131500); // a strong newcomer always gets in
  bool found = false;
  for (const Device &d : t.world().devices) found |= d.id == 5;
  CHECK(found);
}

static void soak(int devices, int networks) {
  static DeviceTable table;
  static Aquarium tank;
  static Canvas c;
  table = DeviceTable();
  tank = Aquarium();
  DemoRoom room(devices, networks);
  for (uint32_t now = 25; now < 20 * 60 * 1000; now += 25) {
    // The room empties for a few minutes in the middle.
    if (now < 480000 || now > 780000) room.step(table, now);
    if (now % 100 == 0) {
      table.tick(now);
      tank.populate(table.world());
    }
    if (now % 45000 == 0) tank.summonShark();
    if (now % 20000 == 0) tank.feed();
    tank.update(now % 7000 == 0 ? 0.5f : 0.025f);
    if (now % 100 == 0) {
      tank.draw(c);
      if (now % 1000 == 0) {
        drawRadar(c, table.world(), now / 1000.0f);
        drawStats(c, table.world(), 0);
      }
    }
  }
}

int main(int argc, char **argv) {
  const int part = argc > 1 ? atoi(argv[1]) : 0;
  if (part == 0) parser(), population(), soak(0, 0);
  if (part == 1) soak(5, 2);
  if (part == 2) soak(60, 14);
  if (part == 3) soak(180, 40);
  printf("part %d ok\n", part);
}
