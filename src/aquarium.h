// The living tank: decides which devices become fish, moves them and paints
// the scene.
#pragma once

#include "creatures.h"
#include "devices.h"

constexpr int MAX_FISH = 18;
constexpr int MAX_CORALS = 9;
constexpr int MAX_BUBBLES = 40;
constexpr int MAX_PLANKTON = 70;
constexpr int MAX_FOOD = 14;

class Aquarium {
public:
  Aquarium();
  // Matches the cast to the devices currently heard. A few times a second is
  // plenty; motion happens in update().
  void populate(const World &world);
  void update(float dt);
  void draw(Canvas &c);

  void feed();
  void summonShark();

private:
  struct Fish {
    bool used = false;
    bool leaving = false;
    uint32_t id = 0;
    Genome genome;
    float x, y, vx, vy;
    float homeY;
    float length, targetLength;
    float nearness, activity;
    float facing;
    int heading;
    float phase, clock, alpha;
    float turnIn, bubbleIn, startled;
  };
  struct Reef {
    bool used = false;
    uint32_t id = 0;
    Coral coral;
    float targetHeight = 0, targetGlow = 0, strength = 0;
  };
  struct Bubble {
    float x, y, speed, wobble;
    bool used = false;
  };
  struct Flake {
    float x, y, drift;
    Rgb colour;
    bool used = false;
  };
  struct Plankton {
    uint32_t id;
    float activity;
  };
  struct Shark {
    bool active = false;
    float x, y, phase;
    int heading;
  };

  void castFish(const World &world);
  void castReef(const World &world);
  void spawn(const Device &d);
  void moveFish(Fish &f, float dt);
  void bubble(float x, float y);
  void drawWater(Canvas &c);
  void drawSeabed(Canvas &c);
  Rgb waterAt(float y) const;
  float random(); // 0..1

  Fish fish_[MAX_FISH];
  Reef reef_[MAX_CORALS];
  Bubble bubbles_[MAX_BUBBLES];
  Flake food_[MAX_FOOD];
  Plankton plankton_[MAX_PLANKTON];
  int planktonCount_ = 0;
  Shark shark_;
  float time_ = 0;
  float gloom_ = 0; // the water darkens while the shark is about
  uint32_t rng_ = 0x1234567;
  uint8_t sand_[W]; // y of the seabed surface per column
};
