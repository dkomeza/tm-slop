// Ahead of the includes so the inline canvas helpers are covered too.
#pragma GCC optimize("O2") // the Arduino default is -Os

#include "creatures.h"

#include "frame.h"

namespace {

struct Species {
  float height;     // half body height relative to body length
  float tail;       // half height of the tail fin
  float fork;       // how deeply the tail is notched
  float dorsal;     // height of the back fin
  float ventral;    // height of the belly fin
  float fullness;   // >0 puts the widest point towards the head
};

const Species SPECIES[] = {
    {0.40f, 0.38f, 0.25f, 0.16f, 0.10f, 0.15f}, // reef fish
    {0.62f, 0.34f, 0.10f, 0.42f, 0.42f, 0.05f}, // angelfish
    {0.50f, 0.42f, 0.55f, 0.14f, 0.14f, 0.00f}, // tang
    {0.25f, 0.30f, 0.60f, 0.12f, 0.06f, 0.10f}, // tetra
    {0.56f, 0.26f, 0.00f, 0.08f, 0.04f, 0.25f}, // puffer
    {0.42f, 0.62f, 0.35f, 0.26f, 0.16f, 0.25f}, // fancy goldfish
};
constexpr int SPECIES_COUNT = sizeof(SPECIES) / sizeof(SPECIES[0]);

struct Palette {
  Rgb body, accent, fin;
};

// Bright and warm on purpose: they have to stand out from blue water.
const Palette PALETTES[] = {
    {{255, 120, 20}, {255, 245, 230}, {255, 90, 0}},   // clownfish
    {{255, 215, 30}, {40, 70, 190}, {255, 170, 0}},    // yellow and blue
    {{70, 130, 255}, {255, 225, 40}, {255, 215, 40}},  // blue tang
    {{255, 60, 60}, {255, 225, 200}, {255, 120, 90}},  // red
    {{255, 90, 190}, {255, 215, 70}, {255, 150, 220}}, // pink and gold
    {{90, 245, 130}, {250, 255, 130}, {40, 210, 140}}, // green
    {{195, 110, 255}, {255, 190, 70}, {235, 140, 255}},// violet and gold
    {{245, 245, 255}, {255, 90, 40}, {255, 190, 170}}, // koi
    {{70, 240, 235}, {255, 70, 110}, {150, 255, 240}}, // turquoise
    {{255, 165, 110}, {130, 60, 210}, {255, 205, 120}},// peach and purple
};
constexpr int PALETTE_COUNT = sizeof(PALETTES) / sizeof(PALETTES[0]);

// Body space: nose at u=+1, tail root at -0.7, tail tip at -1.35; v is up.
constexpr float NOSE = 1.0f;
constexpr float TAIL_ROOT = -0.7f;
constexpr float TAIL_TIP = -1.35f;
constexpr float SPAN = NOSE - TAIL_TIP;

struct Texel {
  Rgb colour{0, 0, 0};
  float alpha = 0;
};

// Both samplers are split in two: everything that only depends on u (all the
// trigonometry) is worked out once per column, then `at(v)` is just a handful
// of comparisons. That is what makes a full tank affordable on the ESP32.
struct FishColumn {
  const Genome &g;
  const Species &s;
  float u, wave, h;
  float tailEdge = -1, tailNotch = 0;
  float dorsal = 0, ventral = 0;

  FishColumn(const Genome &genome, float at, float phase)
      : g(genome), s(SPECIES[genome.species]), u(at), h(-1) {
    // The rear half waves, the head stays steady.
    wave = 0.06f * sinf(phase + u * 2.2f) * (0.7f - u);
    if (u < TAIL_ROOT + 0.12f && u > TAIL_TIP) {
      float k = (TAIL_ROOT + 0.12f - u) / (TAIL_ROOT + 0.12f - TAIL_TIP);
      // Seen from the side, a sweeping tail looks longer and shorter.
      k *= 1.12f + 0.16f * sinf(phase);
      if (k <= 1) {
        tailEdge = s.tail * (0.18f + 0.82f * k);
        tailNotch = s.fork * s.tail * (k - 0.55f) * 2.2f;
      }
    }
    if (u < TAIL_ROOT || u > NOSE) return;
    float q = (u - TAIL_ROOT) / (NOSE - TAIL_ROOT);
    q -= s.fullness * q * (1 - q);
    h = s.height * (0.16f * (1 - q) +
                    sqrtf(4 * q * (1 - q)) * (0.55f + 0.45f * (1 - fabsf(2 * q - 1))));
    if (u > -0.55f && u < 0.35f) dorsal = s.dorsal * finProfile((0.35f - u) / 0.9f);
    if (u > -0.5f && u < 0.2f) ventral = s.ventral * finProfile((0.2f - u) / 0.7f);
  }

  // Rises towards the back, then drops off steeply.
  static float finProfile(float k) { return k < 0.75f ? k * 1.33f : (1 - k) * 4; }

  Texel at(float v) const {
    v -= wave;
    const float av = fabsf(v);
    if (av < tailEdge && av >= tailNotch) return {g.fin, g.ghost ? 0.6f : 1.0f};
    if (av <= h) {
      const float r = v / h;
      Rgb col = g.body;
      switch (g.pattern) {
        case 0: // two pale bands
          if (fabsf(u - 0.34f) < 0.11f || fabsf(u + 0.22f) < 0.11f) col = g.accent;
          break;
        case 1: // racing stripe
          if (fabsf(r - 0.05f) < 0.30f) col = g.accent;
          break;
        case 2: // contrasting rear
          if (u < -0.08f + 0.2f * r) col = g.accent;
          break;
        case 3: // coloured back
          if (r > 0.25f) col = g.accent;
          break;
        default: // plain
          break;
      }
      if (r < 0) col = scale(col, 1 + 0.35f * r); // lit from above
      return {col, g.ghost ? (r * r > 0.45f ? 0.85f : 0.32f) : 1.0f};
    }
    if (h > 0 && v > 0 && v < h + dorsal) return {g.fin, g.ghost ? 0.5f : 0.9f};
    if (h > 0 && v < 0 && -v < h + ventral) return {scale(g.fin, 0.8f), g.ghost ? 0.5f : 0.9f};
    return {};
  }
};

struct SharkColumn {
  float u, wave, h = -1;
  float upper0 = 0, upper1 = 0, lower0 = 0, lower1 = 0; // tail lobes

  SharkColumn(float at, float phase) : u(at) {
    wave = 0.05f * sinf(phase + u * 2) * (0.8f - u);
    if (u < -0.68f && u > -1.30f) {
      // Two swept lobes: the leading edge runs straight back, the trailing
      // edge is scooped out between them.
      float k = (-0.68f - u) / 0.62f;
      float scoop = clampf((k - 0.5f) * 2, 0, 1);
      upper1 = 0.05f + 0.55f * k;
      upper0 = upper1 * scoop;
      lower1 = 0.05f + 0.36f * k;
      lower0 = lower1 * scoop;
    }
    if (u > -0.85f && u < 1) {
      float q = (u + 0.85f) / 1.85f;
      h = 0.21f * powf(4 * q * (1 - q), 0.75f) * (0.72f + 0.4f * q) + 0.022f * (1 - q);
    }
  }

  Texel at(float v) const {
    static const Rgb back = {112, 134, 162}, belly = {225, 235, 240}, fin = {88, 106, 134};
    v -= wave;
    const float av = fabsf(v);
    if (av < h) {
      if (u > 0.30f && u < 0.54f && av < 0.6f * h && fmodf(u * 100, 12) < 5) return {fin, 1};
      if (v < -0.22f * h && v > -0.66f * h && u > 0.62f && u < 0.90f)
        return {{95, 25, 40}, 1}; // mouth
      return {v > -0.12f * h ? back : belly, 1};
    }
    if (v > 0 ? (v < upper1 && v >= upper0) : (av < lower1 && av >= lower0)) return {fin, 1};
    if (h < 0) return {};
    const float k = av - h;
    if (v > 0) { // dorsal fin, swept back
      if (k < 0.27f && u < 0.26f - k * 1.25f && u > -0.10f - k * 0.35f) return {fin, 1};
    } else { // pectoral fin
      if (k < 0.20f && u < 0.32f - k * 1.6f && u > 0.06f - k * 0.9f) return {fin, 1};
    }
    return {};
  }
};

// Averages the shape over each covered pixel and composites the result.
// `column(u)` returns an object whose `at(v)` samples the shape.
template <typename MakeColumn>
void rasterise(Canvas &c, float x, float y, float unit, float facing, float up,
               float alpha, Rgb haze, float hazeAmount, MakeColumn column) {
  if (fabsf(facing) < 0.18f) facing = facing < 0 ? -0.18f : 0.18f;
  const float centre = (NOSE + TAIL_TIP) / 2;
  const float half = SPAN / 2 * unit * fabsf(facing) + 1;
  const int n = unit > 3.5f ? 2 : 3; // samples per pixel edge
  const float step = 1.0f / n;
  const float ku = 1 / (unit * facing), kv = 1 / unit;

  int x0 = (int)floorf(x - half), x1 = (int)ceilf(x + half);
  int y0 = (int)floorf(y - up * unit - 1), y1 = (int)ceilf(y + up * unit + 1);
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W - 1) x1 = W - 1;
  if (y1 > H - 1) y1 = H - 1;
  if (y0 > y1) return;

  struct Sum {
    float r, g, b, a;
  } sums[H];
  for (int px = x0; px <= x1; px++) {
    memset(sums, 0, sizeof(sums));
    for (int i = 0; i < n; i++) {
      const auto col = column((px + (i + 0.5f) * step - x) * ku + centre);
      for (int py = y0; py <= y1; py++) {
        Sum &sum = sums[py];
        for (int j = 0; j < n; j++) {
          const Texel t = col.at((y - (py + (j + 0.5f) * step)) * kv);
          if (t.alpha <= 0) continue;
          sum.r += t.colour.r * t.alpha;
          sum.g += t.colour.g * t.alpha;
          sum.b += t.colour.b * t.alpha;
          sum.a += t.alpha;
        }
      }
    }
    for (int py = y0; py <= y1; py++) {
      const Sum &sum = sums[py];
      if (sum.a <= 0) continue;
      const float k = 1 / sum.a;
      Rgb col = {(uint8_t)(sum.r * k), (uint8_t)(sum.g * k), (uint8_t)(sum.b * k)};
      c.blend(px, py, mix(col, haze, hazeAmount), sum.a * step * step * alpha);
    }
  }
}

} // namespace

Genome Genome::fish(uint32_t id, bool ghost) {
  uint32_t h = mixHash(id ^ 0x9e3779b9U);
  const Palette &p = PALETTES[(h >> 8) % PALETTE_COUNT];
  Genome g;
  g.species = h % SPECIES_COUNT;
  g.pattern = (h >> 16) % 5;
  g.ghost = ghost;
  if (ghost) {
    Rgb tint = hsv(0.45f + ((h >> 20) & 255) / 255.0f * 0.35f, 0.35f, 1);
    g.body = g.accent = tint;
    g.fin = scale(tint, 0.85f);
  } else {
    g.body = p.body;
    g.accent = p.accent;
    g.fin = p.fin;
  }
  return g;
}

void drawFish(Canvas &c, const Genome &g, const FishPose &p) {
  const float unit = p.length / SPAN;
  const Species &s = SPECIES[g.species];
  const float body = s.height + (s.dorsal > s.ventral ? s.dorsal : s.ventral);
  rasterise(c, p.x, p.y, unit, p.facing, (body > s.tail ? body : s.tail) + 0.1f, p.alpha, p.haze, p.hazeAmount,
            [&](float u) { return FishColumn(g, u, p.phase); });

  if (p.length < 6.5f || fabsf(p.facing) < 0.5f) return;
  // The eye is snapped to a pixel; blurred over several it stops reading as
  // an eye.
  float u = 0.56f - (NOSE + TAIL_TIP) / 2;
  int ex = (int)floorf(p.x + u * unit * p.facing);
  int ey = (int)floorf(p.y - s.height * 0.28f * unit);
  c.blend(ex, ey, g.ghost ? Rgb{235, 250, 255} : Rgb{8, 8, 20}, p.alpha);
  if (p.length > 11 && !g.ghost)
    c.blend(ex + (p.facing > 0 ? -1 : 1), ey, {255, 255, 255}, p.alpha * 0.8f);
}

void drawShark(Canvas &c, float x, float y, float length, int heading, float phase) {
  const float unit = length / SPAN;
  rasterise(c, x, y, unit, heading, 0.62f, 1, {0, 0, 0}, 0,
            [&](float u) { return SharkColumn(u, phase); });
  int ex = (int)floorf(x + (0.70f - (NOSE + TAIL_TIP) / 2) * unit * heading);
  int ey = (int)floorf(y - 0.055f * unit);
  c.set(ex, ey, {255, 40, 20});
}

Rgb coralColour(uint32_t nameHash) {
  // Skip the blues and cyans, which would vanish into the water.
  float hue = 0.78f + (mixHash(nameHash) % 1000) / 1000.0f * 0.62f;
  return hsv(hue, 0.78f, 1);
}

void drawCoral(Canvas &c, const Coral &k, float time) {
  const uint32_t s = mixHash(k.seed);
  const float lean = ((s >> 8) & 255) / 255.0f - 0.5f;
  const float sway = sinf(time * 0.9f + (s & 63)) * 0.8f;
  const Rgb dark = scale(k.colour, 0.42f);
  const Rgb tip = mix(k.colour, {255, 255, 255}, 0.15f + 0.55f * k.glow);
  const int h = (int)(k.height + 0.5f);

  switch (s % 4) {
    case 0: // anemone: a fan of waving tentacles
      for (int t = -2; t <= 2; t++) {
        for (int i = 0; i < h; i++) {
          float f = (float)i / h;
          float x = k.x + t * (0.7f + f * 0.75f) +
                    sinf(time * 1.6f + t * 0.9f + f * 2.5f + (s & 31)) * f * 1.1f;
          float shorten = abs(t) * 0.14f;
          if (f > 1 - shorten) break;
          bool end = (float)(i + 1) / h > 1 - shorten || i == h - 1;
          c.dot(x, k.base - i, end ? tip : mix(dark, k.colour, f), 0.9f);
        }
      }
      break;
    case 1: { // branching coral
      for (int i = 0; i < h; i++) {
        float f = (float)i / h;
        Rgb col = i == h - 1 ? tip : mix(dark, k.colour, f);
        float x = k.x + lean * i * 0.4f + sway * f * 0.4f;
        c.dot(x, k.base - i, col, 1);
        for (int side = -1; side <= 1; side += 2) {
          int from = side < 0 ? h / 4 : h / 3;
          int reach = i - from;
          if (reach > 0 && i < h - (side < 0 ? 1 : 0)) {
            float out = reach < 3 ? reach : 2.5f + (reach - 3) * 0.2f;
            c.dot(x + side * out, k.base - i, i >= h - 2 ? tip : col, 1);
          }
        }
      }
      break;
    }
    case 2: // sea fan: a latticed disc on a stalk
      for (int i = 0; i < h; i++) {
        float f = (float)i / h;
        float half = i < 2 ? 0.4f : sinf((f * 0.85f + 0.15f) * 3.05f) * h * 0.46f;
        for (int d = -4; d <= 4; d++) {
          if (fabsf((float)d) > half) continue;
          bool rim = fabsf((float)d) > half - 1 || i == h - 1;
          bool hole = ((d + i) & 1) && !rim;
          c.dot(roundf(k.x) + d, k.base - i,
                rim ? mix(k.colour, tip, f) : (hole ? scale(dark, 0.7f) : k.colour),
                hole ? 0.55f : 0.95f);
        }
      }
      break;
    default: // tube sponges of different heights
      for (int t = -1; t <= 1; t++) {
        int th = h - abs(t) * (1 + ((s >> (12 + t)) & 1)) - (t == 0 ? 0 : 1);
        for (int i = 0; i < th; i++) {
          float f = (float)i / h;
          int x = (int)roundf(k.x) + t * 2;
          Rgb col = mix(dark, k.colour, 0.35f + 0.65f * f);
          c.blend(x, (int)k.base - i, i == th - 1 ? tip : col, 1);
          c.blend(x + 1, (int)k.base - i, i == th - 1 ? scale(tip, 0.6f) : scale(col, 0.6f), 1);
        }
      }
      break;
  }
}
