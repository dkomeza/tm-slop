#include "canvas.h"

#include <stdio.h>

Rgb hsv(float hue, float sat, float val) {
  hue -= floorf(hue);
  float h6 = hue * 6;
  int i = (int)h6;
  float f = h6 - i;
  float p = val * (1 - sat), q = val * (1 - sat * f), t = val * (1 - sat * (1 - f));
  float r, g, b;
  switch (i) {
    case 0: r = val; g = t; b = p; break;
    case 1: r = q; g = val; b = p; break;
    case 2: r = p; g = val; b = t; break;
    case 3: r = p; g = q; b = val; break;
    case 4: r = t; g = p; b = val; break;
    default: r = val; g = p; b = q; break;
  }
  return {(uint8_t)(r * 255), (uint8_t)(g * 255), (uint8_t)(b * 255)};
}

// Each glyph is five octal digits, one per row, top to bottom.
static const uint16_t DIGITS[10] = {075557, 026227, 071747, 071317, 055711,
                                    074717, 074757, 071122, 075757, 075717};
static const uint16_t LETTERS[26] = {
    025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227,
    011152, 055655, 044447, 057755, 065555, 025552, 065644, 025563, 065655,
    034216, 072222, 055557, 055552, 055775, 055255, 055222, 071247};

static uint16_t glyph(char c) {
  if (c >= '0' && c <= '9') return DIGITS[c - '0'];
  if (c >= 'A' && c <= 'Z') return LETTERS[c - 'A'];
  switch (c) {
    case '/': return 011244;
    case '.': return 000002;
    case '-': return 000700;
    case ':': return 002020;
    default: return 0;
  }
}

int Canvas::text(int x, int y, const char *s, Rgb c) {
  for (; *s; s++, x += 4) {
    uint16_t g = glyph(*s);
    for (int row = 0; row < 5; row++) {
      for (int col = 0; col < 3; col++) {
        if (g & (1u << ((4 - row) * 3 + (2 - col)))) set(x + col, y + row, c);
      }
    }
  }
  return x;
}

void Canvas::number(int right, int y, uint32_t value, Rgb c) {
  char buf[12];
  int n = snprintf(buf, sizeof(buf), "%lu", (unsigned long)value);
  text(right - n * 4 + 2, y, buf, c);
}
