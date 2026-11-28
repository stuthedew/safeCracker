// The moves of the dialing sequence (moves.h), checked against the lock
// makers' own instructions and against the simulated wheel pack.
#include "safecracker/moves.h"

#include <gtest/gtest.h>

#include "lock_model.h"

namespace {

using safecracker::DialMove;
using safecracker::DialSequence;
using safecracker::FinalTurn;
using safecracker::FinalTurnPlan;

constexpr int32_t kFull = 100000;  // a dial with 100 graduations

// The signed travel of a move from dial number `from`, as the state machine
// works it out for a Go to number (Machine::deltaToNumber).
int64_t travel(const DialMove& m, int32_t fromMnum) {
  int64_t d = ((m.mnum - fromMnum) % kFull + kFull) % kFull;
  if (m.dir < 0) {
    if (d != 0) {
      d -= kFull;
    }
    return d - static_cast<int64_t>(m.turns) * kFull;
  }
  return d + static_cast<int64_t>(m.turns) * kFull;
}

TEST(DialSequence, AThreeWheelLockIsDialedLeftRightLeftAndOpensRight) {
  // Blaze p. 15, S&G, AMSEC, Sparrows p. 10: 4 left, 3 right, 2 left, open
  // right. Left raises the number at the index (S&G guide p. 13).
  const DialSequence seq(3, -1, kFull);
  EXPECT_EQ(seq.wheelDir(1), 1);
  EXPECT_EQ(seq.wheelDir(2), -1);
  EXPECT_EQ(seq.wheelDir(3), 1);
}

TEST(DialSequence, AFourWheelLockStartsRightAndStillOpensRight) {
  // S&G four-wheel instructions: right the FIFTH time, left the FOURTH,
  // right the THIRD, left the SECOND, then right to the stop.
  const DialSequence seq(4, -1, kFull);
  EXPECT_EQ(seq.wheelDir(1), -1);
  EXPECT_EQ(seq.wheelDir(2), 1);
  EXPECT_EQ(seq.wheelDir(3), -1);
  EXPECT_EQ(seq.wheelDir(4), 1);
}

TEST(DialSequence, EachNumberComesToTheIndexTheTimeTheInstructionsGive) {
  // S&G's example, 45-23-78: "past 45 three times stopping on the fourth
  // time", "past 23 two times stopping on the third", "past 78 once
  // stopping on the second". A number passes the index once in each full
  // turn before the part turn that stops on it.
  const DialSequence seq(3, -1, kFull);
  const int32_t numbers[3] = {45000, 23000, 78000};
  DialMove moves[3];
  seq.combination(numbers, moves);
  // The Reset turns one full turn more than the instructions' count: four
  // complete turns, then on to the number (Sparrows p. 1).
  EXPECT_EQ(moves[0].turns, 4);
  EXPECT_EQ(moves[0].dir, 1);
  EXPECT_EQ(moves[1].turns, 2);
  EXPECT_EQ(moves[1].dir, -1);
  EXPECT_EQ(moves[2].turns, 1);
  EXPECT_EQ(moves[2].dir, 1);
  EXPECT_EQ(moves[2].mnum, 78000);
}

TEST(DialSequence, TheTurnIntoTheContactRegionGoesTheOpeningWay) {
  const DialSequence seq(3, -1, kFull);
  const DialMove m = seq.toContactRegion(10000);
  EXPECT_EQ(m.dir, -1);
  EXPECT_EQ(m.turns, 0);
  EXPECT_EQ(seq.park(50000).dir, 1);  // against the opening direction
  EXPECT_EQ(seq.park(50000).turns, 4);
}

TEST(DialSequence, AheadMeasuresAlongTheOpeningDirection) {
  const DialSequence right(3, -1, kFull);
  EXPECT_EQ(right.ahead(20000, 15000), 5000);
  EXPECT_EQ(right.ahead(15000, 20000), 95000);
  EXPECT_EQ(right.ahead(5000, 95000), 10000);
  const DialSequence left(3, 1, kFull);
  EXPECT_EQ(left.ahead(15000, 20000), 5000);
}

TEST(DialSequence, TheFinalTurnGoesFastToTheStartOfTheWatchZone) {
  // Contact region 6 to 14 (S&G guide p. 12), opened toward lower numbers:
  // the dial comes to 14 first. A watch zone from 15 down to 80; the region
  // ends 9 numbers into it.
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(60000, 15000, 9000, 35000);
  EXPECT_EQ(plan.firstMnum, 0);
  EXPECT_TRUE(plan.rapid);
  EXPECT_EQ(plan.toStart.mnum, 15000);
  EXPECT_EQ(plan.toStart.dir, -1);
  EXPECT_EQ(plan.toStart.turns, 0);
  EXPECT_EQ(plan.travelMnum, -35000);
}

TEST(DialSequence, AFinalTurnFromInsideTheContactRegionIsWatchedFromThere) {
  // A last number of 10 lies in the contact region: the watched travel is
  // what is left of the zone, from 10 down to 80, and nothing follows.
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(10000, 15000, 9000, 35000);
  EXPECT_EQ(plan.firstMnum, -30000);
  EXPECT_FALSE(plan.rapid);
  EXPECT_EQ(plan.travelMnum, 0);
}

TEST(DialSequence, AFinalTurnFromPastTheContactRegionGoesRoundToItsStart) {
  // A last number of 90 lies between the region and the end of the zone at
  // 80. The dial has not passed the region yet: the rest of the zone is
  // watched, then the dial goes round to 15 and the whole zone is watched.
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(90000, 15000, 9000, 35000);
  EXPECT_EQ(plan.firstMnum, -10000);
  EXPECT_TRUE(plan.rapid);
  EXPECT_EQ(plan.toStart.mnum, 15000);
  EXPECT_EQ(plan.travelMnum, -35000);
}

TEST(DialSequence, ALockThatOpensTowardHigherNumbersIsWatchedUpward) {
  const DialSequence seq(3, 1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(60000, 5000, 9000, 35000);
  EXPECT_TRUE(plan.rapid);
  EXPECT_EQ(plan.toStart.dir, 1);
  EXPECT_EQ(plan.travelMnum, 35000);
}

TEST(DialSequence, PositionsInsideAReadingsTravelParkTheLastWheelAway) {
  // Middle 10, travel 6 either side, pickup tolerance 2 numbers.
  const DialSequence seq(3, -1, kFull);
  EXPECT_TRUE(seq.readingDisturbs(10000, 10000, 6000));
  EXPECT_TRUE(seq.readingDisturbs(2500, 10000, 6000));
  EXPECT_TRUE(seq.readingDisturbs(17500, 10000, 6000));
  EXPECT_FALSE(seq.readingDisturbs(20000, 10000, 6000));
  EXPECT_FALSE(seq.readingDisturbs(0, 10000, 6000));
  EXPECT_EQ(seq.outOfTheWay(10000), 60000);
  EXPECT_EQ(seq.outOfTheWay(75000), 25000);
}

// Carries out the moves on the simulated wheel pack. `at` is the dial's
// travel so far in thousandths of a number, and is moved on.
void dial(sim::LockModel& lock, const DialMove* moves, int n, int64_t& at) {
  for (int i = 0; i < n; ++i) {
    at +=
        travel(moves[i], static_cast<int32_t>(((at % kFull) + kFull) % kFull));
    lock.turnTo(static_cast<double>(at) * 360.0 / kFull);
  }
}

TEST(DialSequence, TheSequenceSetsEveryWheelOfTheSimulatedLockFromAnyStart) {
  // The model's default lock: the Sparrows manual's code 35 / 80 / 53.
  const sim::LockModelParams p;
  const int32_t numbers[3] = {35000, 80000, 53000};
  const DialSequence seq(3, p.openDir, kFull);
  DialMove moves[3];
  seq.combination(numbers, moves);
  for (int32_t start = 0; start < kFull; start += 12500) {
    sim::LockModel lock(p);
    int64_t at = start;
    lock.turnTo(static_cast<double>(at) * 360.0 / kFull);
    dial(lock, moves, 3, at);
    EXPECT_NEAR(lock.wheelNum(1), 35.0, 1e-6) << "start " << start;
    EXPECT_NEAR(lock.wheelNum(2), 80.0, 1e-6) << "start " << start;
    EXPECT_NEAR(lock.wheelNum(3), 53.0, 1e-6) << "start " << start;
    EXPECT_TRUE(lock.gatesAligned()) << "start " << start;
  }
}

TEST(DialSequence, EqualNumbersInARowLeaveTheEarlierWheelsInPlace) {
  // Mapping with a known wheel parked dials patterns such as 38-38-60
  // (Blaze p. 29). The full turns of a move to the number already under the
  // index pick the wheels up and carry none of them.
  const sim::LockModelParams p;
  const int32_t numbers[3] = {38000, 38000, 60000};
  const DialSequence seq(3, p.openDir, kFull);
  DialMove moves[3];
  seq.combination(numbers, moves);
  sim::LockModel lock(p);
  int64_t at = 0;
  dial(lock, moves, 3, at);
  EXPECT_NEAR(lock.wheelNum(1), 38.0, 1e-6);
  EXPECT_NEAR(lock.wheelNum(2), 38.0, 1e-6);
  EXPECT_NEAR(lock.wheelNum(3), 60.0, 1e-6);
}

TEST(DialSequence, AParkedPackStaysPutOnTheTurnIntoTheContactRegion) {
  const sim::LockModelParams p;
  const DialSequence seq(3, p.openDir, kFull);
  sim::LockModel lock(p);
  const DialMove park = seq.park(50000);
  int64_t at = 0;
  dial(lock, &park, 1, at);
  const DialMove in = seq.toContactRegion(9000);
  dial(lock, &in, 1, at);
  EXPECT_NEAR(lock.dialNum(), 9.0, 1e-6);
  for (int k = 1; k <= 3; ++k) {
    EXPECT_NEAR(lock.wheelNum(k), 50.0, 1e-6) << "wheel " << k;
  }
}

TEST(FinalTurn, TheLevelIsHalfwayBetweenRunningTorqueAndTheLimit) {
  EXPECT_EQ(FinalTurn::level(20000, 60000), 40000);
  EXPECT_EQ(FinalTurn::level(0, 60000), 30000);
  // A running torque at the limit leaves no room: the level is the limit.
  EXPECT_EQ(FinalTurn::level(70000, 60000), 60000);
}

TEST(FinalTurn, EndsAtTheFirstSampleAsFarFromTheTareAsTheLevel) {
  FinalTurn turn;
  turn.begin(100000, 40000);
  safecracker::Sample s{};
  s.raw = 100000 + 39999;
  s.angleMdeg = 1000;
  EXPECT_FALSE(turn.sample(s));
  s.raw = 100000 + 40000;
  s.angleMdeg = 1045;
  EXPECT_TRUE(turn.sample(s));
  EXPECT_TRUE(turn.stopped());
  EXPECT_EQ(turn.stopMdeg(), 1045);
  // Later samples of the stopping move change nothing.
  s.angleMdeg = 1090;
  EXPECT_FALSE(turn.sample(s));
  EXPECT_EQ(turn.stopMdeg(), 1045);
}

TEST(FinalTurn, TheLevelCountsInBothDirectionsFromTheTare) {
  FinalTurn turn;
  turn.begin(100000, 40000);
  safecracker::Sample s{};
  s.raw = 100000 - 40000;
  EXPECT_TRUE(turn.sample(s));
}

TEST(FinalTurn, AWrongCombinationPassesWithoutAStop) {
  FinalTurn turn;
  turn.begin(0, 40000);
  safecracker::Sample s{};
  for (int32_t raw = 0; raw < 30000; raw += 500) {
    s.raw = raw;
    EXPECT_FALSE(turn.sample(s));
  }
  EXPECT_FALSE(turn.stopped());
}

}  // namespace
