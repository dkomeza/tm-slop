// What the HUB75 library really emits for each 8-bit input.
//
// The library builds brightness out of bitplanes that are shown for different
// lengths of time. In release 3.0.x the lengths are not quite powers of two
// (extra passes repeat one plane instead of sweeping up to the top one), so
// some inputs come out darker than the input below them, which shows as
// contour lines in dim gradients. This models the plane timing, then finds for
// every wanted level the input that comes closest. Releases that time planes
// correctly go through the same path and get a near-identity table.
#pragma once

#include <math.h>
#include <stdint.h>

struct PanelTiming {
  int depth;           // bitplanes
  int minRefresh;      // as given to the library
  uint32_t clock;      // Hz
  int blanking;        // as the library ends up using it
  bool singlePlanePasses; // 3.0.x behaviour
};

inline int planeWindow(const PanelTiming &t, int tb, int c, int brightness) {
  const int W = 64;
  if (t.singlePlanePasses) {
    int plane = (2 * t.depth - c) % t.depth, shift = (t.depth - tb - 1) >> 1;
    int right = plane - shift - 2 > 0 ? plane - shift - 2 : 0;
    int px = ((W - t.blanking) * brightness) >> (7 + right);
    return (px >> 1) | (px & 1);
  }
  int px = (W - 2 * t.blanking) * brightness / 255;
  if (brightness > 0 && !px) px = 1;
  if (c >= 1 && c <= tb) { int s = tb - (c - 1); return (px + (1 << (s - 1))) >> s; }
  return px;
}

// The library's own search for a refresh rate: planes up to this one are shown
// once, the ones above it are repeated.
inline int transitionBit(const PanelTiming &t) {
  int tb = 0;
  for (; tb < t.depth - 1; tb++) {
    uint32_t n = t.depth;
    for (int i = tb + 1; i < t.depth; i++) n += (t.singlePlanePasses ? 1 : t.depth - i) << (i - tb - 1);
    int hz = (int)(t.clock / (n * 64 * 16));
    if (t.singlePlanePasses ? hz > t.minRefresh : hz >= t.minRefresh) break;
  }
  return tb;
}

// Bytes in one buffer's DMA descriptor list, a single contiguous block. Each
// row has one 12-byte descriptor for a full sweep plus one per extra pass.
inline uint32_t descriptorListBytes(const PanelTiming &t, int rows) {
  return rows * 12u << (t.depth - 1 - transitionBit(t));
}

// Relative light contributed by each bitplane.
inline void planeWeights(const PanelTiming &t, int brightness, uint32_t *w) {
  const int tb = transitionBit(t);
  for (int i = 0; i < t.depth; i++) w[i] = 0;
  int shown = t.depth - 1; // the LEDs show the plane sent before this one
  auto send = [&](int c) { w[shown] += planeWindow(t, tb, c, brightness); shown = c; };
  for (int c = 0; c < t.depth; c++) send(c);
  for (int i = tb + 1; i < t.depth; i++)
    for (int k = 0; k < 1 << (i - tb - 1); k++)
      for (int c = i; c < (t.singlePlanePasses ? i + 1 : t.depth); c++) send(c);
}

// remap[v] is the input to hand the library so that v looks as intended,
// where v encodes linear light with gamma 2.4 as the renderer does.
inline void buildPanelCurve(const PanelTiming &t, int brightness, uint8_t remap[256]) {
  uint32_t w[16], light[256], peak = 0;
  planeWeights(t, brightness, w);
  for (int v = 0; v < 256; v++) {
    float L = v * (100.0f / 255.0f); // CIE 1931, as the library applies it
    float y = L <= 8 ? L / 902.3f : powf((L + 16) / 116.0f, 3);
    uint32_t level = (uint32_t)(y * ((1 << t.depth) - 1) + (t.singlePlanePasses ? 0.0f : 0.5f));
    light[v] = 0;
    for (int p = 0; p < t.depth; p++) if (level >> p & 1) light[v] += w[p];
    if (light[v] > peak) peak = light[v];
  }
  int at = 0;
  remap[0] = 0;
  for (int v = 1; v < 256; v++) {
    float want = powf(v / 255.0f, 2.4f) * peak;
    float best = 1e9f;
    int pick = at;
    for (int c = 0; c < 256; c++) {
      float e = fabsf(light[c] - want);
      if (light[c] >= light[at] && e < best) { best = e; pick = c; }
    }
    remap[v] = at = pick;
  }
}
