// Renders every view, message and prompt once, after some minutes of life.
//   views <seed> <minutes> <out_dir>
#include <stdio.h>
#include <stdlib.h>
#include "../src/renderer.h"
static Universe u;
static Renderer r;
static int n;
static void shot(const char *dir, int frames, BangPrompt p = {0, false, 0}) {
  for (int i = 0; i < frames; i++) { u.step(); r.capture(u); r.draw(p); }
  char f[300];
  snprintf(f, sizeof f, "%s/v%02d.ppm", dir, n++);
  FILE *o = fopen(f, "wb");
  fprintf(o, "P6 64 32 255\n");
  fwrite(r.frame, 1, sizeof r.frame, o);
  fclose(o);
}
int main(int c, char **v) {
  if (c < 4) return 1;
  u.bigBang(atoi(v[1]) * 7919 + 13, 1);
  r.begin();
  r.bang();
  for (int i = 0; i < 6; i++) shot(v[3], 14);
  for (int i = 0; i < atoi(v[2]) * 3600; i++) u.step();
  for (int w = 0; w < VIEW_COUNT; w++) { r.setView((View)w); shot(v[3], 100); shot(v[3], 500); }
  r.setView(VIEW_WORLD);
  shot(v[3], 60);
  u.throwMeteor();
  shot(v[3], 45); shot(v[3], 30); shot(v[3], 10); shot(v[3], 12);
  for (float h = 0.2f; h < 1; h += 0.35f) shot(v[3], 5, {h, false, 0});
  shot(v[3], 5, {0, true, 0.7f});
}
