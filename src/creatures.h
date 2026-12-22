// Procedural sprites. Creatures are mathematical shapes sampled several times
// per pixel rather than bitmaps, so they can be any size, turn, and move by
// fractions of a pixel without jitter.
#pragma once

#include "canvas.h"

// Everything about a fish's looks that follows from its device's hash.
struct Genome {
  uint8_t species;
  uint8_t pattern;
  Rgb body, accent, fin;
  bool ghost;

  static Genome fish(uint32_t id, bool ghost);
};

struct FishPose {
  float x, y;     // centre, px
  float length;   // nose to tail tip, px
  float facing;   // +1 right, -1 left, between while turning
  float phase;    // swimming cycle, radians
  float alpha;    // 0..1
  Rgb haze;       // water colour that distance fades towards
  float hazeAmount;
};

void drawFish(Canvas &c, const Genome &g, const FishPose &p);
void drawShark(Canvas &c, float x, float y, float length, int heading, float phase);

struct Coral {
  uint32_t seed;  // shape and position variation
  Rgb colour;
  float x;        // centre of the base
  float base;     // y of the seabed
  float height;   // px
  float glow;     // 0..1, traffic
};

void drawCoral(Canvas &c, const Coral &coral, float time);
Rgb coralColour(uint32_t nameHash);
