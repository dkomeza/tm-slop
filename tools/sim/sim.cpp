// Desktop preview of the firmware's visuals. Renders a synthetic room and
// writes raw RGB frames plus render timings; see sim.sh.
//
//   sim <scene> <devices> <networks> <seconds> <fps> <out.rgb>
//   scene: tank | feed | shark | radar | stats
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "../../src/aquarium.h"
#include "../../src/demo.h"
#include "../../src/views.h"

int main(int argc, char **argv) {
  if (argc < 7) return fprintf(stderr, "usage: see the top of sim.cpp\n"), 1;
  const std::string scene = argv[1];
  DemoRoom room(atoi(argv[2]), atoi(argv[3]));
  const float seconds = atof(argv[4]);
  const int fps = atoi(argv[5]);
  FILE *out = fopen(argv[6], "wb");

  static DeviceTable table;
  static Aquarium tank;
  static Canvas canvas;
  constexpr int STEP = 25, WARMUP = 25000; // ms
  const int end = WARMUP + (int)(seconds * 1000);
  double drawing = 0;
  int frames = 0;
  for (int now = STEP; now < end; now += STEP) {
    room.step(table, now);
    if (now % 100 == 0) {
      table.tick(now);
      tank.populate(table.world());
    }
    if (now == WARMUP && scene == "feed") tank.feed();
    if (now == WARMUP && scene == "shark") tank.summonShark();
    tank.update(STEP / 1000.0f);
    if (now < WARMUP || (now - WARMUP) % (1000 / fps) >= STEP) continue;
    auto t0 = std::chrono::steady_clock::now();
    if (scene == "radar") drawRadar(canvas, table.world(), now / 1000.0f);
    else if (scene == "stats") drawStats(canvas, table.world(), now / 1000.0f);
    else tank.draw(canvas);
    drawing += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    frames++;
    fwrite(canvas.px, sizeof(canvas.px), 1, out);
  }
  fclose(out);
  const World &w = table.world();
  printf("%s: %d frames, %.0f us/draw, %d fish %d ghosts %d corals\n", scene.c_str(), frames,
         drawing / frames, w.fish, w.ghosts, w.corals);
}
