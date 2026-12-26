// The fault window's area on the FRAM chip: adding over the oldest,
// freezing, release, and what a restart finds, also after a power cut at
// every byte (sample_window.h).
#include "safecracker/devices/sample_window.h"

#include <gtest/gtest.h>

#include <vector>

#include "fram_sim.h"

using safecracker::kWindowHeadBytes;
using safecracker::kWindowRecordBytes;
using safecracker::RegionStore;
using safecracker::Sample;
using safecracker::SampleWindow;
using safecracker::Status;
using safecracker::windowBytes;

namespace {

constexpr uint32_t kCap = 10;

Sample sample(uint32_t seq) {
  return Sample{seq,
                int64_t{2000000} + int64_t{12500} * seq,
                -12345 + static_cast<int32_t>(seq),
                static_cast<int32_t>(seq) * -45 + 700,
                static_cast<int32_t>(seq) * 1000 - 400000,
                static_cast<uint16_t>(32 | (seq % 8))};
}

bool same(const Sample& a, const Sample& b) {
  return a.seq == b.seq && a.tUs == b.tUs && a.steps == b.steps &&
         a.angleMdeg == b.angleMdeg && a.raw == b.raw && a.flags == b.flags;
}

struct Fixture {
  fram_sim::CutStore store{windowBytes(kCap)};
  fram_sim::NoLock lock;
  SampleWindow w{store, lock, true};
  void reopen() { ASSERT_EQ(w.open(), Status::Ok); }
  // The samples held, oldest first.
  std::vector<Sample> held() {
    std::vector<Sample> out;
    for (uint32_t i = 0; i < w.count(); ++i) {
      Sample s{};
      EXPECT_EQ(w.read(i, s), Status::Ok);
      out.push_back(s);
    }
    return out;
  }
};

}  // namespace

TEST(SampleWindow, ABlankAreaIsEmpty) {
  Fixture f;
  f.reopen();
  EXPECT_EQ(f.w.capacity(), kCap);
  EXPECT_EQ(f.w.count(), 0u);
  EXPECT_FALSE(f.w.frozen());
  EXPECT_EQ(f.w.nextSeq(), 0u);
  f.reopen();
  EXPECT_EQ(f.w.count(), 0u);
}

TEST(SampleWindow, KeepsTheNewestSamplesOverTheOldest) {
  Fixture f;
  f.reopen();
  for (uint32_t s = 5; s < 5 + 25; ++s) {
    ASSERT_EQ(f.w.add(sample(s)), Status::Ok);
  }
  EXPECT_EQ(f.w.count(), kCap);
  std::vector<Sample> h = f.held();
  ASSERT_EQ(h.size(), kCap);
  for (uint32_t i = 0; i < kCap; ++i) {
    EXPECT_TRUE(same(h[i], sample(20 + i))) << i;
  }
  EXPECT_EQ(f.w.nextSeq(), 30u);
  // A restart finds the same samples in the same order.
  f.reopen();
  h = f.held();
  ASSERT_EQ(h.size(), kCap);
  EXPECT_TRUE(same(h.front(), sample(20)));
  EXPECT_TRUE(same(h.back(), sample(29)));
}

TEST(SampleWindow, KeepsEveryFieldAtItsLimits) {
  Fixture f;
  f.reopen();
  const Sample edge{
      7, (int64_t{3} << 32) + 99, -2147483647 - 1, 2147483647, -(1 << 23), 63};
  ASSERT_EQ(f.w.add(edge), Status::Ok);
  const Sample top{
      8, (int64_t{3} << 32) + 12599, 2147483647, -2147483647 - 1, (1 << 23) - 1,
      0};
  ASSERT_EQ(f.w.add(top), Status::Ok);
  f.reopen();
  std::vector<Sample> h = f.held();
  ASSERT_EQ(h.size(), 2u);
  EXPECT_TRUE(same(h[0], edge));
  EXPECT_TRUE(same(h[1], top));
}

TEST(SampleWindow, RefusesWhatItCannotKeep) {
  Fixture f;
  f.reopen();
  Sample s = sample(1);
  s.raw = 1 << 23;
  EXPECT_EQ(f.w.add(s), Status::Invalid);
  s = sample(1);
  s.flags = 256;
  EXPECT_EQ(f.w.add(s), Status::Invalid);
  ASSERT_EQ(f.w.add(sample(4)), Status::Ok);
  EXPECT_EQ(f.w.add(sample(4)), Status::Invalid);  // the count went back
  EXPECT_EQ(f.w.add(sample(3)), Status::Invalid);
  EXPECT_EQ(f.w.count(), 1u);
}

// The time's high half is kept once, in the state; a window across the
// moment it changes still gives every time back.
TEST(SampleWindow, TimesAcrossAChangeOfTheHighHalf) {
  Fixture f;
  f.reopen();
  const int64_t base = (int64_t{1} << 32) - 3 * 12500;
  for (uint32_t i = 0; i < 6; ++i) {
    Sample s = sample(i);
    s.tUs = base + int64_t{12500} * i;
    ASSERT_EQ(f.w.add(s), Status::Ok);
  }
  f.reopen();
  std::vector<Sample> h = f.held();
  ASSERT_EQ(h.size(), 6u);
  for (uint32_t i = 0; i < 6; ++i) {
    EXPECT_EQ(h[i].tUs, base + int64_t{12500} * i) << i;
  }
}

TEST(SampleWindow, AFreezeKeepsItsSamplesThroughARestart) {
  Fixture f;
  f.reopen();
  EXPECT_EQ(f.w.freeze(), Status::Ok);  // empty: nothing to keep
  EXPECT_FALSE(f.w.frozen());
  for (uint32_t s = 0; s < 6; ++s) {
    ASSERT_EQ(f.w.add(sample(s)), Status::Ok);
  }
  ASSERT_EQ(f.w.freeze(), Status::Ok);
  EXPECT_TRUE(f.w.frozen());
  EXPECT_EQ(f.w.add(sample(6)), Status::Refused);
  f.reopen();
  EXPECT_TRUE(f.w.frozen());
  EXPECT_EQ(f.w.count(), 6u);
  EXPECT_EQ(f.w.add(sample(7)), Status::Refused);

  ASSERT_EQ(f.w.release(), Status::Ok);
  EXPECT_FALSE(f.w.frozen());
  EXPECT_EQ(f.w.count(), 0u);
  EXPECT_EQ(f.w.nextSeq(), 6u);
  f.reopen();  // the released samples do not come back
  EXPECT_EQ(f.w.count(), 0u);
  EXPECT_EQ(f.w.nextSeq(), 6u);
  ASSERT_EQ(f.w.add(sample(9)), Status::Ok);
  f.reopen();
  ASSERT_EQ(f.w.count(), 1u);
  std::vector<Sample> h = f.held();
  EXPECT_TRUE(same(h[0], sample(9)));
}

TEST(SampleWindow, AReleaseEmptiesAWindowThatWasNotFrozen) {
  Fixture f;
  f.reopen();
  ASSERT_EQ(f.w.add(sample(0)), Status::Ok);
  ASSERT_EQ(f.w.release(), Status::Ok);
  EXPECT_EQ(f.w.count(), 0u);
  EXPECT_EQ(f.w.nextSeq(), 1u);
}

TEST(SampleWindow, AnAreaOfAnotherLayoutIsStartedAfresh) {
  Fixture f;
  f.reopen();
  ASSERT_EQ(f.w.add(sample(1)), Status::Ok);
  f.store.memory()[5] ^= 0xFF;  // the record size in the layout header
  f.reopen();
  EXPECT_EQ(f.w.count(), 0u);
  EXPECT_EQ(f.w.nextSeq(), 0u);
}

TEST(SampleWindow, TooSmallAnAreaDoesNotOpen) {
  fram_sim::CutStore store(kWindowHeadBytes + kWindowRecordBytes - 1);
  fram_sim::NoLock lock;
  SampleWindow w(store, lock, true);
  EXPECT_EQ(w.open(), Status::Invalid);
  EXPECT_EQ(w.add(sample(1)), Status::Refused);
}

TEST(SampleWindow, ARegionIsItsOwnPartOfTheStore) {
  fram_sim::CutStore chip(100);
  RegionStore low(chip, 0, 60);
  RegionStore high(chip, 60, 40);
  RegionStore past(chip, 70, 40);   // ends beyond the chip: shortened
  RegionStore after(chip, 100, 8);  // starts at its end: empty
  EXPECT_EQ(high.sizeBytes(), 40u);
  EXPECT_EQ(past.sizeBytes(), 30u);
  EXPECT_EQ(after.sizeBytes(), 0u);
  const uint8_t b[2] = {1, 2};
  ASSERT_EQ(high.write(0, b, 2), Status::Ok);
  EXPECT_EQ(chip.memory()[60], 1);
  EXPECT_EQ(low.write(59, b, 2), Status::Invalid);
  EXPECT_EQ(high.write(39, b, 2), Status::Invalid);
  uint8_t r[2] = {};
  EXPECT_EQ(past.read(29, r, 2), Status::Invalid);
  EXPECT_EQ(after.read(0, r, 1), Status::Invalid);
}

// A power cut after every byte written in turn: adds, a freeze, more adds
// (refused), a release and adds again. After each cut the window opens, and
// what it holds is a run of whole samples in order, ending with one that
// was added; frozen holds only once the freeze was written.
TEST(SampleWindow, APowerCutAtAnyByteLeavesWholeSamplesInOrder) {
  for (int64_t cut = 0;; ++cut) {
    Fixture f;
    f.reopen();
    f.store.cut.arm(cut, true, static_cast<uint32_t>(cut) + 1);
    bool done = true;
    bool frozeOk = false;
    for (uint32_t s = 0; s < 14 && done; ++s) {
      done = f.w.add(sample(s)) == Status::Ok;
    }
    if (done) {
      done = f.w.freeze() == Status::Ok;
      frozeOk = done;
    }
    if (done) {
      done = f.w.release() == Status::Ok;
    }
    for (uint32_t s = 20; s < 24 && done; ++s) {
      done = f.w.add(sample(s)) == Status::Ok;
    }
    f.store.cut.disarm();
    f.store.cut.powerOn();
    ASSERT_EQ(f.w.open(), Status::Ok) << "cut " << cut;
    const std::vector<Sample> h = f.held();
    for (size_t i = 0; i < h.size(); ++i) {
      EXPECT_TRUE(same(h[i], sample(h[i].seq))) << "cut " << cut;
      if (i > 0) {
        EXPECT_EQ(h[i].seq, h[i - 1].seq + 1) << "cut " << cut;
      }
    }
    if (!frozeOk) {
      EXPECT_FALSE(f.w.frozen()) << "cut " << cut;
    }
    if (done) {
      ASSERT_EQ(h.size(), 4u);
      EXPECT_EQ(h.front().seq, 20u);
      break;  // the cut came after the last write
    }
  }
}
