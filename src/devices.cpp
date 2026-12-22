#include "devices.h"

#include <math.h>

#include "canvas.h"

// How long a device may stay quiet before it is forgotten. A phone that was
// only passing by (a probe or two) goes much sooner than one that lives here.
static constexpr uint32_t TTL_AP = 120000;
static constexpr uint32_t TTL_DEVICE = 90000;
static constexpr uint32_t TTL_VISITOR = 25000;
static constexpr uint16_t VISITOR_FRAMES = 4;

float Device::nearness() const { return clampf((rssi + 90) / 52, 0, 1); }

float Device::activity() const { return clampf(log2f(1 + recent) / 8, 0, 1); }

static uint32_t ttl(const Device &d) {
  if (d.isAp) return TTL_AP;
  return d.frames < VISITOR_FRAMES ? TTL_VISITOR : TTL_DEVICE;
}

Device *DeviceTable::find(uint32_t id) {
  for (int i = 0; i < world_.count; i++) {
    if (world_.devices[i].id == id) return &world_.devices[i];
  }
  return nullptr;
}

Device *DeviceTable::allocate(const Sighting &s, uint32_t now) {
  if (world_.count < MAX_DEVICES) return &world_.devices[world_.count++];
  // Full: the least interesting resident makes room, unless the newcomer is
  // even fainter.
  Device *worst = nullptr;
  float worstScore = s.rssi;
  for (Device &d : world_.devices) {
    float score = d.rssi - (now - d.lastSeen) / 1000.0f + (d.isAp ? 10 : 0);
    if (score < worstScore) {
      worstScore = score;
      worst = &d;
    }
  }
  return worst;
}

void DeviceTable::observe(const Sighting &s, uint32_t now) {
  world_.totalFrames++;
  framesThisTick_++;
  framesThisVisit_++;

  if (s.kind == FrameKind::Deauth) {
    // The transmitter of a deauth is often forged, so it only counts as an
    // event and never as a resident.
    world_.deauths++;
    return;
  }

  Device *d = find(s.id);
  if (!d) {
    d = allocate(s, now);
    if (!d) return;
    *d = Device{};
    d->id = s.id;
    d->rssi = s.rssi;
    d->randomised = s.randomised;
  }
  d->lastSeen = now;
  d->channel = s.channel;
  d->rssi += (s.rssi - d->rssi) * 0.15f;
  if (d->frames < UINT16_MAX) d->frames++;
  if (s.kind == FrameKind::Beacon) {
    // Beacons are a constant heartbeat, not traffic.
    d->isAp = true;
    if (s.nameHash) d->nameHash = s.nameHash;
  } else {
    d->recent += s.length > 400 ? 1.5f : 1.0f;
  }
}

void DeviceTable::setChannel(uint8_t channel) {
  float &load = world_.channelLoad[world_.channel];
  load += (framesThisVisit_ - load) * 0.4f;
  framesThisVisit_ = 0;
  world_.channel = channel;
}

void DeviceTable::tick(uint32_t now) {
  float dt = (now - lastTick_) / 1000.0f;
  if (dt <= 0) return;
  lastTick_ = now;

  world_.framesPerSecond +=
      (framesThisTick_ / dt - world_.framesPerSecond) * clampf(dt / 2, 0, 1);
  framesThisTick_ = 0;

  const float decay = expf(-dt / 4);
  world_.fish = world_.ghosts = world_.corals = 0;
  for (int i = 0; i < world_.count;) {
    Device &d = world_.devices[i];
    if (now - d.lastSeen > ttl(d)) {
      d = world_.devices[--world_.count];
      continue;
    }
    d.recent *= decay;
    if (d.isAp) world_.corals++;
    else if (d.randomised) world_.ghosts++;
    else world_.fish++;
    i++;
  }
}
