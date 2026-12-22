// A 64x32 RGB frame that knows nothing about the panel, so the same drawing
// code runs on the ESP32 and in tools/sim on a desktop.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

constexpr int W = 64;
constexpr int H = 32;

struct Rgb {
  uint8_t r, g, b;
};

inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

inline Rgb mix(Rgb a, Rgb b, float t) {
  return {(uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t),
          (uint8_t)(a.b + (b.b - a.b) * t)};
}

inline Rgb scale(Rgb c, float k) {
  return {(uint8_t)clampf(c.r * k, 0, 255), (uint8_t)clampf(c.g * k, 0, 255),
          (uint8_t)clampf(c.b * k, 0, 255)};
}

// hue 0..1
Rgb hsv(float hue, float sat, float val);

struct Canvas {
  Rgb px[H][W];

  void clear() { memset(px, 0, sizeof(px)); }

  void set(int x, int y, Rgb c) {
    if (x >= 0 && x < W && y >= 0 && y < H) px[y][x] = c;
  }

  // alpha 0..1
  void blend(int x, int y, Rgb c, float alpha) {
    if (x < 0 || x >= W || y < 0 || y >= H || alpha <= 0) return;
    blendRaw(px[y][x], c, alpha >= 1 ? 256 : (int)(alpha * 256));
  }

  // Integer inner loop shared by everything translucent; k is 0..256.
  static void blendRaw(Rgb &p, Rgb c, int k) {
    p.r += (c.r - p.r) * k >> 8;
    p.g += (c.g - p.g) * k >> 8;
    p.b += (c.b - p.b) * k >> 8;
  }

  // A one-pixel dot at a fractional position, spread over its neighbours so
  // slow movement does not visibly step.
  void dot(float x, float y, Rgb c, float alpha) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    blend(ix, iy, c, alpha * (1 - fx) * (1 - fy));
    blend(ix + 1, iy, c, alpha * fx * (1 - fy));
    blend(ix, iy + 1, c, alpha * (1 - fx) * fy);
    blend(ix + 1, iy + 1, c, alpha * fx * fy);
  }

  // 3x5 capitals and digits, 4 px advance. Returns the x after the text.
  int text(int x, int y, const char *s, Rgb c);
  // Right-aligned number whose last column is `right`.
  void number(int right, int y, uint32_t value, Rgb c);
};
