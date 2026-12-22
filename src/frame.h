// Turns a raw 802.11 header into an anonymous "sighting". This is the only
// code that ever sees an address or a network name; both are hashed here and
// nothing downstream can get at the originals.
#pragma once

#include <stdint.h>

enum class FrameKind : uint8_t { Data, Management, Control, Beacon, ProbeRequest, Deauth };

struct Sighting {
  uint32_t id;       // hash of the transmitter address
  uint32_t nameHash; // hash of the network name, beacons only, 0 if hidden
  uint16_t length;
  int8_t rssi;
  uint8_t channel;
  FrameKind kind;
  bool randomised; // locally-administered address
};

uint32_t hashBytes(const uint8_t *data, int len);
uint32_t mixHash(uint32_t h);

// `available` is how many bytes of `frame` may be read. Fills everything but
// rssi and channel. Returns false for frames that carry no transmitter.
bool parseFrame(const uint8_t *frame, uint16_t available, Sighting &out);
