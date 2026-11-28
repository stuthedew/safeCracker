// Power cut after every byte the ring writes. Each test runs a workload,
// cuts the power at byte k, restarts, and checks that recovery
//   - keeps every record whose append had returned Ok (never loses one),
//   - returns no record that was cut short (never a torn record), and
//   - finds the saved mark that was last stored,
// for every k from the first byte to the last.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "fram_sim.h"
#include "safecracker/devices/fram.h"
#include "safecracker/devices/sample_ring.h"

using safecracker::kRingBase;
using safecracker::kSlotBytes;
using safecracker::Record;
using safecracker::RecordKind;
using safecracker::RecoveryReport;
using safecracker::RingStore;
using safecracker::Sample;
using safecracker::SampleRing;
using safecracker::Status;

namespace {

struct Op {
  enum Kind { Append, Line, Mark } kind;
  Sample sample;
  std::string text;
};

struct Ref {
  uint32_t number;
  uint32_t slots;
  bool isSample;
  Sample sample;
  std::string text;
};

// What the writer knows was committed when the power went.
struct Model {
  std::vector<Ref> records;
  uint32_t mark = 0;
  uint32_t head = 1;
  uint32_t nextSeq = 0;
  const Op* inFlight = nullptr;  // the op the power cut stopped
};

Sample sampleFor(uint32_t seq) {
  return Sample{seq,
                int64_t{5000000} + int64_t{12500} * seq,
                static_cast<int32_t>(seq * 7),
                -static_cast<int32_t>(seq * 3),
                static_cast<int32_t>(seq * 977) - 3000000,
                static_cast<uint16_t>(seq & 0x1F)};
}

// Samples with a line now and then (short, two-slot and long), and the
// saved mark moved on whenever more than half the ring is unsaved. With a
// 40-slot ring this runs about three laps.
std::vector<Op> workload(int count) {
  std::vector<Op> ops;
  uint32_t seq = 0;
  for (int i = 0; i < count; ++i) {
    if (i % 11 == 3) {
      ops.push_back({Op::Line, {}, "{\"t\":\"evt\",\"code\":\"state\"}"});
    } else if (i % 17 == 8) {
      ops.push_back(
          {Op::Line, {}, std::string(120, static_cast<char>('a' + i % 26))});
    } else if (i % 13 == 6) {
      ops.push_back({Op::Mark, {}, {}});
    } else {
      ops.push_back({Op::Append, sampleFor(seq++), {}});
    }
  }
  return ops;
}

// Runs the ops until one fails. Returns false if a failure was not the
// power cut.
bool run(SampleRing& ring, const std::vector<Op>& ops, Model& m,
         const fram_sim::Cutter& cut) {
  for (const Op& op : ops) {
    Status st = Status::Ok;
    const uint32_t head = ring.headNumber();
    if (op.kind == Op::Append) {
      st = ring.append(op.sample);
    } else if (op.kind == Op::Line) {
      st = ring.appendLine(0, 42, op.text.data(), op.text.size());
    } else if (ring.unsavedCount() > ring.capacity() / 2) {
      st = ring.markSavedThrough(head - 3);
      if (st == Status::Ok) {
        m.mark = head - 3;
      }
    }
    if (st != Status::Ok) {
      m.inFlight = &op;
      return !cut.powered();
    }
    if (op.kind != Op::Mark) {
      const uint32_t slots = ring.headNumber() - head;
      m.records.push_back(
          {head, slots, op.kind == Op::Append, op.sample, op.text});
      m.head = head + slots;
      if (op.kind == Op::Append) {
        m.nextSeq = op.sample.seq + 1;
      }
    }
  }
  return true;
}

bool sameSample(const Sample& a, const Sample& b) {
  return a.seq == b.seq && a.tUs == b.tUs && a.steps == b.steps &&
         a.angleMdeg == b.angleMdeg && a.raw == b.raw && a.flags == b.flags;
}

// The record cut short is found only when every one of its bytes is right:
// with a random byte at the cut, that byte can by chance be the right one
// (1 time in 256 when it is the last byte of the record).
void acceptWholeInFlight(const SampleRing& ring, Model& m) {
  if (m.inFlight == nullptr || m.inFlight->kind == Op::Mark ||
      ring.headNumber() <= m.head) {
    return;
  }
  Record r{};
  if (ring.readRecord(m.head, r) != Status::Ok) {
    return;
  }
  const Op& op = *m.inFlight;
  const bool whole =
      op.kind == Op::Append
          ? r.kind == RecordKind::Sample && sameSample(r.sample, op.sample)
          : r.kind == RecordKind::LineStart &&
                std::string(r.line.text, r.line.len) == op.text;
  if (whole) {
    m.records.push_back(
        {m.head, r.slots, op.kind == Op::Append, op.sample, op.text});
    m.head += r.slots;
    if (op.kind == Op::Append) {
      m.nextSeq = op.sample.seq + 1;
    }
  }
}

// Every record the ring holds is one the writer committed, unchanged, and
// every committed record that was still in the ring is there.
void expectMatches(const SampleRing& ring, const Model& m, int64_t k) {
  ASSERT_EQ(ring.headNumber(), m.head) << "cut at byte " << k;
  ASSERT_EQ(ring.savedThrough(), m.mark) << "cut at byte " << k;
  ASSERT_EQ(ring.nextSeq(), m.nextSeq) << "cut at byte " << k;
  for (const Ref& ref : m.records) {
    if (ref.number < ring.oldestNumber()) {
      ASSERT_LT(ref.number, m.mark + 1) << "an unsaved record is gone, k=" << k;
      continue;
    }
    Record r{};
    ASSERT_EQ(ring.readRecord(ref.number, r), Status::Ok)
        << "record " << ref.number << " lost, k=" << k;
    ASSERT_EQ(r.slots, ref.slots);
    if (ref.isSample) {
      ASSERT_EQ(r.kind, RecordKind::Sample);
      ASSERT_TRUE(sameSample(r.sample, ref.sample)) << "k=" << k;
      Sample s{};
      ASSERT_EQ(ring.read(ref.sample.seq, s), Status::Ok);
    } else {
      ASSERT_EQ(r.kind, RecordKind::LineStart);
      ASSERT_EQ(std::string(r.line.text, r.line.len), ref.text) << "k=" << k;
    }
  }
}

// After recovery the ring takes new records and keeps them over a restart.
void expectGoesOn(SampleRing& ring, Model& m, int64_t k) {
  const Sample next = sampleFor(m.nextSeq + 5);
  ASSERT_EQ(ring.markSavedThrough(ring.headNumber() - 1), Status::Ok);
  m.mark = ring.headNumber() - 1;
  ASSERT_EQ(ring.append(next), Status::Ok) << "k=" << k;
  ASSERT_EQ(ring.appendLine(1, 7, "x", 1), Status::Ok);
  m.records.push_back({m.head, 1, true, next, {}});
  m.records.push_back({m.head + 1, 1, false, {}, "x"});
  m.head += 2;
  m.nextSeq = next.seq + 1;
  RecoveryReport r{};
  ASSERT_EQ(ring.open(r), Status::Ok);
  ASSERT_FALSE(r.tornRecord) << "k=" << k;
  expectMatches(ring, m, k);
}

// Cuts at every byte of the workload on `store`, from the state in
// `start`. Returns the number of cuts made.
template <typename Store>
int64_t cutEverywhere(Store& store, const std::vector<uint8_t>& start,
                      const std::vector<Op>& ops, bool garble,
                      RingStore& ringStore, void (*powerOn)(Store&)) {
  fram_sim::NoLock lock;
  int64_t k = 0;
  for (; k < 1000000; ++k) {
    store.memory() = start;
    store.cut.disarm();
    powerOn(store);
    SampleRing ring(ringStore, lock, "test", true);
    RecoveryReport r{};
    EXPECT_EQ(ring.open(r), Status::Ok);
    EXPECT_FALSE(r.formatted);
    store.cut.arm(k, garble, static_cast<uint32_t>(k));
    Model m;
    m.mark = ring.savedThrough();
    m.head = ring.headNumber();
    if (!run(ring, ops, m, store.cut)) {
      ADD_FAILURE() << "an op failed without a power cut, k=" << k;
      return k;
    }
    if (store.cut.powered()) {
      break;  // k is past the last byte: every cut has been made
    }
    store.cut.disarm();
    powerOn(store);
    EXPECT_EQ(ring.open(r), Status::Ok) << "k=" << k;
    if (garble) {
      acceptWholeInFlight(ring, m);
    }
    expectMatches(ring, m, k);
    expectGoesOn(ring, m, k);
    if (::testing::Test::HasFailure()) {
      return k;
    }
  }
  return k;
}

constexpr uint32_t kSlots = 40;

std::vector<uint8_t> formatted(fram_sim::CutStore& store) {
  fram_sim::NoLock lock;
  SampleRing ring(store, lock, "test", true);
  RecoveryReport r{};
  EXPECT_EQ(ring.open(r), Status::Ok);
  return store.memory();
}

void powerOnStore(fram_sim::CutStore& s) { s.cut.powerOn(); }
void powerOnChip(fram_sim::SimFram& s) { s.powerOn(); }

}  // namespace

TEST(SampleRingPower, CutAfterEveryByte) {
  fram_sim::CutStore store(kRingBase + kSlots * kSlotBytes);
  const std::vector<uint8_t> start = formatted(store);
  const int64_t cuts =
      cutEverywhere(store, start, workload(150), false, store, powerOnStore);
  EXPECT_GT(cuts, 3 * int64_t{kSlots} * kSlotBytes);  // three laps' worth
}

// A power-off sequence outside the datasheet's (chip select not held high
// as the supply falls, p. 17) may leave the byte being written at any value.
TEST(SampleRingPower, CutWithARandomByteAtTheCut) {
  fram_sim::CutStore store(kRingBase + kSlots * kSlotBytes);
  const std::vector<uint8_t> start = formatted(store);
  cutEverywhere(store, start, workload(150), true, store, powerOnStore);
}

// The same on the FRAM chip, through the driver: a short workload on the
// 1 Mbit part (the smallest the driver takes), cut after every byte that
// reaches the memory array.
TEST(SampleRingPower, CutOnTheFramChip) {
  fram_sim::SimFram sim(0x27, 0x03);  // MB85RS1MT
  safecracker::FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  {
    fram_sim::NoLock lock;
    SampleRing ring(chip, lock, "fram", true);
    RecoveryReport r{};
    ASSERT_EQ(ring.open(r), Status::Ok);
  }
  const std::vector<uint8_t> start = sim.memory();
  const int64_t cuts =
      cutEverywhere(sim, start, workload(14), false, chip, powerOnChip);
  EXPECT_GT(cuts, 300);
  EXPECT_EQ(sim.writesWithoutWel, 0);
}

// A cut while recovery clears an incomplete line, then a second recovery.
TEST(SampleRingPower, CutDuringRecovery) {
  fram_sim::CutStore store(kRingBase + kSlots * kSlotBytes);
  const std::vector<uint8_t> start = formatted(store);
  fram_sim::NoLock lock;
  const std::string text(200, 'L');  // nine slots
  for (int64_t first = 1; first < 9 * int64_t{kSlotBytes}; first += 13) {
    for (int64_t second = 0; second < 9 * int64_t{kSlotBytes}; ++second) {
      store.memory() = start;
      store.cut.disarm();
      store.cut.powerOn();
      SampleRing ring(store, lock, "test", true);
      RecoveryReport r{};
      ASSERT_EQ(ring.open(r), Status::Ok);
      ASSERT_EQ(ring.append(sampleFor(1)), Status::Ok);
      store.cut.arm(first);
      ASSERT_NE(ring.appendLine(0, 1, text.data(), text.size()), Status::Ok);
      store.cut.powerOn();
      store.cut.arm(second);
      const Status st = ring.open(r);
      store.cut.disarm();
      store.cut.powerOn();
      if (st == Status::Ok) {
        break;  // recovery finished before the second cut
      }
      ASSERT_EQ(ring.open(r), Status::Ok);
      EXPECT_EQ(ring.headNumber(), 2u) << first << " " << second;
      Record rec{};
      ASSERT_EQ(ring.readRecord(1, rec), Status::Ok);
      EXPECT_EQ(rec.sample.seq, 1u);
      EXPECT_EQ(ring.nextSeq(), 2u);
    }
  }
}

// A cut while the store is formatted: the next start formats it again.
TEST(SampleRingPower, CutDuringFormat) {
  fram_sim::NoLock lock;
  const uint32_t size = kRingBase + kSlots * kSlotBytes;
  for (int64_t k = 0; k < int64_t{size} + 64; k += 7) {
    fram_sim::CutStore store(size);
    SampleRing ring(store, lock, "test", true);
    RecoveryReport r{};
    store.cut.arm(k);
    const Status st = ring.open(r);
    store.cut.disarm();
    store.cut.powerOn();
    if (st == Status::Ok) {
      break;
    }
    ASSERT_EQ(ring.open(r), Status::Ok) << k;
    EXPECT_TRUE(r.formatted) << k;
    EXPECT_EQ(ring.headNumber(), 1u);
    EXPECT_EQ(ring.unsavedCount(), 0u);
  }
}
