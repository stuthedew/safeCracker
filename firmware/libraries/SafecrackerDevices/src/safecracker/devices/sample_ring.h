// The sample ring: a write-ahead log of samples and text lines that keeps
// every complete record through a power loss at any moment. It is the
// robot's SampleLog when it lives on the FRAM chip (FramLog in fram.h), and
// it works the same over memory. The layout and the reasons for it are in
// docs/firmware/sample-log.md; the design is docs/firmware-architecture.md,
// "Data logging".
//
// Layout of the store, in 32-byte slots:
//   bytes 0-31   layout header (magic, version, slot size, slot count, store
//                size, ring id, CRC)
//   bytes 32-63  the saved mark, two 16-byte copies
//   bytes 64-    the ring: slot i holds record number n where i = (n-1) % N
// Every slot ends with a CRC-32 of its first 28 bytes. A record is one slot
// (a sample) or 1 to 12 slots (a line). Record numbers count up from 1 and
// never repeat, so the newest record is the valid slot with the highest
// number, and a slot left from an earlier lap is told apart by its number.
//
// Threads: open() runs before any task starts. append() and appendLine()
// run under the write lock given to the constructor. markSaved(),
// markSavedThrough(), readRecord() and readRecords() belong to one task (the
// Storage task).
// A slot is overwritten only after it is saved, so a reader of unsaved
// records never meets a slot that is being written.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/hal.h"

namespace safecracker {

// Where the ring's bytes live: the FRAM chip on the robot, memory in tests.
class RingStore {
 public:
  virtual ~RingStore() = default;
  virtual uint32_t sizeBytes() const = 0;
  virtual Status read(uint32_t addr, uint8_t* out, size_t len) = 0;
  virtual Status write(uint32_t addr, const uint8_t* data, size_t len) = 0;
};

// The ring over plain memory: the PSRAM fallback, and the host tests.
class MemoryStore : public RingStore {
 public:
  // `buffer` is allocated once, at initialization (Power of Ten, rule 3).
  MemoryStore(uint8_t* buffer, uint32_t size) : buf_(buffer), size_(size) {}
  uint32_t sizeBytes() const override { return size_; }
  Status read(uint32_t addr, uint8_t* out, size_t len) override;
  Status write(uint32_t addr, const uint8_t* data, size_t len) override;

 private:
  uint8_t* buf_;
  uint32_t size_;
};

// CRC-32/ISO-HDLC, the CRC of zlib, Ethernet and littlefs: polynomial
// 0x04C11DB7 reflected, initial value and final XOR 0xFFFFFFFF. The CRC of
// "123456789" is 0xCBF43926.
uint32_t ringCrc32(const uint8_t* data, size_t len);

// RecordKind, Line, Record, kMaxLineBytes and kLineSent are in hal.h.

constexpr uint32_t kSlotBytes = 32;
constexpr uint32_t kRingBase = 64;      // layout header and saved mark
constexpr size_t kLineFirstBytes = 14;  // text in the first slot of a line
constexpr size_t kLineMoreBytes = 23;   // text in each following slot
constexpr uint32_t kMaxLineSlots = 12;  // 14 + 11 x 23 >= 256
// The ring needs room for the longest line at least twice over.
constexpr uint32_t kMinSlots = 2 * kMaxLineSlots;

// What open() found and did. Every flag is information for the boot record;
// none of them stops the ring from working.
struct RecoveryReport {
  bool formatted;         // no valid layout header: the ring was emptied
  bool otherLayout;       // a valid header of another version or size:
                          // open() refused and left the store as it was
  bool markLost;          // neither copy of the saved mark was valid
  bool tornRecord;        // an incomplete record at the head was cleared
  bool markAhead;         // the mark named records that are not there
  uint32_t clearedSlots;  // slots cleared after the newest complete record
  uint32_t records;       // slots held, oldest to newest
  uint32_t unsaved;       // slots not yet saved
};

class SampleRing : public SampleLog {
 public:
  // `writeLock` guards append() and appendLine(), which the Load cell task
  // and the task that sends events both call.
  // `newId` gives the ring id when a format finds no earlier header (a new
  // or blank chip): esp_random() on the robot. Without it the id comes from
  // the bytes the store held.
  SampleRing(RingStore& store, Lockable& writeLock, const char* name,
             bool survivesPowerLoss, uint32_t (*newId)() = nullptr);

  // Checks the layout (formats the store if it has none), reads the saved
  // mark and finds the newest complete record. Clears an incomplete record
  // at the head, so that it is never returned and its slots are reused.
  // Status::Refused, with report.otherLayout set, when the store holds a
  // valid header of another format version or geometry. Its records may be
  // unsaved, so the ring is not wiped; erase() does that on request.
  Status open(RecoveryReport& report);
  // Empties the store and writes this version's layout. Call open() after.
  Status erase();
  bool isOpen() const { return open_; }
  // Changes at every format and erase, when record numbers start again at 1.
  // The Run storage checkpoint keeps it with the last record number copied:
  // another id means a new ring, not records already copied. It is the
  // previous id plus one when the old header can be read, so it does not
  // repeat on one chip (SQLite's WAL salt-1 likewise counts up at each
  // reset), and newId() otherwise.
  uint32_t ringId() const override { return ringId_; }

  // SampleLog. capacity() and unsavedCount() count slots: a sample takes
  // one, a line takes up to 12.
  const char* name() const override { return name_; }
  bool survivesPowerLoss() const override { return survives_; }
  uint32_t capacity() const override { return slots_; }
  uint32_t unsavedCount() const override;
  // Status::Full: the slot it needs holds an unsaved record (stop when full).
  // Status::Invalid: the sequence number is not above the newest one, or a
  // value does not fit its field (time 48 bits, load cell 24 bits).
  Status append(const Sample& s) override;
  Status read(uint32_t seq, Sample& out) const override;
  // Marks every record up to and including the sample `lastSavedSeq` (or the
  // newest sample below it) as saved. Never moves the mark back.
  Status markSaved(uint32_t lastSavedSeq) override;

  Status appendLine(uint8_t source, int64_t tUs, const char* text,
                    size_t len) override;
  uint32_t nextSeq() const override;
  uint32_t oldestNumber() const override { return oldest_.load(); }
  uint32_t headNumber() const override { return head_.load(); }
  uint32_t savedThrough() const override { return saved_.load(); }
  Status readRecord(uint32_t number, Record& out) const override;
  // Reads up to `max` records from `first`, with one SPI transfer for up to
  // 16 slots instead of one per slot. `count` is the number of records
  // filled; step on by their slots. It stops at the head, and before a
  // record that readRecord() does not return Ok for. When that record is
  // the first, out[0] and the status are readRecord()'s. Not for use while
  // open() or erase() runs (they share the bulk buffer).
  Status readRecords(uint32_t first, Record* out, size_t max,
                     size_t& count) override;
  // Stores the mark before the mark in memory moves.
  Status markSavedThrough(uint32_t lastSlot) override;
  // Result of the last write of the saved mark.
  Status lastMarkStatus() const { return markStatus_; }

 private:
  struct Slot {
    uint8_t b[kSlotBytes];
  };

  uint32_t slotAddr(uint32_t number) const;
  Status writeChecked(uint32_t addr, const uint8_t* data, size_t len);
  Status writeSlot(uint32_t number, const Slot& s);
  bool readSlot(uint32_t number, Slot& s) const;
  Status reserve(uint32_t slots) const;

  Status checkLayout(RecoveryReport& report);
  Status format();
  Status clearSlots(uint32_t from, uint32_t to);
  void loadMark(RecoveryReport& report);
  Status storeMark(uint32_t through);
  Status scanNewest(uint32_t& newest, bool& found);
  uint32_t completeEnd(uint32_t top) const;
  bool lineComplete(uint32_t start, const Slot& first) const;
  uint32_t walkOldest(uint32_t end) const;
  void findNewestSample(uint32_t end);
  Status finishOpen(uint32_t end, RecoveryReport& report);

  bool sampleFrom(uint32_t from, uint32_t to, Sample& out, uint32_t& at) const;
  bool findSample(uint32_t seq, Sample& out, uint32_t& at) const;
  Status readLine(uint32_t number, const Slot& first, Record& out) const;

  RingStore& store_;
  Lockable& lock_;
  const char* name_;
  bool survives_;
  uint32_t (*newId_)();
  uint32_t ringId_ = 0;
  bool open_ = false;
  uint32_t slots_ = 0;
  std::atomic<uint32_t> head_{1};    // next record number
  std::atomic<uint32_t> oldest_{1};  // oldest record number still held
  std::atomic<uint32_t> saved_{0};   // last record number saved
  std::atomic<uint32_t> nextSeq_{0};
  uint32_t markGen_ = 0;
  uint8_t markCopy_ = 0;  // copy holding the newest mark
  Status markStatus_ = Status::Ok;
  uint8_t scan_[16 * kSlotBytes] = {};  // bulk buffer: open(), readRecords()
};

}  // namespace safecracker
