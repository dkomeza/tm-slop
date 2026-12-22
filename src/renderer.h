// Turns the universe into a 64x32 RGB frame. Portable, like the simulation.
#pragma once

#include "universe.h"

enum View : uint8_t { VIEW_WORLD, VIEW_CHRONICLE, VIEW_HOUR, VIEW_AGES, VIEW_SPECIES, VIEW_COUNT };

// What the big bang button is doing, for the on-screen confirmation.
struct BangPrompt {
  float hold;     // 0..1 progress of the long press
  bool confirm;   // waiting for the encoder push
  float timeLeft; // 0..1 while waiting
};

class Renderer {
public:
  void begin();

  // Copy what a frame needs, so the next step can run while drawing.
  void capture(const Universe &u);
  void draw(const BangPrompt &prompt);

  void setView(View v);
  View view() const { return current; }
  void say(const char *line1, const char *line2, int frames);
  void bang(); // the flash of a new universe
  void setWarning(bool on) { warning = on; } // no storage: small red corner pixel

  uint8_t frame[WORLD_H][WORLD_W][3]; // perceptual 8-bit, like an image file
  float lightLoad; // mean linear LED drive of the frame, 0..1

private:
  struct Dot { float x, y; uint8_t type, level, hurt; } dots[MAX_CELLS];
  int dotCount;
  float typeColor[MAX_TYPES][3];
  uint8_t fieldLight[2][WORLD_AREA], fieldDetritus[WORLD_AREA]; // light x100, detritus x80
  float lightGlow[256];
  float mood[2][3], blightTint[3];
  float mx, my, mColor[3];
  bool meteorOn;
  uint8_t eventSeen;
  bool primed; // eventSeen is valid

  struct Ripple { float x, y, r, speed, life, fade; float c[3]; } ripples[12];
  void ripple(float x, float y, float speed, float strength, float fade, uint8_t hue, float white);

  float glow[WORLD_AREA][3]; // persistent light, the trails
  float out[WORLD_AREA][3];

  View current;
  uint32_t frames, viewSince;
  int focus; // species slot in the spotlight view, -1 none
  bool warning;
  float aurora; // 1..0 while an era turns
  uint8_t auroraHue;

  char msg[2][24];
  int msgFrames, msgTotal;

  // Values shown by the text views
  char line[5][24];
  uint8_t chart[CHART_COLS][CHART_ROWS];
  int chartCols;
  uint8_t focusHue, focusDiet[DIETS];

  uint8_t encode[1025];

  void splat(float x, float y, const float c[3], float k);
  void world(float dim);
  void drawRipples();
  void drawChart();
  void text(int x, int y, const char *s, float r, float g, float b, float k = 1);
  void centered(int y, const char *s, float r, float g, float b, float k = 1);
  void shade(int y0, int y1, float k);
  void finish();
};

void hueColor(uint8_t hue, float c[3]);
