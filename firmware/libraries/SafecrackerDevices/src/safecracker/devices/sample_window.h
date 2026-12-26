// The fault window: the newest samples that were not stored, in an area of
// their own beside the sample ring (FaultWindow in hal.h; design, "The
// fault window as built").
//
// Layout of the area:
//   bytes 0-15   layout header (magic, version, record size, records, CRC)
//   bytes 16-47  the state, two 16-byte copies (generation, frozen, the
//                newest sample released, the high half of the time, CRC);
//                the copy with the higher generation and a good CRC counts
//   bytes 48-    the records, 21 bytes each, written in turn and over the
//                oldest when full
// A record is a sample with the step count, the low 32 bits of the time,
// the load cell's 24 bits and the flags, and a CRC-8 over its first 20
// bytes. A power cut during a write leaves at most the record being written
// incomplete, and its CRC then fails. The newest record is the valid one
// with the highest sequence number; records at or below the released
// number are void, so release() writes no record.
//
// The step count is kept whole in every record. Only samples taken with the
// motor at a stand come here (Machine::samplesInUse), but the window can
// span two waits with a move between them.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/devices/sample_ring.h"
#include "safecracker/hal.h"

namespace safecracker {

// A part of a store: the FRAM chip holds the ring and the window side by
// side. A store underneath that ends inside the part shortens it, and one
// that ends before it leaves it empty (sizeBytes() 0), so that what uses it
// does not open: the small ring in internal RAM then takes its whole block
// and has no window beside it.
class RegionStore : public RingStore {
 public:
  RegionStore(RingStore& under, uint32_t base, uint32_t size)
      : under_(under), base_(base), size_(size) {}
  uint32_t sizeBytes() const override;
  Status read(uint32_t addr, uint8_t* out, size_t len) override;
  Status write(uint32_t addr, const uint8_t* data, size_t len) override;

 private:
  RingStore& under_;
  uint32_t base_;
  uint32_t size_;
};

constexpr uint32_t kWindowRecordBytes = 21;
constexpr uint32_t kWindowHeadBytes = 48;  // layout header and state copies
// The window holds 60 s at 80 samples a second: the design's black box,
// "the newest 60 s of samples" (design, "Data logging").
constexpr uint32_t kWindowSamples = 4800;
constexpr uint32_t windowBytes(uint32_t samples) {
  return kWindowHeadBytes + samples * kWindowRecordBytes;
}
// How the robot's 256 KB FRAM chip (and the ring in PSRAM that stands in
// for it) is shared: the ring first, then the window. The ring keeps
// 5,038 slots, 63 s of samples at 80 a second.
constexpr uint32_t kFramBytes = 256 * 1024;
constexpr uint32_t kFramWindowBytes = windowBytes(kWindowSamples);
constexpr uint32_t kFramRingBytes = kFramBytes - kFramWindowBytes;
static_assert((kFramRingBytes - kRingBase) / kSlotBytes == 5038,
              "the ring length the design states");

class SampleWindow : public FaultWindow {
 public:
  // `lock` guards the window's state against add() and freeze() from two
  // tasks.
  SampleWindow(RingStore& store, Lockable& lock, bool survivesPowerLoss);

  // Checks the layout (writes it when the area has none or another one: the
  // window holds no record that must be kept), reads the state and finds
  // the newest record. Status::IoError when the store cannot be read.
  Status open();
  bool isOpen() const { return phase_ != Phase::Closed; }

  bool survivesPowerLoss() const override { return survives_; }
  uint32_t capacity() const override { return cap_; }
  Status add(const Sample& s) override;
  Status freeze() override;
  bool frozen() const override { return phase_ == Phase::Frozen; }
  uint32_t count() const override { return count_; }
  Status read(uint32_t index, Sample& out) const override;
  uint32_t nextSeq() const override { return hasSeq_ ? newestSeq_ + 1 : 0; }
  Status release() override;

 private:
  enum class Phase : uint8_t {
    Closed,  // open() has not succeeded: nothing is kept or changed
    Open,    // takes samples
    Frozen   // holds them until release()
  };
  // The state as the store keeps it.
  struct State {
    uint32_t gen;
    bool frozen;
    bool hasReleased;
    uint32_t released;  // newest sample released
    uint32_t timeHigh;  // high half of the newest record's time
  };

  Status format();
  Status writeState(const State& s);
  bool readState(uint8_t copy, State& out) const;
  Status scan();
  uint32_t recordAddr(uint32_t index) const {
    return kWindowHeadBytes + index * kWindowRecordBytes;
  }
  bool decode(const uint8_t* b, Sample& out) const;

  RingStore& store_;
  Lockable& lock_;
  bool survives_;
  Phase phase_ = Phase::Closed;
  uint32_t cap_ = 0;
  State state_{};
  uint32_t head_ = 0;   // index the next record goes to
  uint32_t count_ = 0;  // records held, up to cap_
  bool hasSeq_ = false;
  uint32_t newestSeq_ = 0;
  uint32_t newestLow_ = 0;  // low half of the newest record's time
};

}  // namespace safecracker
