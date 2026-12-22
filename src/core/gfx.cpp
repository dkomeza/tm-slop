#include "gfx.h"

#include <string.h>

namespace pc {

RGB hsv(uint8_t h, uint8_t s, uint8_t v) {
  uint8_t region = h / 43;
  uint8_t rem = (uint8_t)((h - region * 43) * 6);
  uint8_t p = (uint8_t)((v * (255 - s)) >> 8);
  uint8_t q = (uint8_t)((v * (255 - ((s * rem) >> 8))) >> 8);
  uint8_t t = (uint8_t)((v * (255 - ((s * (255 - rem)) >> 8))) >> 8);
  switch (region) {
    case 0: return RGB{v, t, p};
    case 1: return RGB{q, v, p};
    case 2: return RGB{p, v, t};
    case 3: return RGB{p, q, v};
    case 4: return RGB{t, p, v};
    default: return RGB{v, p, q};
  }
}

void Frame::clear() { memset(px, 0, sizeof(px)); }

void Frame::fill(int x, int y, int w, int h, RGB c) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) set(i, j, c);
}

void Frame::box(int x, int y, int w, int h, RGB c) {
  for (int i = x; i < x + w; i++) {
    set(i, y, c);
    set(i, y + h - 1, c);
  }
  for (int j = y; j < y + h; j++) {
    set(x, j, c);
    set(x + w - 1, j, c);
  }
}

// ---- 3x5 font: 15 bits per glyph, row-major, MSB = top-left -------------

#define G3(a, b, c, d, e) (uint16_t)(((a) << 12) | ((b) << 9) | ((c) << 6) | ((d) << 3) | (e))

static uint16_t glyph3(char ch) {
  if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
  switch (ch) {
    case 'A': return G3(2, 5, 7, 5, 5);
    case 'B': return G3(6, 5, 6, 5, 6);
    case 'C': return G3(3, 4, 4, 4, 3);
    case 'D': return G3(6, 5, 5, 5, 6);
    case 'E': return G3(7, 4, 6, 4, 7);
    case 'F': return G3(7, 4, 6, 4, 4);
    case 'G': return G3(3, 4, 5, 5, 3);
    case 'H': return G3(5, 5, 7, 5, 5);
    case 'I': return G3(7, 2, 2, 2, 7);
    case 'J': return G3(1, 1, 1, 5, 2);
    case 'K': return G3(5, 5, 6, 5, 5);
    case 'L': return G3(4, 4, 4, 4, 7);
    case 'M': return G3(5, 7, 7, 5, 5);
    case 'N': return G3(6, 5, 5, 5, 5);
    case 'O': return G3(2, 5, 5, 5, 2);
    case 'P': return G3(6, 5, 6, 4, 4);
    case 'Q': return G3(2, 5, 5, 7, 3);
    case 'R': return G3(6, 5, 6, 5, 5);
    case 'S': return G3(3, 4, 2, 1, 6);
    case 'T': return G3(7, 2, 2, 2, 2);
    case 'U': return G3(5, 5, 5, 5, 7);
    case 'V': return G3(5, 5, 5, 5, 2);
    case 'W': return G3(5, 5, 7, 7, 5);
    case 'X': return G3(5, 5, 2, 5, 5);
    case 'Y': return G3(5, 5, 2, 2, 2);
    case 'Z': return G3(7, 1, 2, 4, 7);
    case '0': return G3(7, 5, 5, 5, 7);
    case '1': return G3(2, 6, 2, 2, 7);
    case '2': return G3(6, 1, 2, 4, 7);
    case '3': return G3(6, 1, 2, 1, 6);
    case '4': return G3(5, 5, 7, 1, 1);
    case '5': return G3(7, 4, 6, 1, 6);
    case '6': return G3(3, 4, 7, 5, 7);
    case '7': return G3(7, 1, 2, 2, 2);
    case '8': return G3(7, 5, 7, 5, 7);
    case '9': return G3(7, 5, 7, 1, 6);
    case '-': return G3(0, 0, 7, 0, 0);
    case ':': return G3(0, 2, 0, 2, 0);
    case '.': return G3(0, 0, 0, 0, 2);
    case '!': return G3(2, 2, 2, 0, 2);
    case '?': return G3(6, 1, 2, 0, 2);
    case '/': return G3(1, 1, 2, 4, 4);
    case '+': return G3(0, 2, 7, 2, 0);
    case '>': return G3(4, 2, 1, 2, 4);
    case '<': return G3(1, 2, 4, 2, 1);
    case '=': return G3(0, 7, 0, 7, 0);
    case '\'': return G3(2, 2, 0, 0, 0);
    case '_': return G3(0, 0, 0, 0, 7);
    case '*': return G3(0, 5, 2, 5, 0);
    default: return 0;
  }
}

int Frame::text3(int x, int y, const char *s, RGB c) {
  for (; *s; s++) {
    uint16_t g = glyph3(*s);
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if (g & (1u << (14 - (row * 3 + col)))) set(x + col, y + row, c);
    x += 4;
  }
  return x;
}

int Frame::width3(const char *s) {
  int n = (int)strlen(s);
  return n ? n * 4 - 1 : 0;
}

// ---- 5x7 font: classic column-major table, bit 0 = top row --------------

static const uint8_t FONT5[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00},  // ' '
    {0x00, 0x00, 0x5F, 0x00, 0x00},  // !
    {0x00, 0x07, 0x00, 0x07, 0x00},  // "
    {0x14, 0x7F, 0x14, 0x7F, 0x14},  // #
    {0x24, 0x2A, 0x7F, 0x2A, 0x12},  // $
    {0x23, 0x13, 0x08, 0x64, 0x62},  // %
    {0x36, 0x49, 0x55, 0x22, 0x50},  // &
    {0x00, 0x05, 0x03, 0x00, 0x00},  // '
    {0x00, 0x1C, 0x22, 0x41, 0x00},  // (
    {0x00, 0x41, 0x22, 0x1C, 0x00},  // )
    {0x14, 0x08, 0x3E, 0x08, 0x14},  // *
    {0x08, 0x08, 0x3E, 0x08, 0x08},  // +
    {0x00, 0x50, 0x30, 0x00, 0x00},  // ,
    {0x08, 0x08, 0x08, 0x08, 0x08},  // -
    {0x00, 0x60, 0x60, 0x00, 0x00},  // .
    {0x20, 0x10, 0x08, 0x04, 0x02},  // /
    {0x3E, 0x51, 0x49, 0x45, 0x3E},  // 0
    {0x00, 0x42, 0x7F, 0x40, 0x00},  // 1
    {0x42, 0x61, 0x51, 0x49, 0x46},  // 2
    {0x21, 0x41, 0x45, 0x4B, 0x31},  // 3
    {0x18, 0x14, 0x12, 0x7F, 0x10},  // 4
    {0x27, 0x45, 0x45, 0x45, 0x39},  // 5
    {0x3C, 0x4A, 0x49, 0x49, 0x30},  // 6
    {0x01, 0x71, 0x09, 0x05, 0x03},  // 7
    {0x36, 0x49, 0x49, 0x49, 0x36},  // 8
    {0x06, 0x49, 0x49, 0x29, 0x1E},  // 9
    {0x00, 0x36, 0x36, 0x00, 0x00},  // :
    {0x00, 0x56, 0x36, 0x00, 0x00},  // ;
    {0x08, 0x14, 0x22, 0x41, 0x00},  // <
    {0x14, 0x14, 0x14, 0x14, 0x14},  // =
    {0x00, 0x41, 0x22, 0x14, 0x08},  // >
    {0x02, 0x01, 0x51, 0x09, 0x06},  // ?
    {0x32, 0x49, 0x79, 0x41, 0x3E},  // @
    {0x7E, 0x11, 0x11, 0x11, 0x7E},  // A
    {0x7F, 0x49, 0x49, 0x49, 0x36},  // B
    {0x3E, 0x41, 0x41, 0x41, 0x22},  // C
    {0x7F, 0x41, 0x41, 0x22, 0x1C},  // D
    {0x7F, 0x49, 0x49, 0x49, 0x41},  // E
    {0x7F, 0x09, 0x09, 0x09, 0x01},  // F
    {0x3E, 0x41, 0x49, 0x49, 0x7A},  // G
    {0x7F, 0x08, 0x08, 0x08, 0x7F},  // H
    {0x00, 0x41, 0x7F, 0x41, 0x00},  // I
    {0x20, 0x40, 0x41, 0x3F, 0x01},  // J
    {0x7F, 0x08, 0x14, 0x22, 0x41},  // K
    {0x7F, 0x40, 0x40, 0x40, 0x40},  // L
    {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // M
    {0x7F, 0x04, 0x08, 0x10, 0x7F},  // N
    {0x3E, 0x41, 0x41, 0x41, 0x3E},  // O
    {0x7F, 0x09, 0x09, 0x09, 0x06},  // P
    {0x3E, 0x41, 0x51, 0x21, 0x5E},  // Q
    {0x7F, 0x09, 0x19, 0x29, 0x46},  // R
    {0x46, 0x49, 0x49, 0x49, 0x31},  // S
    {0x01, 0x01, 0x7F, 0x01, 0x01},  // T
    {0x3F, 0x40, 0x40, 0x40, 0x3F},  // U
    {0x1F, 0x20, 0x40, 0x20, 0x1F},  // V
    {0x3F, 0x40, 0x38, 0x40, 0x3F},  // W
    {0x63, 0x14, 0x08, 0x14, 0x63},  // X
    {0x07, 0x08, 0x70, 0x08, 0x07},  // Y
    {0x61, 0x51, 0x49, 0x45, 0x43},  // Z
};

bool font5Pixel(char ch, int col, int row) {
  if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
  if (ch < ' ' || ch > 'Z') ch = ' ';
  if ((unsigned)col >= 5 || (unsigned)row >= 7) return false;
  return (FONT5[ch - ' '][col] >> row) & 1;
}

int Frame::text5(int x, int y, const char *s, RGB c, int sc) {
  for (; *s; s++) {
    for (int col = 0; col < 5; col++)
      for (int row = 0; row < 7; row++)
        if (font5Pixel(*s, col, row)) fill(x + col * sc, y + row * sc, sc, sc, c);
    x += 6 * sc;
  }
  return x;
}

int Frame::width5(const char *s, int sc) {
  int n = (int)strlen(s);
  return n ? (n * 6 - 1) * sc : 0;
}

}  // namespace pc
