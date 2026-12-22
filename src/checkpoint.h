// Crash-safe, wear-levelled snapshots on a raw flash partition.
//
// The partition is a ring of fixed-size slots. Each checkpoint goes to the slot
// after the newest one, so erases spread evenly over the whole partition and
// the previous checkpoints stay intact while a new one is being written. A
// slot's header is programmed last, and carries a CRC of header and payload:
// power loss at any point leaves a slot that fails its check and is ignored.
//
// Writing is chopped into small operations, one per call to pump(), because
// flash writes stall both CPU cores.
#pragma once

#include <stddef.h>
#include <stdint.h>

class FlashDevice {
public:
  virtual ~FlashDevice() {}
  virtual size_t size() = 0;
  virtual bool read(size_t at, void *out, size_t len) = 0;
  virtual bool eraseSector(size_t at) = 0; // SECTOR bytes to 0xFF
  virtual bool write(size_t at, const void *in, size_t len) = 0; // clears bits only
};

class CheckpointStore {
public:
  static const size_t SECTOR = 4096;
  static const size_t SLOT = 5 * SECTOR;
  static const size_t HEADER = 32;
  static const size_t PAYLOAD_MAX = SLOT - HEADER;
  static const size_t CHUNK = 512;

  // Scans the ring. Returns false if the device is too small to be safe.
  bool begin(FlashDevice *dev);
  int slots() const { return slotCount; }
  uint32_t sequence() const { return newestSeq; }

  // Reads the newest intact checkpoint older than `before` into out
  // (PAYLOAD_MAX bytes) and returns its length, or 0 if there is none.
  // Pass the returned `seq` back in to step to the one before it.
  size_t loadBefore(uint32_t before, uint8_t *out, uint32_t *seq);

  // `data` must stay untouched until busy() is false again.
  bool startSave(const uint8_t *data, size_t len);
  bool busy() const { return stage != Stage::Rest; }
  bool pump();       // performs one flash operation; false on a flash error

private:
  struct Header { uint32_t magic, seq, len, payloadCrc, pad[3], headerCrc; };
  enum class Stage : uint8_t { Rest, Wipe, Fill, Verify, Seal } stage = Stage::Rest;

  bool readHeader(int slot, Header &h);

  FlashDevice *dev = nullptr;
  int slotCount = 0, nextSlot = 0;
  uint32_t newestSeq = 0;
  const uint8_t *src = nullptr;
  size_t length = 0, pos = 0;
  uint32_t crc = 0, readback = 0;
};

uint32_t crc32(uint32_t crc, const void *data, size_t len); // start with 0
