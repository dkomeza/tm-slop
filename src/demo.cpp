#include "demo.h"

#include <math.h>

float DemoRoom::random() {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return (rng_ & 0xffffff) / 16777216.0f;
}

void DemoRoom::step(DeviceTable &table, uint32_t now) {
  float dt = (now - last_) / 1000.0f;
  if (dt > 0.2f) dt = 0.2f;
  last_ = now;
  if (now - lastHop_ > 200) {
    lastHop_ = now;
    table.setChannel(table.world().channel % CHANNELS + 1);
  }
  for (int i = 0; i < devices_ + networks_; i++) {
    const bool ap = i >= devices_;
    uint32_t h = mixHash(i * 7919 + 17);
    Sighting s{};
    s.id = h;
    s.channel = table.world().channel;
    // Few devices are close and few are busy, as in a real room.
    float u = (h & 1023) / 1023.0f, v = ((h >> 10) & 1023) / 1023.0f;
    s.rssi = (int8_t)(-88 + 50 * u * u + 6 * (random() - 0.5f) + 5 * sinf(now / 9000.0f + i));
    float rate = ap ? 2.5f : 0.3f + 40 * v * v * v * v;
    if (random() < rate * dt || (rate > 20 && random() < 0.5f)) {
      s.randomised = !ap && (h >> 20) % 3 == 0;
      s.length = 200 + (h >> 21);
      s.kind = ap && random() < 0.7f ? FrameKind::Beacon : FrameKind::Data;
      s.nameHash = ap ? mixHash(i / 2) : 0;
      if (ap && table.world().totalFrames < 200) s.kind = FrameKind::Beacon;
      table.observe(s, now);
    }
  }
}
