#include "views.h"

#include "creatures.h"

static constexpr float TAU = 6.2831853f;

static Rgb deviceColour(const Device &d) {
  if (d.isAp) return coralColour(d.nameHash ? d.nameHash : d.id);
  return Genome::fish(d.id, d.randomised).body;
}

// Channel activity as 13 bars, 2 px each.
static void drawChannels(Canvas &c, const World &world, int x, int bottom, int height) {
  float peak = 12;
  for (int ch = 1; ch <= CHANNELS; ch++) {
    if (world.channelLoad[ch] > peak) peak = world.channelLoad[ch];
  }
  for (int ch = 1; ch <= CHANNELS; ch++) {
    int left = x + (ch - 1) * 2;
    bool tuned = ch == world.channel;
    float level = sqrtf(world.channelLoad[ch] / peak) * (height - 1);
    for (int i = 0; i < height; i++) {
      if (i > 0 && i > level) break;
      Rgb col = i == 0 ? Rgb{40, 60, 90}
                       : mix({30, 200, 160}, {255, 190, 60}, (float)i / height);
      if (tuned) col = mix(col, {255, 255, 255}, 0.7f);
      c.set(left, bottom - i, col);
    }
  }
}

void drawRadar(Canvas &c, const World &world, float time) {
  constexpr float CX = 15.5f, CY = 15.5f, R = 15.5f;
  const float sweep = fmodf(time * 1.6f, TAU);

  // How long ago the beam passed this angle, 0 (just now) to 1 (a full turn).
  auto age = [&](float angle) {
    float a = sweep - angle;
    a -= floorf(a / TAU) * TAU;
    return a / TAU;
  };

  c.clear();
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < H; x++) {
      float dx = x - CX, dy = y - CY;
      float r = sqrtf(dx * dx + dy * dy);
      if (r > R + 0.3f) continue;
      float trail = 1 - age(atan2f(dy, dx)) * 3.2f;
      float g = 26 + (trail > 0 ? 92 * trail * trail : 0);
      bool ring = fabsf(r - 15) < 0.55f || fabsf(r - 10) < 0.5f || fabsf(r - 5) < 0.5f;
      if (ring) g += 34;
      c.px[y][x] = {0, (uint8_t)g, (uint8_t)(g * 0.55f)};
    }
  }

  for (int i = 0; i < world.count; i++) {
    const Device &d = world.devices[i];
    uint32_t h = mixHash(d.id);
    float angle = (h & 0xffff) / 65536.0f * TAU;
    float r = 2.5f + (1 - d.nearness()) * 12;
    int x = (int)lroundf(CX + cosf(angle) * r), y = (int)lroundf(CY + sinf(angle) * r);
    float glow = 1 - age(angle);
    float alpha = 0.40f + 0.60f * glow * glow;
    if (d.randomised && !d.isAp) alpha *= 0.65f;
    Rgb col = deviceColour(d);
    c.blend(x, y, col, alpha);
    if (d.isAp) { // networks are little crosses
      c.blend(x - 1, y, col, alpha * 0.45f);
      c.blend(x + 1, y, col, alpha * 0.45f);
      c.blend(x, y - 1, col, alpha * 0.45f);
      c.blend(x, y + 1, col, alpha * 0.45f);
    }
  }
  c.set(15, 15, {255, 255, 255});
  c.set(16, 15, {255, 255, 255});
  c.set(15, 16, {255, 255, 255});
  c.set(16, 16, {255, 255, 255});

  // Legend: a tiny fish, ghost and coral with their counts.
  Genome fish{};
  fish.species = 0;
  fish.pattern = 4;
  fish.body = {255, 130, 20};
  fish.fin = {255, 90, 0};
  FishPose pose{38, 3, 8, 1, time * 5, 1, {0, 0, 0}, 0};
  drawFish(c, fish, pose);
  fish.ghost = true;
  fish.body = fish.fin = {150, 230, 255};
  pose.y = 10;
  drawFish(c, fish, pose);
  for (int i = 0; i < 4; i++) {
    c.set(38, 19 - i, {255, 80, 160});
    if (i > 1) {
      c.set(36, 19 - i, {255, 80, 160});
      c.set(40, 19 - i, {255, 80, 160});
    }
  }
  c.set(37, 17, {255, 80, 160});
  c.set(39, 17, {255, 80, 160});
  c.number(62, 1, world.fish, {255, 170, 80});
  c.number(62, 8, world.ghosts, {150, 220, 245});
  c.number(62, 15, world.corals, {255, 130, 190});

  drawChannels(c, world, 36, 31, 9);
}

void drawStats(Canvas &c, const World &world, float) {
  c.clear();
  const Rgb label = {110, 150, 180};
  c.text(1, 0, "FISH", label);
  c.number(62, 0, world.fish, {255, 170, 60});
  c.text(1, 6, "GHOSTS", label);
  c.number(62, 6, world.ghosts, {160, 230, 255});
  c.text(1, 12, "CORAL", label);
  c.number(62, 12, world.corals, {255, 110, 180});
  c.text(1, 18, "FRAMES/S", label);
  c.number(62, 18, (uint32_t)(world.framesPerSecond + 0.5f), {130, 255, 160});
  c.text(1, 24, "SHARKS", label);
  c.number(62, 24, world.deauths, world.deauths ? Rgb{255, 80, 60} : Rgb{120, 130, 140});
  // Which channel the radio is on right now.
  for (int ch = 1; ch <= CHANNELS; ch++) {
    Rgb col = ch == world.channel ? Rgb{255, 255, 255} : Rgb{40, 60, 90};
    for (int i = 0; i < 3; i++) c.set(6 + (ch - 1) * 4 + i, 31, col);
  }
}
