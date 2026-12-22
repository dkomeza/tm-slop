// Tiny software framebuffer for the 64x32 panel. No hardware dependencies:
// the same code renders on the ESP32 and in the Linux simulator.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pc {

constexpr int W = 64;
constexpr int H = 32;
constexpr int CELLS = W * H;

struct RGB {
  uint8_t r, g, b;
};

inline RGB scale(RGB c, int s256) {
  return RGB{(uint8_t)((c.r * s256) >> 8), (uint8_t)((c.g * s256) >> 8),
             (uint8_t)((c.b * s256) >> 8)};
}

inline RGB mix(RGB a, RGB b, int t256) {
  return RGB{(uint8_t)(a.r + (((int)b.r - a.r) * t256 >> 8)),
             (uint8_t)(a.g + (((int)b.g - a.g) * t256 >> 8)),
             (uint8_t)(a.b + (((int)b.b - a.b) * t256 >> 8))};
}

RGB hsv(uint8_t h, uint8_t s, uint8_t v);

// True if the 5x7 font has a lit pixel at (col, row) of the glyph for `ch`.
bool font5Pixel(char ch, int col, int row);

// 0..255 triangle wave with the given period, handy for blinking and pulsing.
inline int tri(uint32_t t, uint32_t period) {
  uint32_t p = (t % period) * 510 / period;
  return p < 255 ? (int)p : (int)(510 - p);
}

struct Frame {
  uint8_t px[H][W][3];

  void clear();
  void set(int x, int y, RGB c) {
    if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) {
      px[y][x][0] = c.r;
      px[y][x][1] = c.g;
      px[y][x][2] = c.b;
    }
  }
  void setCell(int cell, RGB c) { set(cell % W, cell / W, c); }
  RGB get(int x, int y) const {
    if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) {
      return RGB{px[y][x][0], px[y][x][1], px[y][x][2]};
    }
    return RGB{0, 0, 0};
  }
  void fill(int x, int y, int w, int h, RGB c);
  void box(int x, int y, int w, int h, RGB c);

  // 3x5 font, 4 px advance. Returns the x after the last glyph.
  int text3(int x, int y, const char *s, RGB c);
  // 5x7 font, 6 px advance (times scale).
  int text5(int x, int y, const char *s, RGB c, int scale = 1);

  static int width3(const char *s);
  static int width5(const char *s, int scale = 1);
  void text3c(int cx, int y, const char *s, RGB c) {
    text3(cx - width3(s) / 2, y, s, c);
  }
  void text5c(int cx, int y, const char *s, RGB c, int scale = 1) {
    text5(cx - width5(s, scale) / 2, y, s, c, scale);
  }
};

}  // namespace pc
