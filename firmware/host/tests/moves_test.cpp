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
  // 80. The dial has not reached the region yet, and the lock cannot open
  // before it does (Blaze pp. 9-10): the dial goes round to 15 at the rapid
  // speed. The watch ends at 92, the pickup tolerance of 2 numbers before
  // the dial is back at 90 and would pick the last wheel up.
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(90000, 15000, 9000, 35000);
  EXPECT_EQ(plan.firstMnum, 0);
  EXPECT_TRUE(plan.rapid);
  EXPECT_EQ(plan.toStart.mnum, 15000);
  EXPECT_EQ(plan.travelMnum, -23000);
}

TEST(DialSequence, AFinalTurnFromTheFarContactPointIsWatchedFromThere) {
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(6000, 15000, 9000, 35000);
  EXPECT_EQ(plan.firstMnum, -26000);
  EXPECT_FALSE(plan.rapid);
}

// An opening stop position inside the contact region ends the zone before
// the region does. A last number at the very end of the zone leaves nothing
// of it to watch; the plan still watches one thousandth of a number, as a
// rapid plan does, so that it always holds exactly one watched part.
TEST(DialSequence, ALastNumberAtTheEndOfTheZoneIsStillWatched) {
  const DialSequence seq(3, -1, kFull);
  const FinalTurnPlan plan = seq.finalTurn(6000, 15000, 9000, 9000);
  EXPECT_EQ(plan.firstMnum, -1);
  EXPECT_FALSE(plan.rapid);
  EXPECT_EQ(plan.travelMnum, 0);
}

TEST(DialSequence, AWholeTurnWatchZoneEndsBeforeTheLastWheelIsPickedUp) {
  // No opening stop position is known: the zone is one turn less 0.001
  // number. From a last number of 60 the dial goes to 15, and the watch
  // goes round from there to 62.
  const DialSequence seq(3, -1, kFull);
  FinalTurnPlan plan = seq.finalTurn(60000, 15000, 9000, kFull - 1);
  EXPECT_EQ(plan.firstMnum, 0);
  EXPECT_TRUE(plan.rapid);
  EXPECT_EQ(plan.travelMnum, -53000);
  // From inside the region, at 10, it is watched from there round to the
  // end of the zone at 15, which is short of 12.
  plan = seq.finalTurn(10000, 15000, 9000, kFull - 1);
  EXPECT_EQ(plan.firstMnum, -94999);
  EXPECT_FALSE(plan.rapid);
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

// A watched part that begins at 0.1 degree: two samples a degree apart at
// `base` give the baseline.
void baseline(FinalTurn& turn, int32_t base) {
  safecracker::Sample s{};
  s.raw = base;
  s.angleMdeg = 100;
  EXPECT_FALSE(turn.sample(s));
  s.angleMdeg = 1100;
  EXPECT_FALSE(turn.sample(s));
}

TEST(FinalTurn, EndsAtTheFirstSampleThatHasRisenByTheStopRise) {
  FinalTurn turn;
  turn.begin(40000, 100000, 600000);
  baseline(turn, 130000);
  EXPECT_EQ(turn.riseCounts(), 40000);
  safecracker::Sample s{};
  s.raw = 130000 + 39999;
  s.angleMdeg = 2000;
  EXPECT_FALSE(turn.sample(s));
  s.raw = 130000 + 40000;
  s.angleMdeg = 2045;
  EXPECT_TRUE(turn.sample(s));
  EXPECT_TRUE(turn.stopped());
  EXPECT_EQ(turn.stopMdeg(), 2045);
  // Later samples of the stopping move change nothing.
  s.angleMdeg = 2090;
  EXPECT_FALSE(turn.sample(s));
  EXPECT_EQ(turn.stopMdeg(), 2045);
}

TEST(FinalTurn, KeepsTheHighestRiseOfATurnThatMeetsNoStop) {
  // The rise of a turn that met no stop is what fin_stop_unm must stay
  // above (dialing-procedure.md, "How large the rise is").
  FinalTurn turn;
  turn.begin(40000, 100000, 600000);
  EXPECT_FALSE(turn.baseKnown());
  baseline(turn, 130000);
  EXPECT_TRUE(turn.baseKnown());
  EXPECT_EQ(turn.peakCounts(), 0);
  safecracker::Sample s{};
  const int32_t raws[4] = {130000 + 9000, 130000 - 12000, 130000 + 5000,
                           130000 + 11999};
  for (int i = 0; i < 4; ++i) {
    s.raw = raws[i];
    s.angleMdeg = 2000 + i * 45;
    EXPECT_FALSE(turn.sample(s));
  }
  EXPECT_EQ(turn.peakCounts(), 12000);  // either way, as the stop rise
  EXPECT_FALSE(turn.stopped());
  turn.begin(40000, 100000, 600000);  // the next watched part starts afresh
  EXPECT_EQ(turn.peakCounts(), 0);
}

TEST(FinalTurn, TheBaselineIsTheMeanOfTheFirstDegree) {
  FinalTurn turn;
  turn.begin(40000, 0, 600000);
  safecracker::Sample s{};
  const int32_t raws[4] = {1000, 3000, 2000, 2000};
  for (int i = 0; i < 4; ++i) {
    s.raw = raws[i];
    s.angleMdeg = 100 + i * 250;  // 0.75 degree so far
    EXPECT_FALSE(turn.sample(s));
    EXPECT_EQ(turn.riseCounts(), 0);  // no baseline yet
  }
  s.raw = 2000;
  s.angleMdeg = 1100;
  EXPECT_FALSE(turn.sample(s));
  // Mean 2000: a load of 41999 has not risen 40000, 42000 has.
  s.raw = 41999;
  EXPECT_FALSE(turn.sample(s));
  s.raw = 42000;
  EXPECT_TRUE(turn.sample(s));
}

TEST(FinalTurn, AHardStopInTheFirstDegreeIsLeftToTheTorqueLimit) {
  FinalTurn turn;
  turn.begin(40000, 0, 600000);
  safecracker::Sample s{};
  s.raw = 0;
  s.angleMdeg = 0;
  EXPECT_FALSE(turn.sample(s));
  s.raw = 500000;
  s.angleMdeg = 500;
  EXPECT_FALSE(turn.sample(s));
  EXPECT_FALSE(turn.stopped());
}

TEST(FinalTurn, TheRiseCountsInBothDirectionsFromTheBaseline) {
  FinalTurn turn;
  turn.begin(40000, 100000, 600000);
  baseline(turn, 70000);
  safecracker::Sample s{};
  s.raw = 70000 - 40000;
  s.angleMdeg = 2000;
  EXPECT_TRUE(turn.sample(s));
}

TEST(FinalTurn, WithNoStopRiseSetItIsHalfTheRoomBelowTheTorqueLimit) {
  // Limit 600000 either side of the reference tare value 100000. A baseline
  // 60000 from it leaves 540000: the stop rise is 270000.
  FinalTurn turn;
  turn.begin(0, 100000, 600000);
  baseline(turn, 40000);
  EXPECT_EQ(turn.riseCounts(), 270000);
  safecracker::Sample s{};
  s.angleMdeg = 2000;
  s.raw = 40000 - 269999;
  EXPECT_FALSE(turn.sample(s));
  s.raw = 40000 - 270000;
  EXPECT_TRUE(turn.sample(s));
}

TEST(FinalTurn, ABaselineAtTheTorqueLimitLeavesTheSmallestRise) {
  FinalTurn turn;
  turn.begin(0, 0, 600000);
  baseline(turn, 700000);
  EXPECT_EQ(turn.riseCounts(), 1);
}

TEST(FinalTurn, AWrongCombinationPassesWithoutAStop) {
  FinalTurn turn;
  turn.begin(40000, 0, 600000);
  baseline(turn, 0);
  safecracker::Sample s{};
  s.angleMdeg = 2000;
  for (int32_t raw = 0; raw < 30000; raw += 500) {
    s.raw = raw;
    EXPECT_FALSE(turn.sample(s));
  }
  EXPECT_FALSE(turn.stopped());
}

}  // namespace
