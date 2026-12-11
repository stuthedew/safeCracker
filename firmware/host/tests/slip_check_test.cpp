// The dial slip check (slip_check.h).
#include "safecracker/slip_check.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

namespace {

using safecracker::dialDiff;
using safecracker::kSlipRefPositions;
using safecracker::SlipCheck;
using safecracker::SlipResult;

constexpr int32_t kFull = 100000;  // a dial with 100 graduations
constexpr int32_t kFloor = 9;      // 32 mdeg on that dial, rounded up

// Contact points with a little scatter: left 31, right 41 (Sparrows p. 3).
struct SlipRun {
  explicit SlipRun(uint32_t seed) : gen(seed) {}
  SlipResult add(int32_t inLeft = 0, int32_t inRight = 0, int32_t shift = 0) {
    const int32_t l = 31000 + inLeft + shift + noise();
    const int32_t r = 41000 - inRight + shift + noise();
    return check.add(l, r, kFull, kFloor);
  }
  // The reference: phase 2 and a Mapping with a gate at positions 24 to 26
  // that narrows the region by 1 number on the left alone, as on a lock
  // that shows "no changes in the right contact point" (Blaze p. 26).
  void reference() {
    for (int i = 0; i < kSlipRefPositions; ++i) {
      const bool gate = i >= 24 && i <= 26;
      const SlipResult r = add(gate ? 1000 : 0, 0);
      ASSERT_FALSE(r.slipped) << i;
    }
    ASSERT_TRUE(check.referenceSet());
  }
  int32_t noise() { return static_cast<int32_t>(std::lround(normal(gen))); }
  std::mt19937 gen;
  std::normal_distribution<double> normal{0.0, 25.0};  // 0.025 number SD
  SlipCheck check;
};

TEST(SlipCheck, DialDiffTakesTheShortWayRound) {
  EXPECT_EQ(dialDiff(1000, 99000, kFull), 2000);
  EXPECT_EQ(dialDiff(99000, 1000, kFull), -2000);
  EXPECT_EQ(dialDiff(50000, 0, kFull), 50000);
  EXPECT_EQ(dialDiff(0, 50000, kFull), 50000);
  EXPECT_EQ(dialDiff(31000, 31000, kFull), 0);
}

TEST(SlipCheck, NothingIsCheckedBeforeTheReferenceIsSet) {
  SlipRun run(1);
  for (int i = 0; i < kSlipRefPositions - 1; ++i) {
    EXPECT_FALSE(run.add(0, 0, 5000).slipped);
    EXPECT_FALSE(run.check.referenceSet());
  }
}

TEST(SlipCheck, ASlipMovesBothContactPointsAndStandsOut) {
  SlipRun run(2);
  run.reference();
  EXPECT_FALSE(run.add().slipped);
  const SlipResult r = run.add(0, 0, 300);  // 0.3 number, about 1 degree
  ASSERT_TRUE(r.slipped);
  EXPECT_NEAR(r.shiftMnum, 300, 60);
  EXPECT_EQ(r.index, kSlipRefPositions + 1);
  EXPECT_NEAR(r.refMnum[0], 31000, 30);
  EXPECT_NEAR(r.refMnum[1], 41000, 30);
  // And the other way.
  SlipRun down(3);
  down.reference();
  EXPECT_TRUE(down.add(0, 0, -300).slipped);
}

TEST(SlipCheck, AGateNarrowsTheRegionAndIsNotASlip) {
  // A gate moves the contact points toward each other: on both sides (the
  // vault, Sparrows p. 5) or on one (Blaze p. 26). Phase 7, with a known
  // wheel on its gate, reads the whole graph narrower.
  SlipRun run(4);
  run.reference();
  // 40 positions of each kind: one side moving alone leaves the other's
  // noise to decide, so a false hold comes at about 1 position in 4,300
  // (a modified Z-score of 3.5 on a normal distribution). On the run model
  // that is a few per cent of runs on a lock whose right contact point never
  // moves (docs/firmware/dialing-procedure.md, "Dial slip check").
  for (int i = 0; i < 40; ++i) {
    EXPECT_FALSE(run.add(1500, 1500).slipped) << i;
    EXPECT_FALSE(run.add(1500, 0).slipped) << i;
    EXPECT_FALSE(run.add(0, 1500).slipped) << i;
    EXPECT_FALSE(run.add(300, 300).slipped) << i;
  }
}

TEST(SlipCheck, AWiderRegionIsNotASlip) {
  // Both contact points moving apart, as more holder twist would make them,
  // is not a slip.
  SlipRun run(5);
  run.reference();
  EXPECT_FALSE(run.add(-500, -500).slipped);
}

TEST(SlipCheck, SmallSlipsThatAddUpStandOutOnceTheirSumDoes) {
  SlipRun run(6);
  run.reference();
  int32_t shift = 0;
  bool seen = false;
  for (int i = 0; i < 30 && !seen; ++i) {
    shift += 20;  // 0.02 number each, below the scatter of one position
    seen = run.add(0, 0, shift).slipped;
  }
  EXPECT_TRUE(seen);
  EXPECT_LE(shift, 400);
}

TEST(SlipCheck, ASlipAmongTheFirstPositionsShowsWhenTheReferenceIsSet) {
  // Half a number after position 30: those after it are the few on the
  // other side of the median.
  SlipRun run(7);
  SlipResult r{};
  for (int i = 0; i < kSlipRefPositions; ++i) {
    r = run.add(0, 0, i >= 30 ? 500 : 0);
    if (i < kSlipRefPositions - 1) {
      ASSERT_FALSE(r.slipped);
    }
  }
  ASSERT_TRUE(r.slipped);
  EXPECT_EQ(r.index, 30);
  EXPECT_NEAR(r.shiftMnum, 500, 60);
}

TEST(SlipCheck, TheReferenceAcrossZeroIsNotSplit) {
  SlipCheck check;
  for (int i = 0; i < kSlipRefPositions; ++i) {
    const int32_t l = i % 2 == 0 ? 99995 : 5;  // 0 on the dial, either side
    ASSERT_FALSE(
        check.add(l, 8000 + (i % 2 == 0 ? -5 : 5), kFull, kFloor).slipped);
  }
  const SlipResult r = check.add(500, 8500, kFull, kFloor);
  ASSERT_TRUE(r.slipped);
  EXPECT_NEAR(dialDiff(r.refMnum[0], 0, kFull), 0, 30);
  EXPECT_NEAR(r.shiftMnum, 500, 30);
}

TEST(SlipCheck, ANoiseFreeReferenceUsesTheSmallestScatter) {
  // A MAD of 0 would make any change stand out. The floor is the angle
  // source's resolution, 9 thousandths of a number as a scatter: a MAD of
  // 7 and a limit of 37 thousandths (3.5 x 7 / 0.6745, rounded up).
  SlipCheck check;
  for (int i = 0; i < kSlipRefPositions; ++i) {
    ASSERT_FALSE(check.add(31000, 41000, kFull, kFloor).slipped);
  }
  EXPECT_FALSE(check.add(31030, 41030, kFull, kFloor).slipped);
  EXPECT_TRUE(check.add(31040, 41040, kFull, kFloor).slipped);
}

TEST(SlipCheck, ResetForgetsTheReference) {
  SlipRun run(8);
  run.reference();
  run.check.reset();
  EXPECT_FALSE(run.check.referenceSet());
  EXPECT_EQ(run.check.count(), 0);
  EXPECT_FALSE(run.add(0, 0, 3000).slipped);
}

}  // namespace
