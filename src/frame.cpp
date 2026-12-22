#include "frame.h"

uint32_t mixHash(uint32_t h) {
  h ^= h >> 16;
  h *= 0x7feb352dU;
  h ^= h >> 15;
  h *= 0x846ca68bU;
  h ^= h >> 16;
  return h;
}

uint32_t hashBytes(const uint8_t *data, int len) {
  uint32_t h = 2166136261U; // FNV-1a, then a finaliser to spread the bits
  for (int i = 0; i < len; i++) h = (h ^ data[i]) * 16777619U;
  return mixHash(h);
}

bool parseFrame(const uint8_t *f, uint16_t available, Sighting &out) {
  if (available < 16 || (f[0] & 0x03) != 0) return false;
  const uint8_t type = (f[0] >> 2) & 0x03;
  const uint8_t subtype = f[0] >> 4;

  out.nameHash = 0;
  out.length = available;

  if (type == 0) {
    if (available < 24) return false;
    switch (subtype) {
      case 4: out.kind = FrameKind::ProbeRequest; break;
      case 8: out.kind = FrameKind::Beacon; break;
      case 12: out.kind = FrameKind::Deauth; break;
      default: out.kind = FrameKind::Management; break;
    }
  } else if (type == 1) {
    // Only these control frames name their transmitter: block ack request,
    // block ack, PS-poll and RTS.
    if (subtype < 8 || subtype > 11) return false;
    out.kind = FrameKind::Control;
  } else if (type == 2) {
    if (available < 24) return false;
    out.kind = FrameKind::Data;
  } else {
    return false;
  }

  uint8_t addr[6];
  uint8_t any = 0;
  for (int i = 0; i < 6; i++) any |= addr[i] = f[10 + i];
  if (!any) return false;
  // Control frames reuse the group bit of the transmitter address to signal
  // bandwidth. Anywhere else a group address cannot be a real transmitter.
  if (type == 1) {
    addr[0] &= ~0x01;
  } else if (addr[0] & 0x01) {
    return false;
  }

  out.randomised = addr[0] & 0x02;
  out.id = hashBytes(addr, 6);

  if (out.kind == FrameKind::Beacon) {
    // 24 header + 12 fixed fields, then the name element (tag 0) comes first.
    if (available >= 38 && f[36] == 0) {
      const uint8_t len = f[37];
      uint8_t visible = 0;
      if (len > 0 && len <= 32 && available >= 38 + len) {
        for (int i = 0; i < len; i++) visible |= f[38 + i];
        if (visible) out.nameHash = hashBytes(f + 38, len);
      }
    }
  }
  return true;
}
