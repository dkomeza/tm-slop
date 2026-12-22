// The population of the tank: every transmitter heard recently, by hash.
#pragma once

#include "frame.h"

constexpr int MAX_DEVICES = 200;
constexpr int CHANNELS = 13;

struct Device {
  uint32_t id;
  uint32_t nameHash;
  uint32_t lastSeen; // ms
  float rssi;        // smoothed dBm
  float recent;      // frames heard, decaying with a time constant of ~4 s
  uint16_t frames;   // saturating
  uint8_t channel;
  bool isAp;
  bool randomised;

  // 0 = edge of reception, 1 = right next to the board.
  float nearness() const;
  // 0 = idle, 1 = streaming.
  float activity() const;
};

struct World {
  Device devices[MAX_DEVICES];
  int count = 0;
  int fish = 0, ghosts = 0, corals = 0;
  float framesPerSecond = 0;
  float channelLoad[CHANNELS + 1] = {}; // smoothed frames per visit, 1-based
  uint8_t channel = 1;
  uint32_t totalFrames = 0;
  uint32_t deauths = 0;
  bool radioOk = true;
};

class DeviceTable {
public:
  void observe(const Sighting &s, uint32_t now);
  // Decays activity, forgets quiet devices and refreshes the counters.
  // Call roughly ten times a second.
  void tick(uint32_t now);
  void setChannel(uint8_t channel);
  void setRadioOk(bool ok) { world_.radioOk = ok; }
  const World &world() const { return world_; }

private:
  Device *find(uint32_t id);
  Device *allocate(const Sighting &s, uint32_t now);

  World world_;
  uint32_t lastTick_ = 0;
  uint32_t framesThisTick_ = 0;
  uint32_t framesThisVisit_ = 0;
};
