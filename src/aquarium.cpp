// Ahead of the includes so the inline canvas helpers are covered too.
#pragma GCC optimize("O2") // the Arduino default is -Os

#include "aquarium.h"

static constexpr float SHARK_LENGTH = 34;
static constexpr float SHARK_SPEED = 13;
static constexpr float TOP = 3;

Aquarium::Aquarium() {
  for (int x = 0; x < W; x++) {
    sand_[x] = (uint8_t)lroundf(29.3f + 0.9f * sinf(x * 0.13f + 1) + 0.6f * sinf(x * 0.31f));
  }
}

float Aquarium::random() {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return (rng_ & 0xffffff) / 16777216.0f;
}

// ---- casting ---------------------------------------------------------------

void Aquarium::populate(const World &world) {
  castFish(world);
  castReef(world);
}

void Aquarium::castFish(const World &world) {
  struct Candidate {
    const Device *device;
    float score;
  };
  static Candidate best[MAX_FISH]; // sorted, best first
  int chosen = 0, total = 0;

  auto onStage = [&](uint32_t id) -> Fish * {
    for (Fish &f : fish_) {
      if (f.used && f.id == id) return &f;
    }
    return nullptr;
  };

  for (int i = 0; i < world.count; i++) {
    const Device &d = world.devices[i];
    if (d.isAp) continue;
    total++;
    // Near and busy devices win. Whoever is already swimming gets a bonus so
    // two similar devices do not keep swapping places.
    const Fish *f = onStage(d.id);
    float score = d.rssi + 14 * d.activity() + (f && !f->leaving ? 9 : 0);
    int at = chosen < MAX_FISH ? chosen++ : MAX_FISH;
    if (at == MAX_FISH) {
      if (score <= best[MAX_FISH - 1].score) continue;
      at = MAX_FISH - 1;
    }
    while (at > 0 && best[at - 1].score < score) {
      best[at] = best[at - 1];
      at--;
    }
    best[at] = {&d, score};
  }

  for (Fish &f : fish_) {
    if (f.used) f.leaving = true;
  }

  // In a quiet room even faint devices get a visible fish; in a crowd only
  // the nearest few may be big, or the tank turns into soup.
  const float smallest = 7 - 2.5f * clampf((total - 6) / 12.0f, 0, 1);
  const bool crowded = total > 8;
  for (int rank = 0; rank < chosen; rank++) {
    const Device &d = *best[rank].device;
    Fish *f = onStage(d.id);
    if (!f) {
      spawn(d);
      f = onStage(d.id);
      if (!f) continue; // stage still full of leavers, try again next time
    }
    f->leaving = false;
    f->nearness = d.nearness();
    f->activity = d.activity();
    float allowed = !crowded ? 15 : rank < 2 ? 14 : rank < 5 ? 11 : rank < 10 ? 8 : 6;
    float wanted = smallest + (15 - smallest) * powf(f->nearness, 1.4f);
    f->targetLength = wanted < allowed ? wanted : allowed;
  }

  planktonCount_ = 0;
  for (int i = 0; i < world.count && planktonCount_ < MAX_PLANKTON; i++) {
    const Device &d = world.devices[i];
    if (!d.isAp && !onStage(d.id)) plankton_[planktonCount_++] = {d.id, d.activity()};
  }
}

void Aquarium::spawn(const Device &d) {
  for (Fish &f : fish_) {
    if (f.used) continue;
    f = Fish{};
    f.used = true;
    f.id = d.id;
    f.genome = Genome::fish(d.id, d.randomised);
    f.length = f.targetLength = 5;
    f.heading = random() < 0.5f ? 1 : -1;
    f.facing = f.heading;
    f.x = f.heading > 0 ? -8 : W + 8; // swims in from the side
    f.homeY = 5 + (mixHash(d.id) % 1000) / 1000.0f * 19;
    f.y = f.homeY;
    f.vx = f.heading * 8;
    f.vy = 0;
    f.phase = f.clock = random() * 6.28f;
    f.alpha = 0;
    f.turnIn = 6 + random() * 12;
    f.bubbleIn = random() * 4;
    f.startled = 0;
    return;
  }
}

void Aquarium::castReef(const World &world) {
  for (Reef &r : reef_) r.strength = -200;

  for (int i = 0; i < world.count; i++) {
    const Device &d = world.devices[i];
    if (!d.isAp) continue;

    Reef *home = nullptr;
    for (Reef &r : reef_) {
      if (r.used && r.id == d.id) home = &r;
    }
    if (!home) {
      // Prefer a spot derived from the hash so a network tends to come back
      // to the same place, then the next free one.
      uint32_t first = mixHash(d.id) % MAX_CORALS;
      for (int k = 0; k < MAX_CORALS && !home; k++) {
        Reef &r = reef_[(first + k * 2) % MAX_CORALS];
        if (!r.used) home = &r;
      }
      if (!home) continue;
      int slot = home - reef_;
      *home = Reef{};
      home->used = true;
      home->id = d.id;
      home->coral.seed = d.id;
      home->coral.x = (slot + 0.5f) * W / MAX_CORALS + ((d.id >> 9) % 3) - 1.0f;
      home->coral.base = sand_[(int)clampf(home->coral.x, 0, W - 1)];
      home->coral.height = 0;
    }
    home->strength = d.rssi;
    home->coral.colour = coralColour(d.nameHash ? d.nameHash : d.id);
    home->targetHeight = 4 + 7 * d.nearness();
    home->targetGlow = d.activity();
  }

  // A clearly stronger network may displace the weakest coral, which shrinks
  // back into the sand first and frees its spot.
  float strongestHomeless = -200;
  Reef *weakest = nullptr;
  for (int i = 0; i < world.count; i++) {
    const Device &d = world.devices[i];
    bool housed = !d.isAp;
    for (Reef &r : reef_) housed = housed || (r.used && r.id == d.id);
    if (!housed && d.rssi > strongestHomeless) strongestHomeless = d.rssi;
  }
  for (Reef &r : reef_) {
    if (!r.used) continue;
    if (r.strength <= -200) r.targetHeight = 0; // gone off the air
    else if (!weakest || r.strength < weakest->strength) weakest = &r;
  }
  if (weakest && strongestHomeless > weakest->strength + 8) weakest->targetHeight = 0;
}

// ---- motion ----------------------------------------------------------------

void Aquarium::feed() {
  static const Rgb colours[] = {{255, 170, 60}, {255, 110, 70}, {240, 220, 110}};
  float centre = 14 + random() * 36;
  int dropped = 0;
  for (Flake &k : food_) {
    if (k.used || dropped >= 7) continue;
    k.used = true;
    k.x = centre + (random() - 0.5f) * 14;
    k.y = -random() * 4;
    k.drift = random() * 6.28f;
    k.colour = colours[dropped % 3];
    dropped++;
  }
}

void Aquarium::summonShark() {
  if (shark_.active) return;
  shark_.active = true;
  shark_.heading = random() < 0.5f ? 1 : -1;
  shark_.x = shark_.heading > 0 ? -SHARK_LENGTH * 0.6f : W + SHARK_LENGTH * 0.6f;
  shark_.y = 12 + random() * 5;
  shark_.phase = 0;
}

void Aquarium::bubble(float x, float y) {
  for (Bubble &b : bubbles_) {
    if (b.used) continue;
    b = {x, y, 5 + random() * 4, random() * 6.28f, true};
    return;
  }
}

static float approach(float v, float target, float step) {
  if (v < target) return v + step > target ? target : v + step;
  return v - step < target ? target : v - step;
}

void Aquarium::moveFish(Fish &f, float dt) {
  f.length += (f.targetLength - f.length) * clampf(dt * 0.8f, 0, 1);
  f.alpha = approach(f.alpha, 1, dt * 1.5f);
  f.clock += dt;
  f.startled = approach(f.startled, 0, dt * 0.7f);

  float speed = (2.2f + 15 * f.activity * f.activity) * (0.75f + 0.45f * f.nearness);
  speed *= 1 + 0.25f * sinf(f.clock * 0.7f); // burst and glide
  float targetY = f.homeY + 2.2f * sinf(f.clock * 0.35f);
  float climb = 3;

  if (f.leaving) {
    f.heading = f.x < W / 2 ? -1 : 1;
    speed = speed < 7 ? 7 : speed;
    if (f.x < -f.length || f.x > W + f.length) {
      f.used = false;
      return;
    }
  } else {
    f.turnIn -= dt;
    const float margin = f.length * 0.45f;
    if (f.x < margin) f.heading = 1;
    else if (f.x > W - margin) f.heading = -1;
    else if (f.turnIn <= 0) {
      f.heading = -f.heading;
      f.turnIn = 7 + random() * 16;
    }

    // Food: the nearest flake is irresistible once it has sunk a little.
    Flake *meal = nullptr;
    float reach = 30;
    for (Flake &k : food_) {
      if (!k.used || k.y < 5) continue;
      float dist = fabsf(k.x - f.x) + fabsf(k.y - f.y);
      if (dist < reach) {
        reach = dist;
        meal = &k;
      }
    }
    if (meal) {
      if (fabsf(meal->x - f.x) > f.length * 0.3f) f.heading = meal->x > f.x ? 1 : -1;
      targetY = meal->y;
      climb = 9;
      speed = speed < 11 ? 11 : speed;
      float mouth = f.x + f.facing * f.length * 0.45f;
      if (fabsf(meal->x - mouth) < 2 + f.length * 0.15f && fabsf(meal->y - f.y) < 2.2f) {
        meal->used = false;
        bubble(mouth, f.y - 1);
      }
    }
  }

  if (shark_.active) {
    float dx = f.x - shark_.x;
    if (fabsf(dx) < 26) {
      f.startled = 1;
      if (!f.leaving && f.x > 4 && f.x < W - 4) f.heading = dx > 0 ? 1 : -1;
      targetY = f.y < shark_.y ? TOP + f.length * 0.25f : 26;
      climb = 16;
    }
  }
  if (f.startled > 0) speed += 20 * f.startled;

  f.facing = approach(f.facing, f.heading, dt * (f.startled > 0 ? 7 : 3.2f));
  f.vx += (f.facing * speed - f.vx) * clampf(dt * 2.5f, 0, 1);
  f.vy += (clampf(targetY - f.y, -1, 1) * climb - f.vy) * clampf(dt * 2, 0, 1);
  f.x += f.vx * dt;
  f.y = clampf(f.y + f.vy * dt, TOP + f.length * 0.2f, 27 - f.length * 0.2f);
  f.phase += dt * (3.5f + fabsf(f.vx) * 0.75f);
  if (f.phase > 6283) f.phase -= 6283;

  f.bubbleIn -= dt * (0.25f + 5 * f.activity * f.activity);
  if (f.bubbleIn <= 0) {
    f.bubbleIn = 1.2f + random() * 2.5f;
    if (f.length > 6) bubble(f.x + f.facing * f.length * 0.5f, f.y - 1);
  }
}

void Aquarium::update(float dt) {
  dt = clampf(dt, 0, 0.1f);
  time_ += dt;
  if (time_ > 6283.185f) time_ -= 6283.185f; // keep float precision for sinf

  for (Fish &f : fish_) {
    if (f.used) moveFish(f, dt);
  }

  // Fish of similar depth nudge each other apart.
  for (int i = 0; i < MAX_FISH; i++) {
    for (int j = i + 1; j < MAX_FISH; j++) {
      Fish &a = fish_[i], &b = fish_[j];
      if (!a.used || !b.used) continue;
      float room = (a.length + b.length) * 0.32f;
      float dx = a.x - b.x, dy = a.y - b.y;
      if (fabsf(dx) > room * 1.4f || fabsf(dy) > room) continue;
      float push = (dy >= 0 ? 1 : -1) * dt * 2.5f * (1 - fabsf(dy) / room);
      a.y += push;
      b.y -= push;
      a.homeY = clampf(a.homeY + push * 0.5f, 5, 24);
      b.homeY = clampf(b.homeY - push * 0.5f, 5, 24);
    }
  }

  for (Reef &r : reef_) {
    if (!r.used) continue;
    r.coral.height = approach(r.coral.height, r.targetHeight, dt * 2.5f);
    r.coral.glow += (r.targetGlow - r.coral.glow) * clampf(dt * 3, 0, 1);
    if (r.targetHeight <= 0 && r.coral.height <= 0) r.used = false;
    else if (random() < dt * 0.35f * r.coral.glow)
      bubble(r.coral.x, r.coral.base - r.coral.height);
  }

  for (Bubble &b : bubbles_) {
    if (!b.used) continue;
    b.y -= b.speed * dt;
    b.wobble += dt * 5;
    b.x += sinf(b.wobble) * dt * 2;
    if (b.y < 1) b.used = false;
  }

  for (Flake &k : food_) {
    if (!k.used) continue;
    k.drift += dt * 2;
    k.y += dt * 2.6f;
    k.x += sinf(k.drift) * dt * 1.6f;
    if (k.y > 29) k.used = false;
  }

  if (shark_.active) {
    shark_.x += shark_.heading * SHARK_SPEED * dt;
    shark_.phase += dt * 5;
    shark_.y += sinf(shark_.phase * 0.25f) * dt * 1.5f;
    if (shark_.x < -SHARK_LENGTH || shark_.x > W + SHARK_LENGTH) shark_.active = false;
  }
  gloom_ = approach(gloom_, shark_.active ? 1 : 0, dt * 1.2f);
}

// ---- painting --------------------------------------------------------------

Rgb Aquarium::waterAt(float y) const {
  Rgb top = {8, 92, 138}, bottom = {4, 26, 72};
  Rgb c = mix(top, bottom, clampf(y / 28, 0, 1));
  return mix(c, {26, 14, 40}, gloom_ * 0.6f);
}

void Aquarium::drawWater(Canvas &c) {
  // Sunbeams lean to the left as they go down and drift slowly.
  int beam[W + H]; // 0..256
  for (int i = 0; i < W + H; i++) {
    float a = sinf(i * 0.21f + time_ * 0.23f) + sinf(i * 0.13f - time_ * 0.17f + 2) +
              0.6f * sinf(i * 0.47f + time_ * 0.41f);
    beam[i] = (int)(clampf((a - 0.5f) * 0.45f, 0, 1) * 256);
  }
  for (int y = 0; y < H; y++) {
    const Rgb base = waterAt(y);
    const float reach = clampf((1 - y / 30.0f) * (1 - 0.7f * gloom_), 0, 1);
    const int kr = (int)(26 * reach), kg = (int)(58 * reach), kb = (int)(52 * reach);
    const int *slanted = beam + y / 2;
    for (int x = 0; x < W; x++) {
      const int b = slanted[x];
      c.px[y][x] = {(uint8_t)(base.r + (kr * b >> 8)), (uint8_t)(base.g + (kg * b >> 8)),
                    (uint8_t)(base.b + (kb * b >> 8))};
    }
  }
  // The surface, seen from below.
  for (int x = 0; x < W; x++) {
    float w = sinf(x * 0.35f + time_ * 1.3f) + sinf(x * 0.17f - time_ * 0.9f);
    c.blend(x, 0, {150, 230, 245}, 0.38f + 0.2f * w);
    c.blend(x, 1, {110, 210, 235}, clampf(0.12f + 0.14f * w, 0, 1));
  }
}

void Aquarium::drawSeabed(Canvas &c) {
  for (int x = 0; x < W; x++) {
    float shimmer = clampf(sinf(x * 0.5f + time_ * 0.8f) + sinf(x * 0.29f - time_ * 0.6f), 0, 2);
    for (int y = sand_[x]; y < H; y++) {
      uint32_t grain = mixHash(x * 71 + y * 977);
      float light = 0.80f + (grain & 31) / 100.0f - (y - sand_[x]) * 0.12f + shimmer * 0.12f;
      Rgb sand = (grain >> 8) % 23 == 0 ? Rgb{96, 92, 110} : Rgb{128, 102, 74};
      c.px[y][x] = scale(sand, light * (1 - 0.35f * gloom_));
    }
  }
}

void Aquarium::draw(Canvas &c) {
  drawWater(c);

  // Everyone who did not make the cut drifts by as plankton.
  for (int i = 0; i < planktonCount_; i++) {
    const Plankton &p = plankton_[i];
    uint32_t h = mixHash(p.id ^ 0x5bd1e995);
    float speed = 0.5f + (h & 7) * 0.12f;
    float x = fmodf((h >> 4) % 640 / 10.0f + time_ * speed, W + 2) - 1;
    float y = 4 + (h >> 16) % 220 / 10.0f + sinf(time_ * 0.6f + (h & 63)) * 1.2f;
    float twinkle = 0.30f + 0.12f * sinf(time_ * 2 + (h & 31)) + 0.4f * p.activity;
    c.dot(x, y, {150, 225, 200}, twinkle);
  }

  // Far fish pass behind the reef, near ones in front of it.
  static const Fish *order[MAX_FISH];
  int n = 0;
  for (const Fish &f : fish_) {
    if (!f.used) continue;
    int at = n++;
    while (at > 0 && order[at - 1]->length > f.length) {
      order[at] = order[at - 1];
      at--;
    }
    order[at] = &f;
  }
  auto paint = [&](const Fish &f) {
    FishPose p;
    p.x = f.x;
    p.y = f.y;
    p.length = f.length;
    p.facing = f.facing;
    p.phase = f.phase;
    p.alpha = f.alpha * (f.genome.ghost ? 0.72f + 0.12f * sinf(f.clock * 1.3f) : 1);
    p.haze = waterAt(f.y);
    p.hazeAmount = (f.genome.ghost ? 0.2f : 0.42f) * (1 - clampf((f.length - 4) / 7, 0, 1));
    drawFish(c, f.genome, p);
  };

  int i = 0;
  for (; i < n && order[i]->length < 7.5f; i++) paint(*order[i]);
  drawSeabed(c);
  for (const Reef &r : reef_) {
    if (r.used) drawCoral(c, r.coral, time_);
  }
  for (const Flake &k : food_) {
    if (k.used) c.dot(k.x, k.y, k.colour, 1);
  }
  for (; i < n; i++) paint(*order[i]);
  if (shark_.active)
    drawShark(c, shark_.x, shark_.y, SHARK_LENGTH, shark_.heading, shark_.phase);

  for (const Bubble &b : bubbles_) {
    if (b.used) c.dot(b.x, b.y, {190, 240, 255}, 0.65f);
  }
}
