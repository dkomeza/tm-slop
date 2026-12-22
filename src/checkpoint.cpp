#include "checkpoint.h"

#include <string.h>

static const uint32_t MAGIC = 0x31565550; // "PUV1"

uint32_t crc32(uint32_t crc, const void *data, size_t len) {
  static const uint32_t T[16] = {
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
  const uint8_t *p = (const uint8_t *)data;
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    crc = (crc >> 4) ^ T[crc & 15];
    crc = (crc >> 4) ^ T[crc & 15];
  }
  return ~crc;
}

bool CheckpointStore::readHeader(int slot, Header &h) {
  if (!dev->read((size_t)slot * SLOT, &h, sizeof h)) return false;
  return h.magic == MAGIC && h.len > 0 && h.len <= PAYLOAD_MAX && h.headerCrc == crc32(0, &h, sizeof h - 4);
}

bool CheckpointStore::begin(FlashDevice *d) {
  static_assert(sizeof(Header) == HEADER, "header size");
  dev = d;
  stage = Stage::Rest;
  newestSeq = 0;
  nextSlot = 0;
  slotCount = d ? (int)(d->size() / SLOT) : 0;
  if (slotCount < 3) { slotCount = 0; return false; }
  Header h;
  for (int s = 0; s < slotCount; s++)
    if (readHeader(s, h) && h.seq > newestSeq) { newestSeq = h.seq; nextSlot = (s + 1) % slotCount; }
  return true;
}

size_t CheckpointStore::loadBefore(uint32_t before, uint8_t *out, uint32_t *seq) {
  while (slotCount) {
    Header h, best;
    int at = -1;
    for (int s = 0; s < slotCount; s++)
      if (readHeader(s, h) && h.seq < before && (at < 0 || h.seq > best.seq)) { best = h; at = s; }
    if (at < 0) return 0;
    if (dev->read((size_t)at * SLOT + HEADER, out, best.len) && crc32(0, out, best.len) == best.payloadCrc) {
      *seq = best.seq;
      return best.len;
    }
    before = best.seq; // damaged payload: fall back to the one before
  }
  return 0;
}

bool CheckpointStore::startSave(const uint8_t *data, size_t len) {
  if (!slotCount || busy() || !len || len > PAYLOAD_MAX) return false;
  src = data;
  length = len;
  pos = 0;
  crc = crc32(0, data, len);
  readback = 0;
  stage = Stage::Wipe;
  return true;
}

bool CheckpointStore::pump() {
  const size_t base = (size_t)nextSlot * SLOT;
  bool ok = true;
  switch (stage) {
    case Stage::Rest: return true;
    case Stage::Wipe:
      ok = dev->eraseSector(base + pos);
      pos += SECTOR;
      if (pos >= SLOT) { pos = 0; stage = Stage::Fill; }
      break;
    case Stage::Fill: {
      size_t n = length - pos < CHUNK ? length - pos : CHUNK;
      // Flash wants word-aligned sizes; pad the tail with erased bytes.
      uint8_t buf[CHUNK];
      memset(buf, 0xFF, sizeof buf);
      memcpy(buf, src + pos, n);
      size_t padded = (n + 3) & ~(size_t)3;
      ok = dev->write(base + HEADER + pos, buf, padded);
      pos += n;
      if (pos >= length) { pos = 0; stage = Stage::Verify; }
      break;
    }
    case Stage::Verify: {
      uint8_t buf[CHUNK];
      size_t n = length - pos < CHUNK ? length - pos : CHUNK;
      ok = dev->read(base + HEADER + pos, buf, n);
      readback = crc32(readback, buf, n);
      pos += n;
      if (pos >= length) { stage = Stage::Seal; if (readback != crc) ok = false; }
      break;
    }
    case Stage::Seal: {
      Header h;
      memset(&h, 0xFF, sizeof h);
      h.magic = MAGIC; h.seq = newestSeq + 1; h.len = length; h.payloadCrc = crc;
      h.headerCrc = crc32(0, &h, sizeof h - 4);
      ok = dev->write(base, &h, sizeof h);
      stage = Stage::Rest;
      if (ok) newestSeq = h.seq;
      nextSlot = (nextSlot + 1) % slotCount;
      return ok;
    }
  }
  if (!ok) { // bad sector: give up on this slot and move along
    stage = Stage::Rest;
    nextSlot = (nextSlot + 1) % slotCount;
  }
  return ok;
}
