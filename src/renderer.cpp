#pragma GCC optimize("O3")
#include "renderer.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const int INFO_VIEW_FRAMES = 120 * 60; // info views fall back to the world
static const int FOCUS_FRAMES = 8 * 60;

// 3x5 font, one byte per row, bit 2 = left. Space to Z.
struct Glyph { char c; uint8_t row[5]; };
static const Glyph FONT[] = {
  {'0', {7, 5, 5, 5, 7}}, {'1', {2, 6, 2, 2, 7}}, {'2', {7, 1, 7, 4, 7}}, {'3', {7, 1, 3, 1, 7}},
  {'4', {5, 5, 7, 1, 1}}, {'5', {7, 4, 7, 1, 7}}, {'6', {7, 4, 7, 5, 7}}, {'7', {7, 1, 2, 2, 2}},
  {'8', {7, 5, 7, 5, 7}}, {'9', {7, 5, 7, 1, 7}}, {'A', {2, 5, 7, 5, 5}}, {'B', {6, 5, 6, 5, 6}},
  {'C', {3, 4, 4, 4, 3}}, {'D', {6, 5, 5, 5, 6}}, {'E', {7, 4, 6, 4, 7}}, {'F', {7, 4, 6, 4, 4}},
  {'G', {3, 4, 5, 5, 3}}, {'H', {5, 5, 7, 5, 5}}, {'I', {7, 2, 2, 2, 7}}, {'J', {1, 1, 1, 5, 2}},
  {'K', {5, 5, 6, 5, 5}}, {'L', {4, 4, 4, 4, 7}}, {'M', {5, 7, 7, 5, 5}}, {'N', {6, 5, 5, 5, 5}},
  {'O', {2, 5, 5, 5, 2}}, {'P', {6, 5, 6, 4, 4}}, {'Q', {2, 5, 5, 6, 3}}, {'R', {6, 5, 6, 5, 5}},
  {'S', {3, 4, 2, 1, 6}}, {'T', {7, 2, 2, 2, 2}}, {'U', {5, 5, 5, 5, 7}}, {'V', {5, 5, 5, 5, 2}},
  {'W', {5, 5, 7, 7, 5}}, {'X', {5, 5, 2, 5, 5}}, {'Y', {5, 5, 2, 2, 2}}, {'Z', {7, 1, 2, 4, 7}},
  {'?', {7, 1, 2, 0, 2}}, {'.', {0, 0, 0, 0, 2}}, {':', {0, 2, 0, 2, 0}}, {'-', {0, 0, 7, 0, 0}},
};

// Saturated, roughly equal-brightness hue circle.
void hueColor(uint8_t hue, float c[3]) {
  float h = hue * (6.0f / 256.0f);
  int i = (int)h;
  float f = h - i, q = 1 - f;
  static const uint8_t R[6] = {0, 1, 2, 2, 3, 0}, G[6] = {3, 0, 0, 1, 2, 2}, B[6] = {2, 2, 3, 0, 0, 1};
  float v[4] = {1, q, 0, f};
  c[0] = v[R[i]]; c[1] = v[G[i]]; c[2] = v[B[i]];
  float lum = 0.35f * c[0] + 0.5f * c[1] + 0.22f * c[2] + 0.25f;
  for (int k = 0; k < 3; k++) c[k] = (c[k] + 0.03f) * 0.62f / lum;
}

void Renderer::begin() {
  memset((void *)this, 0, sizeof *this);
  for (int i = 0; i <= 1024; i++) encode[i] = (uint8_t)(255.0f * powf(i / 1024.0f, 1 / 2.4f) + 0.5f);
  focus = -1;
}

void Renderer::setView(View v) {
  current = v;
  viewSince = frames;
  focus = -1;
}

void Renderer::say(const char *a, const char *b, int n) {
  snprintf(msg[0], sizeof msg[0], "%s", a);
  snprintf(msg[1], sizeof msg[1], "%s", b);
  msgFrames = msgTotal = n;
}

void Renderer::bang() {
  memset(ripples, 0, sizeof ripples);
  for (int i = 0; i < WORLD_AREA; i++) {
    float dx = i % WORLD_W - 31.5f, dy = i / WORLD_W - 15.5f;
    float v = 3.0f * expf(-(dx * dx + dy * dy) / 60.0f);
    glow[i][0] = v; glow[i][1] = v * 0.85f; glow[i][2] = v * 0.7f;
  }
  ripple(32, 16, 0.5f, 2.2f, 0.975f, 20, 0.7f);
  ripple(32, 16, 0.3f, 1.2f, 0.98f, 150, 0.2f);
  aurora = 0;
  msgFrames = 0;
  primed = false;
}

void Renderer::ripple(float x, float y, float speed, float strength, float fade, uint8_t hue, float white) {
  int slot = 0;
  for (int i = 1; i < 12; i++) if (ripples[i].life < ripples[slot].life) slot = i;
  Ripple &r = ripples[slot];
  r.x = x; r.y = y; r.r = 0; r.speed = speed; r.life = strength; r.fade = fade;
  hueColor(hue, r.c);
  for (int k = 0; k < 3; k++) r.c[k] = r.c[k] * (1 - white) + white;
}

// ---------------------------------------------------------------------------
// Capture
// ---------------------------------------------------------------------------
static void formatAge(char *s, size_t n, uint32_t t) {
  uint32_t d = t / 86400, h = t / 3600 % 24, m = t / 60 % 60;
  if (d) snprintf(s, n, "%luD %luH %luM", (unsigned long)d, (unsigned long)h, (unsigned long)m);
  else if (h) snprintf(s, n, "%luH %luM", (unsigned long)h, (unsigned long)m);
  else snprintf(s, n, "%luM %luS", (unsigned long)m, (unsigned long)(t % 60));
}

void Renderer::capture(const Universe &u) {
  dotCount = u.count;
  for (int i = 0; i < u.count; i++) {
    const Cell &c = u.cells[i];
    Dot &d = dots[i];
    d.x = c.x; d.y = c.y; d.type = c.sp * KINDS + c.kind; d.hurt = c.hurt;
    // Newborns fade in, the starving fade out.
    float l = 0.35f + 0.55f * c.energy;
    if (c.age < 3) l *= 0.4f + 0.2f * c.age;
    d.level = (uint8_t)(l > 1.25f ? 250 : l < 0 ? 0 : l * 200);
  }
  for (int s = 0; s < MAX_SPECIES; s++) {
    if (!u.species[s].id) continue;
    float base[3], side[3];
    hueColor(u.species[s].g.hue, base);
    hueColor(u.species[s].g.hue + 26, side);
    for (int k = 0; k < 3; k++) {
      typeColor[s * KINDS][k] = base[k];
      typeColor[s * KINDS + 1][k] = 0.45f * base[k] + 0.42f; // pale nucleus
      typeColor[s * KINDS + 2][k] = side[k] * 0.85f;
    }
  }
  // Fields move slowly, so copy a quarter per frame.
  int from = (frames & 3) * (WORLD_AREA / 4);
  int to = from + WORLD_AREA / 4;
  if (!primed) from = 0, to = WORLD_AREA;
  auto pack = [](float v, float scale) { v *= scale; return (uint8_t)(v < 255 ? v : 255); };
  for (int i = from; i < to; i++) {
    fieldLight[0][i] = pack(u.light[0][i], 100);
    fieldLight[1][i] = pack(u.light[1][i], 100);
    fieldDetritus[i] = pack(u.detritus[i], 80);
  }

  Laws l = u.laws();
  // Light is tinted within the blue-teal-violet range; rot glows warm.
  float t = (l.hue & 127) / 127.0f;
  if (l.hue & 128) t = 1 - t;
  mood[0][0] = 0.05f; mood[0][1] = 0.30f + 0.35f * t; mood[0][2] = 0.75f - 0.25f * t;
  mood[1][0] = 0.30f + 0.25f * t; mood[1][1] = 0.06f; mood[1][2] = 0.75f - 0.2f * t;
  blightTint[0] = 0.60f; blightTint[1] = 0.20f; blightTint[2] = 0.10f + 0.2f * t;

  meteorOn = u.meteor.ticksLeft > 0;
  if (meteorOn) {
    mx = u.meteor.x; my = u.meteor.y;
    hueColor(u.meteor.hue, mColor);
    for (int k = 0; k < 3; k++) mColor[k] = mColor[k] * 0.6f + 0.6f;
  }

  if (!primed) eventSeen = u.eventHead;
  primed = true;
  if ((uint8_t)(u.eventHead - eventSeen) > 16) eventSeen = u.eventHead - 16;
  for (; eventSeen != u.eventHead; eventSeen++) {
    const Event &e = u.events[eventSeen & 15];
    switch (e.type) {
      case Event::IMPACT: ripple(e.x, e.y, 0.55f, 2.4f, 0.955f, e.hue, 0.5f); ripple(e.x, e.y, 0.3f, 1.2f, 0.965f, 0, 0.1f); break;
      case Event::SEEDED: ripple(e.x, e.y, 0.3f, 1.6f, 0.965f, e.hue, 0.2f); break;
      case Event::SPECIATION: ripple(e.x, e.y, 0.12f, 0.8f, 0.96f, e.hue, 0.3f); break;
      case Event::KILL: ripple(e.x, e.y, 0.10f, 0.35f, 0.90f, 0, 0.0f); break;
      case Event::ERA: {
        aurora = 1; auroraHue = e.hue;
        char a[24], b[24];
        snprintf(a, sizeof a, "ERA %lu", (unsigned long)u.eraIndex + 1);
        u.eraName(b);
        say(a, b, 7 * 60);
        break;
      }
      default: break;
    }
  }

  if (current == VIEW_CHRONICLE) {
    snprintf(line[0], 24, "UNIVERSE %lu", (unsigned long)u.number);
    formatAge(line[1], 24, u.seconds());
    u.eraName(line[2]);
    snprintf(line[3], 24, "ERA %lu", (unsigned long)u.eraIndex + 1);
    snprintf(line[4], 24, "POP %d SP %d", u.count, u.livingSpecies);
  } else if (current == VIEW_HOUR) {
    memcpy(chart, u.hour, sizeof chart); chartCols = u.hourCols;
  } else if (current == VIEW_AGES) {
    memcpy(chart, u.ages, sizeof chart); chartCols = u.ageCols;
  } else if (current == VIEW_SPECIES) {
    uint32_t t = frames - viewSince;
    int f = u.topSpecies((t / FOCUS_FRAMES) % 5);
    if (f < 0) f = u.topSpecies(0);
    focus = f;
    if (f >= 0) {
      const Species &s = u.species[f];
      snprintf(line[0], 24, "%s", s.g.name);
      snprintf(line[1], 24, "%u", s.pop);
      focusHue = s.g.hue;
      memcpy(focusDiet, s.g.diet, DIETS);
    }
  }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
void Renderer::splat(float x, float y, const float c[3], float k) {
  // Bilinear, so motion is smooth below the pixel pitch.
  x += WORLD_W - 0.5f; y += WORLD_H - 0.5f;
  int ix = (int)x, iy = (int)y;
  float fx = x - ix, fy = y - iy;
  int x0 = ix & (WORLD_W - 1), x1 = (ix + 1) & (WORLD_W - 1);
  int y0 = (iy & (WORLD_H - 1)) * WORLD_W, y1 = ((iy + 1) & (WORLD_H - 1)) * WORLD_W;
  float w[4] = {(1 - fx) * (1 - fy) * k, fx * (1 - fy) * k, (1 - fx) * fy * k, fx * fy * k};
  float *p[4] = {glow[y0 + x0], glow[y0 + x1], glow[y1 + x0], glow[y1 + x1]};
  for (int i = 0; i < 4; i++) { p[i][0] += c[0] * w[i]; p[i][1] += c[1] * w[i]; p[i][2] += c[2] * w[i]; }
}

void Renderer::world(float dim) {
  const float keep = 0.90f;
  for (int i = 0; i < WORLD_AREA; i++) { glow[i][0] *= keep; glow[i][1] *= keep; glow[i][2] *= keep; }

  static const float grey[3] = {0.10f, 0.11f, 0.14f};
  static const float red[3] = {1.6f, 0.12f, 0.05f};
  bool spot = current == VIEW_SPECIES && focus >= 0;
  for (int i = 0; i < dotCount; i++) {
    const Dot &d = dots[i];
    const float *c = typeColor[d.type];
    if (spot && d.type / KINDS != focus) c = grey;
    splat(d.x, d.y, c, d.level * (0.14f / 200));
    if (d.hurt > 20 && !spot) splat(d.x, d.y, red, 0.05f);
  }
  if (meteorOn && mx > -4 && mx < WORLD_W + 4 && my > -4 && my < WORLD_H + 4) {
    float x = mx < 0 || mx >= WORLD_W || my < 0 || my >= WORLD_H ? -1 : mx;
    if (x >= 0) splat(mx, my, mColor, 0.9f);
  }

  // Bloom: each pixel leaks into its neighbours. Then fields underneath.
  // Fields shine with the square of their density, for contrast.
  float fieldK = spot ? 0.25f : 1.0f;
  for (int i = 0; i < 256; i++) lightGlow[i] = i * i * 1e-4f * 0.055f * fieldK;
  for (int y = 0; y < WORLD_H; y++) {
    const float(*g)[3] = glow + y * WORLD_W;
    const float(*u)[3] = glow + ((y + WORLD_H - 1) & (WORLD_H - 1)) * WORLD_W;
    const float(*d)[3] = glow + ((y + 1) & (WORLD_H - 1)) * WORLD_W;
    for (int x = 0; x < WORLD_W; x++) {
      int l = (x + WORLD_W - 1) & (WORLD_W - 1), r = (x + 1) & (WORLD_W - 1), i = y * WORLD_W + x;
      float l0 = lightGlow[fieldLight[0][i]], l1 = lightGlow[fieldLight[1][i]];
      float de = fieldDetritus[i] * (0.030f / 80) * fieldK;
      for (int k = 0; k < 3; k++) {
        float v = 0.80f * g[x][k] + 0.055f * (g[l][k] + g[r][k] + u[x][k] + d[x][k]) + l0 * mood[0][k] + l1 * mood[1][k] + de * blightTint[k];
        out[i][k] = v * dim;
      }
    }
  }

  // An era turning: curtains of light drift across the sky for a minute.
  if (aurora > 0) {
    float a = aurora < 0.15f ? aurora / 0.15f : aurora > 0.92f ? (1 - aurora) / 0.08f : 1;
    float c0[3], c1[3];
    hueColor(auroraHue, c0); hueColor(auroraHue + 70, c1);
    float t = frames * 0.013f;
    for (int x = 0; x < WORLD_W; x++) {
      float curtain = sinf(x * 0.19f + t) + sinf(x * 0.093f - t * 0.7f) + 0.6f * sinf(x * 0.41f + t * 1.7f);
      if (curtain <= 0) continue;
      float reach = 9 + 7 * sinf(x * 0.11f + t * 0.5f), k = curtain * 0.085f * a * dim;
      for (int y = 0; y < WORLD_H; y++) {
        float f = 1 - fabsf(y - reach) * (y > reach ? 0.16f : 0.07f);
        if (f <= 0) continue;
        float m = y / 24.0f; if (m > 1) m = 1;
        for (int j = 0; j < 3; j++) out[y * WORLD_W + x][j] += k * f * (c0[j] * (1 - m) + c1[j] * m);
      }
    }
    aurora -= 1.0f / (70 * 60);
  }
}

void Renderer::drawRipples() {
  for (int n = 0; n < 12; n++) {
    Ripple &r = ripples[n];
    if (r.life < 0.02f) { r.life = 0; continue; }
    r.r += r.speed; r.life *= r.fade;
    int reach = (int)r.r + 2;
    int ry = reach > 15 ? 15 : reach, rx = reach > 31 ? 31 : reach;
    int cx = (int)r.x, cy = (int)r.y;
    for (int y = cy - ry; y <= cy + ry; y++) for (int x = cx - rx; x <= cx + rx; x++) {
      float dx = x + 0.5f - r.x, dy = y + 0.5f - r.y;
      float e = fabsf(sqrtf(dx * dx + dy * dy) - r.r);
      if (e > 1.4f) continue;
      float k = (1 - e / 1.4f) * r.life * 0.6f;
      float *o = out[(y & (WORLD_H - 1)) * WORLD_W + (x & (WORLD_W - 1))];
      for (int j = 0; j < 3; j++) o[j] += r.c[j] * k;
    }
  }
}

void Renderer::drawChart() {
  int shift = CHART_COLS - chartCols; // newest at the right edge
  for (int x = 0; x < WORLD_W; x++) for (int y = 0; y < WORLD_H; y++) {
    float *o = out[y * WORLD_W + x];
    o[0] = o[1] = o[2] = 0;
    uint8_t h = x >= shift ? chart[x - shift][y] : 0;
    if (!h) { if (y == 15 && x < shift && (x & 3) == 1) o[2] = 0.02f; continue; }
    float c[3];
    hueColor(h, c);
    float k = 0.30f;
    if (y && chart[x - shift][y - 1] != h) k = 0.55f; // a bright edge between species
    if (x == WORLD_W - 1) k += 0.25f + 0.15f * sinf(frames * 0.1f);
    for (int j = 0; j < 3; j++) o[j] = c[j] * k;
  }
}

void Renderer::text(int x, int y, const char *s, float r, float g, float b, float k) {
  for (; *s; s++, x += 4) {
    for (const Glyph &gl : FONT) {
      if (gl.c != *s) continue;
      for (int j = 0; j < 5; j++) for (int i = 0; i < 3; i++) {
        int px = x + i, py = y + j;
        if (!(gl.row[j] >> (2 - i) & 1) || px < 0 || px >= WORLD_W || py < 0 || py >= WORLD_H) continue;
        float *o = out[py * WORLD_W + px];
        o[0] += (r - o[0]) * k; o[1] += (g - o[1]) * k; o[2] += (b - o[2]) * k;
      }
      break;
    }
  }
}

void Renderer::centered(int y, const char *s, float r, float g, float b, float k) {
  text((WORLD_W + 1 - (int)strlen(s) * 4) / 2, y, s, r, g, b, k);
}

void Renderer::shade(int y0, int y1, float k) {
  for (int i = y0 * WORLD_W; i < y1 * WORLD_W; i++) for (int j = 0; j < 3; j++) out[i][j] *= k;
}

void Renderer::draw(const BangPrompt &p) {
  if (current != VIEW_WORLD && frames - viewSince > (uint32_t)INFO_VIEW_FRAMES) setView(VIEW_WORLD);

  // The world keeps being rendered behind every view, so trails stay alive.
  world(current == VIEW_CHRONICLE ? 0.16f : 1.0f);
  uint32_t t = frames - viewSince;

  switch (current) {
    case VIEW_CHRONICLE:
      centered(1, line[0], 0.55f, 0.55f, 0.60f);
      centered(7, line[1], 0.95f, 0.65f, 0.25f);
      centered(14, line[3], 0.20f, 0.35f, 0.60f);
      centered(20, line[2], 0.30f, 0.65f, 0.80f);
      centered(26, line[4], 0.25f, 0.65f, 0.30f);
      break;
    case VIEW_HOUR:
    case VIEW_AGES:
      drawChart();
      if (t < 150) {
        shade(12, 20, 0.15f);
        centered(14, current == VIEW_HOUR ? "LAST HOUR" : "ALL OF TIME", 0.8f, 0.8f, 0.8f);
      }
      break;
    case VIEW_SPECIES:
      drawRipples();
      if (focus >= 0) {
        float c[3];
        hueColor(focusHue, c);
        shade(0, 7, 0.2f);
        text(1, 1, line[0], c[0], c[1], c[2]);
        text(20, 1, line[1], 0.5f, 0.5f, 0.5f);
        // Diet: the two lights, detritus, flesh
        static const float dc[DIETS][3] = {{0.05f, 0.5f, 0.6f}, {0.35f, 0.08f, 0.8f}, {0.7f, 0.35f, 0.05f}, {0.9f, 0.05f, 0.08f}};
        float sum = focusDiet[0] + focusDiet[1] + focusDiet[2] + focusDiet[3] + 1.0f;
        int x = 36;
        for (int d = 0; d < DIETS; d++) {
          int w = (int)(27 * focusDiet[d] / sum + 0.5f);
          for (int i = 0; i < w && x < WORLD_W - 1; i++, x++)
            for (int y = 2; y < 5; y++) memcpy(out[y * WORLD_W + x], dc[d], sizeof dc[d]);
        }
      }
      break;
    default:
      drawRipples();
      break;
  }

  if (msgFrames > 0) {
    if (current == VIEW_WORLD) {
      int in = msgTotal - msgFrames;
      float k = in < 40 ? in / 40.0f : msgFrames < 60 ? msgFrames / 60.0f : 1;
      shade(18, 32, 1 - 0.72f * k);
      centered(19, msg[0], 0.45f, 0.45f, 0.5f, k);
      centered(26, msg[1], 0.85f, 0.75f, 0.5f, k);
    }
    msgFrames--;
  }

  if (p.confirm) {
    shade(0, WORLD_H, 0.08f);
    centered(4, "END THIS", 0.9f, 0.2f, 0.1f);
    centered(11, "UNIVERSE?", 0.9f, 0.2f, 0.1f);
    centered(20, "PUSH KNOB", 0.7f, 0.7f, 0.7f);
    for (int x = 0; x < (int)(WORLD_W * p.timeLeft); x++) out[30 * WORLD_W + x][0] = 0.6f;
  } else if (p.hold > 0) {
    // The sky collapses toward the centre as the button is held.
    float r = 38 * (1 - p.hold);
    for (int i = 0; i < WORLD_AREA; i++) {
      float dx = i % WORLD_W - 31.5f, dy = i / WORLD_W - 15.5f, d = sqrtf(dx * dx + dy * dy);
      float k = d < r ? 1 : 0.06f;
      for (int j = 0; j < 3; j++) out[i][j] *= k;
      if (fabsf(d - r) < 1.0f) { out[i][0] += 0.7f; out[i][1] += 0.15f; }
    }
  }
  if (warning && (frames & 64)) out[WORLD_W - 1][0] = 0.6f;

  finish();
  frames++;
}

void Renderer::finish() {
  float load = 0;
  for (int i = 0; i < WORLD_AREA; i++) {
    float r = out[i][0], g = out[i][1], b = out[i][2];
    float m = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (m > 0.55f) {
      // Roll off highlights keeping the hue, bleeding a little to white.
      float v = 0.55f + 0.45f * (m - 0.55f) / (m - 0.55f + 0.6f);
      float k = v / m, w = (m - 0.55f) * 0.10f;
      if (w > 0.25f) w = 0.25f;
      r = r * k + (v - r * k) * w; g = g * k + (v - g * k) * w; b = b * k + (v - b * k) * w;
    }
    load += r + g + b;
    uint8_t *o = frame[i / WORLD_W][i % WORLD_W];
    o[0] = encode[(int)(r * 1024)]; o[1] = encode[(int)(g * 1024)]; o[2] = encode[(int)(b * 1024)];
  }
  lightLoad = load / (WORLD_AREA * 3);
}
