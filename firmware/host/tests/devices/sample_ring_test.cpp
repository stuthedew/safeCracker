// The sample ring's format, append, read, saved mark and recovery after a
// clean restart. Power cuts are in sample_ring_power_test.cpp.
#include "safecracker/devices/sample_ring.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

#include "fram_sim.h"
#include "safecracker/devices/fram.h"

using safecracker::kMaxLineBytes;
using safecracker::kRingBase;
using safecracker::kSlotBytes;
using safecracker::Record;
using safecracker::RecordKind;
using safecracker::RecoveryReport;
using safecracker::Sample;
using safecracker::SampleRing;
using safecracker::Status;

namespace {

constexpr uint32_t kSlots = 40;

Sample sample(uint32_t seq) {
  return Sample{seq,
                int64_t{1000000} + int64_t{12500} * seq,
                static_cast<int32_t>(seq) * 3 - 50,
                -static_cast<int32_t>(seq) * 45,
                static_cast<int32_t>(seq) * 1000 - 400000,
                static_cast<uint16_t>(seq % 32)};
}

bool same(const Sample& a, const Sample& b) {
  return a.seq == b.seq && a.tUs == b.tUs && a.steps == b.steps &&
         a.angleMdeg == b.angleMdeg && a.raw == b.raw && a.flags == b.flags;
}

struct Fixture {
  fram_sim::CutStore store{kRingBase + kSlots * kSlotBytes};
  fram_sim::NoLock lock;
  SampleRing ring{store, lock, "test", true};
  RecoveryReport report{};
  Status open() { return ring.open(report); }
  // A restart: open() starts again from what the store holds.
  void reopen() { ASSERT_EQ(open(), Status::Ok); }
};

}  // namespace

TEST(SampleRing, Crc32CheckValue) {
  // CRC-32/ISO-HDLC of "123456789"; Python's zlib.crc32 gives the same.
  const uint8_t s[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  EXPECT_EQ(safecracker::ringCrc32(s, sizeof(s)), 0xCBF43926u);
}

TEST(SampleRing, FormatsABlankStoreOnce) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  EXPECT_TRUE(f.report.formatted);
  EXPECT_EQ(f.ring.capacity(), kSlots);
  EXPECT_EQ(f.ring.unsavedCount(), 0u);
  EXPECT_EQ(f.ring.nextSeq(), 0u);
  f.reopen();
  EXPECT_FALSE(f.report.formatted);
  EXPECT_FALSE(f.report.markLost);
  EXPECT_FALSE(f.report.tornRecord);
}

TEST(SampleRing, TooSmallAStoreIsRefused) {
  fram_sim::CutStore store(kRingBase + 10 * kSlotBytes);
  fram_sim::NoLock lock;
  SampleRing ring(store, lock, "test", true);
  RecoveryReport r{};
  EXPECT_EQ(ring.open(r), Status::Invalid);
  EXPECT_EQ(ring.append(sample(0)), Status::NotReady);
}

TEST(SampleRing, KeepsEveryFieldOfASample) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  const Sample edge{
      7, (int64_t{1} << 48) - 1, INT32_MIN, INT32_MAX, -(1 << 23), 0xFFFF};
  const Sample edge2{8, 0, INT32_MAX, INT32_MIN, (1 << 23) - 1, 0};
  ASSERT_EQ(f.ring.append(edge), Status::Ok);
  ASSERT_EQ(f.ring.append(edge2), Status::Ok);
  Sample out{};
  ASSERT_EQ(f.ring.read(7, out), Status::Ok);
  EXPECT_TRUE(same(out, edge));
  ASSERT_EQ(f.ring.read(8, out), Status::Ok);
  EXPECT_TRUE(same(out, edge2));
  EXPECT_EQ(f.ring.read(6, out), Status::Invalid);
  EXPECT_EQ(f.ring.read(9, out), Status::Invalid);
  EXPECT_EQ(f.lock.depth, 0);
}

TEST(SampleRing, RefusesValuesThatDoNotFit) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  Sample s = sample(5);
  s.tUs = int64_t{1} << 48;
  EXPECT_EQ(f.ring.append(s), Status::Invalid);
  s = sample(5);
  s.tUs = -1;
  EXPECT_EQ(f.ring.append(s), Status::Invalid);
  s = sample(5);
  s.raw = 1 << 23;
  EXPECT_EQ(f.ring.append(s), Status::Invalid);
  ASSERT_EQ(f.ring.append(sample(5)), Status::Ok);
  EXPECT_EQ(f.ring.append(sample(4)), Status::Invalid);  // not newer
  EXPECT_EQ(f.ring.append(sample(5)), Status::Invalid);
  EXPECT_EQ(f.ring.append(sample(9)), Status::Ok);  // a gap is allowed
  EXPECT_EQ(f.ring.nextSeq(), 10u);
}

TEST(SampleRing, StopsWhenFullAndGoesOnOnceSaved) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  for (uint32_t i = 0; i < kSlots; ++i) {
    ASSERT_EQ(f.ring.append(sample(i)), Status::Ok);
  }
  EXPECT_EQ(f.ring.unsavedCount(), kSlots);
  EXPECT_EQ(f.ring.append(sample(kSlots)), Status::Full);
  f.ring.markSaved(9);
  EXPECT_EQ(f.ring.lastMarkStatus(), Status::Ok);
  EXPECT_EQ(f.ring.unsavedCount(), kSlots - 10);
  for (uint32_t i = kSlots; i < kSlots + 10; ++i) {
    ASSERT_EQ(f.ring.append(sample(i)), Status::Ok);
  }
  EXPECT_EQ(f.ring.append(sample(kSlots + 10)), Status::Full);
  Sample out{};
  EXPECT_EQ(f.ring.read(9, out), Status::Invalid);  // overwritten
  ASSERT_EQ(f.ring.read(10, out), Status::Ok);
  EXPECT_TRUE(same(out, sample(10)));
  ASSERT_EQ(f.ring.read(kSlots + 9, out), Status::Ok);
  f.ring.markSaved(3);  // never moves back
  EXPECT_EQ(f.ring.unsavedCount(), kSlots);
}

TEST(SampleRing, LinesOfEveryLengthRoundTrip) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  const size_t lengths[] = {1, 14, 15, 37, 38, 100, kMaxLineBytes};
  uint32_t seq = 0;
  std::vector<std::string> texts;
  for (size_t len : lengths) {
    ASSERT_EQ(f.ring.markSavedThrough(f.ring.headNumber() - 1), Status::Ok);
    std::string t;
    for (size_t i = 0; i < len; ++i) {
      t.push_back(static_cast<char>('a' + (i * 7 + len) % 26));
    }
    texts.push_back(t);
    ASSERT_EQ(f.ring.append(sample(seq++)), Status::Ok);
    const uint32_t at = f.ring.headNumber();
    ASSERT_EQ(f.ring.appendLine(2, 777, t.data(), t.size()), Status::Ok);
    Record r{};
    ASSERT_EQ(f.ring.readRecord(at, r), Status::Ok) << len;
    EXPECT_EQ(r.kind, RecordKind::LineStart);
    EXPECT_EQ(r.line.source, 2);
    EXPECT_EQ(r.line.tUs, 777);
    EXPECT_EQ(std::string(r.line.text, r.line.len), t);
    EXPECT_EQ(r.number + r.slots, f.ring.headNumber());
    if (r.slots > 1) {
      Record mid{};
      EXPECT_EQ(f.ring.readRecord(at + 1, mid), Status::Invalid);
      EXPECT_EQ(mid.slots, 1u);
    }
  }
  EXPECT_EQ(f.ring.appendLine(0, 0, "x", 0), Status::Invalid);
  std::string tooLong(kMaxLineBytes + 1, 'x');
  EXPECT_EQ(f.ring.appendLine(0, 0, tooLong.data(), tooLong.size()),
            Status::Invalid);
  // Samples between lines are still found by their sequence numbers.
  Sample out{};
  ASSERT_EQ(f.ring.read(seq - 1, out), Status::Ok);
  EXPECT_TRUE(same(out, sample(seq - 1)));
}

TEST(SampleRing, ALineThatDoesNotFitIsRefusedWhole) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  for (uint32_t i = 0; i < kSlots - 3; ++i) {
    ASSERT_EQ(f.ring.append(sample(i)), Status::Ok);
  }
  std::string t(100, 'q');  // 5 slots
  const uint32_t head = f.ring.headNumber();
  EXPECT_EQ(f.ring.appendLine(0, 1, t.data(), t.size()), Status::Full);
  EXPECT_EQ(f.ring.headNumber(), head);
}

TEST(SampleRing, MarkSavedOfASeqStopsAtThatSample) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  ASSERT_EQ(f.ring.append(sample(0)), Status::Ok);
  ASSERT_EQ(f.ring.appendLine(0, 1, "event", 5), Status::Ok);
  ASSERT_EQ(f.ring.append(sample(1)), Status::Ok);
  ASSERT_EQ(f.ring.appendLine(0, 2, "after", 5), Status::Ok);
  f.ring.markSaved(1);
  EXPECT_EQ(f.ring.savedThrough(), 3u);  // the line after sample 1 is not
  EXPECT_EQ(f.ring.unsavedCount(), 1u);
  f.ring.markSaved(1000);  // past the newest: through the newest sample
  EXPECT_EQ(f.ring.savedThrough(), 3u);
  EXPECT_EQ(f.ring.markSavedThrough(4), Status::Ok);
  EXPECT_EQ(f.ring.unsavedCount(), 0u);
  EXPECT_EQ(f.ring.markSavedThrough(5), Status::Invalid);  // not written yet
}

TEST(SampleRing, CleanRestartKeepsRecordsMarkAndSequence) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  // Three laps of the ring, saving as it goes.
  uint32_t seq = 100;
  for (int i = 0; i < 3 * static_cast<int>(kSlots); ++i) {
    if (i % 9 == 4) {
      ASSERT_EQ(f.ring.appendLine(1, i, "{\"t\":\"cmd\",\"id\":1}", 19),
                Status::Ok);
    } else {
      ASSERT_EQ(f.ring.append(sample(seq++)), Status::Ok);
    }
    if (f.ring.unsavedCount() > kSlots / 2) {
      ASSERT_EQ(f.ring.markSavedThrough(f.ring.headNumber() - 6), Status::Ok);
    }
  }
  const uint32_t head = f.ring.headNumber();
  const uint32_t saved = f.ring.savedThrough();
  const uint32_t oldest = f.ring.oldestNumber();
  f.reopen();
  EXPECT_EQ(f.ring.headNumber(), head);
  EXPECT_EQ(f.ring.savedThrough(), saved);
  EXPECT_EQ(f.ring.oldestNumber(), oldest);
  EXPECT_EQ(f.ring.nextSeq(), seq);
  EXPECT_EQ(f.report.records, head - oldest);
  EXPECT_EQ(f.report.unsaved, head - 1 - saved);
  Sample out{};
  ASSERT_EQ(f.ring.read(seq - 1, out), Status::Ok);
  EXPECT_TRUE(same(out, sample(seq - 1)));
}

TEST(SampleRing, AWrongLayoutIsFormatted) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  ASSERT_EQ(f.ring.append(sample(1)), Status::Ok);
  f.store.memory()[3] ^= 0xFF;  // spoils the layout header
  f.reopen();
  EXPECT_TRUE(f.report.formatted);
  EXPECT_EQ(f.report.records, 0u);
  EXPECT_EQ(f.ring.nextSeq(), 0u);
}

TEST(SampleRing, LostMarkCountsEverythingAsUnsaved) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  for (uint32_t i = 0; i < 5; ++i) {
    ASSERT_EQ(f.ring.append(sample(i)), Status::Ok);
  }
  ASSERT_EQ(f.ring.markSavedThrough(3), Status::Ok);
  for (uint32_t a = 32; a < 64; ++a) {
    f.store.memory()[a] = 0;  // both copies of the mark
  }
  f.reopen();
  EXPECT_TRUE(f.report.markLost);
  EXPECT_EQ(f.ring.unsavedCount(), 5u);
  f.reopen();  // the mark written at recovery is read back
  EXPECT_FALSE(f.report.markLost);
  EXPECT_EQ(f.ring.unsavedCount(), 5u);
}

TEST(SampleRing, OneSpoiltMarkCopyFallsBackToTheOther) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  for (uint32_t i = 0; i < 6; ++i) {
    ASSERT_EQ(f.ring.append(sample(i)), Status::Ok);
  }
  ASSERT_EQ(f.ring.markSavedThrough(2), Status::Ok);  // copy 1
  ASSERT_EQ(f.ring.markSavedThrough(4), Status::Ok);  // copy 0
  f.store.memory()[32 + 5] ^= 0x01;                   // spoil copy 0
  f.reopen();
  EXPECT_FALSE(f.report.markLost);
  EXPECT_EQ(f.ring.savedThrough(), 2u);
}

TEST(SampleRing, WorksOnTheFramChip) {
  fram_sim::SimFram sim;
  safecracker::FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  fram_sim::NoLock lock;
  safecracker::FramLog log(chip, lock);
  RecoveryReport r{};
  ASSERT_EQ(log.open(r), Status::Ok);
  EXPECT_TRUE(r.formatted);
  EXPECT_STREQ(log.name(), "fram");
  EXPECT_TRUE(log.survivesPowerLoss());
  EXPECT_EQ(log.capacity(), (256u * 1024u - kRingBase) / kSlotBytes);
  ASSERT_EQ(log.append(sample(3)), Status::Ok);
  Sample out{};
  ASSERT_EQ(log.read(3, out), Status::Ok);
  EXPECT_TRUE(same(out, sample(3)));
  EXPECT_EQ(sim.writesWithoutWel, 0);
}

TEST(SampleRing, AWriteThatDoesNotStickIsReported) {
  fram_sim::SimFram sim;
  safecracker::FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  fram_sim::NoLock lock;
  safecracker::FramLog log(chip, lock);
  RecoveryReport r{};
  ASSERT_EQ(log.open(r), Status::Ok);
  sim.setStatusRegister(0x0C);  // the chip now ignores writes
  EXPECT_EQ(log.append(sample(1)), Status::IoError);
  EXPECT_EQ(log.unsavedCount(), 0u);
}

TEST(SampleRing, WorksAsTheRamFallback) {
  static uint8_t buffer[kRingBase + 64 * kSlotBytes];
  safecracker::MemoryStore store(buffer, sizeof(buffer));
  fram_sim::NoLock lock;
  SampleRing ring(store, lock, "ram", false);
  RecoveryReport r{};
  ASSERT_EQ(ring.open(r), Status::Ok);
  EXPECT_FALSE(ring.survivesPowerLoss());
  ASSERT_EQ(ring.append(sample(0)), Status::Ok);
  Sample out{};
  EXPECT_EQ(ring.read(0, out), Status::Ok);
}

// The saved mark is written under the same lock as the appends, so its
// WREN and WRITE never interleave with theirs on the FRAM chip.
TEST(SampleRing, MarkWriteTakesTheWriteLock) {
  struct CountingLock : safecracker::Lockable {
    void lock() override { ++locks; }
    void unlock() override { ++unlocks; }
    int locks = 0;
    int unlocks = 0;
  };
  fram_sim::CutStore store{kRingBase + kSlots * kSlotBytes};
  CountingLock lock;
  SampleRing ring(store, lock, "test", true);
  RecoveryReport r{};
  ASSERT_EQ(ring.open(r), Status::Ok);
  ASSERT_EQ(ring.append(sample(0)), Status::Ok);
  const int before = lock.locks;
  ASSERT_EQ(ring.markSavedThrough(1), Status::Ok);
  EXPECT_EQ(lock.locks, before + 1);
  EXPECT_EQ(lock.unlocks, lock.locks);
}

// A header from another format version is refused, not wiped: its records
// may be unsaved. erase() wipes on request.
TEST(SampleRing, AnotherFormatVersionIsRefusedNotWiped) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  ASSERT_EQ(f.ring.append(sample(1)), Status::Ok);
  std::vector<uint8_t>& m = f.store.memory();
  m[4] = 3;  // format version 3
  uint32_t crc = safecracker::ringCrc32(m.data(), 28);
  for (int i = 0; i < 4; ++i) {
    m[28 + i] = static_cast<uint8_t>(crc >> (8 * i));
  }
  const std::vector<uint8_t> before = m;
  EXPECT_EQ(f.open(), Status::Refused);
  EXPECT_TRUE(f.report.otherLayout);
  EXPECT_FALSE(f.report.formatted);
  EXPECT_EQ(m, before);
  EXPECT_EQ(f.ring.append(sample(2)), Status::NotReady);
  ASSERT_EQ(f.ring.erase(), Status::Ok);
  ASSERT_EQ(f.open(), Status::Ok);
  EXPECT_EQ(f.report.records, 0u);
}

namespace {
uint32_t fixedId() { return 0x5EED0001u; }

void writeHeaderVersion1(std::vector<uint8_t>& m) {
  // Version 1 had no ring id: bytes 16-27 were zero.
  m[4] = 1;
  for (int i = 16; i < 28; ++i) {
    m[i] = 0;
  }
  const uint32_t crc = safecracker::ringCrc32(m.data(), 28);
  for (int i = 0; i < 4; ++i) {
    m[28 + i] = static_cast<uint8_t>(crc >> (8 * i));
  }
}
}  // namespace

TEST(SampleRing, RingIdChangesAtEveryFormatAndErase) {
  fram_sim::CutStore store(kRingBase + kSlots * kSlotBytes);
  fram_sim::NoLock lock;
  SampleRing ring(store, lock, "test", true, fixedId);
  RecoveryReport r{};
  ASSERT_EQ(ring.open(r), Status::Ok);  // blank: newId()
  EXPECT_EQ(ring.ringId(), 0x5EED0001u);
  ASSERT_EQ(ring.open(r), Status::Ok);  // a restart keeps it
  EXPECT_EQ(ring.ringId(), 0x5EED0001u);
  ASSERT_EQ(ring.erase(), Status::Ok);  // counts on from the old header
  ASSERT_EQ(ring.open(r), Status::Ok);
  EXPECT_EQ(ring.ringId(), 0x5EED0002u);
  store.memory()[3] ^= 0xFF;  // no readable header: newId() again
  ASSERT_EQ(ring.open(r), Status::Ok);
  EXPECT_TRUE(r.formatted);
  EXPECT_EQ(ring.ringId(), 0x5EED0001u);
  writeHeaderVersion1(store.memory());  // a version 1 chip, erased
  EXPECT_EQ(ring.open(r), Status::Refused);
  ASSERT_EQ(ring.erase(), Status::Ok);
  ASSERT_EQ(ring.open(r), Status::Ok);
  EXPECT_EQ(ring.ringId(), 1u);
}

TEST(SampleRing, WithoutAnIdSourceABlankStoreStillGetsAnId) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  const uint32_t first = f.ring.ringId();
  ASSERT_EQ(f.ring.erase(), Status::Ok);
  ASSERT_EQ(f.open(), Status::Ok);
  EXPECT_EQ(f.ring.ringId(), first + 1);
}

namespace {
// Samples and lines of several lengths, past the end of the ring, so that
// the batch read meets the wrap and lines across it.
void fillAcrossTheWrap(Fixture& f) {
  uint32_t seq = 0;
  for (int round = 0; round < 6; ++round) {
    for (int k = 0; k < 4; ++k) {
      ASSERT_EQ(f.ring.append(sample(seq++)), Status::Ok);
    }
    const std::string text(static_cast<size_t>(round) * 30 + 5, 'a' + round);
    ASSERT_EQ(f.ring.appendLine(1, 2000 + round, text.data(), text.size()),
              Status::Ok);
    ASSERT_EQ(f.ring.markSavedThrough(f.ring.headNumber() - 1), Status::Ok);
  }
  ASSERT_GT(f.ring.headNumber(), kSlots);  // it has wrapped
}

bool sameRecord(const Record& a, const Record& b) {
  if (a.number != b.number || a.slots != b.slots || a.kind != b.kind) {
    return false;
  }
  if (a.kind == RecordKind::Sample) {
    return same(a.sample, b.sample);
  }
  return a.line.source == b.line.source && a.line.tUs == b.line.tUs &&
         a.line.len == b.line.len &&
         memcmp(a.line.text, b.line.text, a.line.len) == 0;
}
}  // namespace

TEST(SampleRing, ReadRecordsGivesWhatReadRecordGives) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  fillAcrossTheWrap(f);
  // One by one, as the reference.
  std::vector<Record> one;
  uint32_t n = f.ring.oldestNumber();
  while (n < f.ring.headNumber()) {
    Record r{};
    if (f.ring.readRecord(n, r) == Status::Ok) {
      one.push_back(r);
    }
    n += r.slots;
  }
  ASSERT_GT(one.size(), 10u);
  for (size_t max : {size_t{1}, size_t{3}, size_t{7}, size_t{64}}) {
    std::vector<Record> batch;
    std::vector<Record> out(max);
    n = f.ring.oldestNumber();
    while (n < f.ring.headNumber()) {
      size_t count = 0;
      const Status st = f.ring.readRecords(n, out.data(), max, count);
      if (count == 0) {
        // The oldest slot may be the middle of a line: step on by one.
        ASSERT_EQ(st, Status::Invalid) << max;
        n += out[0].slots;
        continue;
      }
      ASSERT_EQ(st, Status::Ok);
      for (size_t i = 0; i < count; ++i) {
        batch.push_back(out[i]);
        n += out[i].slots;
      }
    }
    ASSERT_EQ(batch.size(), one.size()) << max;
    for (size_t i = 0; i < one.size(); ++i) {
      EXPECT_TRUE(sameRecord(batch[i], one[i])) << max << " " << i;
    }
  }
}

TEST(SampleRing, ReadRecordsStopsBeforeASpoiltSlot) {
  Fixture f;
  ASSERT_EQ(f.open(), Status::Ok);
  for (uint32_t seq = 0; seq < 10; ++seq) {
    ASSERT_EQ(f.ring.append(sample(seq)), Status::Ok);
  }
  // Record 6 lives in slot 5.
  f.store.memory()[kRingBase + 5 * kSlotBytes + 10] ^= 0x01;
  Record out[16]{};
  size_t count = 0;
  ASSERT_EQ(f.ring.readRecords(1, out, 16, count), Status::Ok);
  EXPECT_EQ(count, 5u);
  EXPECT_EQ(out[4].number, 5u);
  EXPECT_EQ(f.ring.readRecords(6, out, 16, count), Status::IoError);
  EXPECT_EQ(count, 0u);
  ASSERT_EQ(f.ring.readRecords(7, out, 16, count), Status::Ok);
  EXPECT_EQ(count, 4u);
  EXPECT_EQ(f.ring.readRecords(11, out, 16, count), Status::Invalid);  // head
}
