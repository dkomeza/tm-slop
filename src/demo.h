// An invented population for trying the visuals without a radio: used by
// tools/sim and by the AQUARIUM_DEMO build flag.
#pragma once

#include "devices.h"

class DemoRoom {
public:
  DemoRoom(int devices, int networks) : devices_(devices), networks_(networks) {}
  void step(DeviceTable &table, uint32_t now);

private:
  float random();

  int devices_, networks_;
  uint32_t rng_ = 0xACE1;
  uint32_t last_ = 0, lastHop_ = 0;
};
