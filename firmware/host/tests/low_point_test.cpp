// The low point of a graph of contact region widths (low_point.h).
#include "safecracker/low_point.h"

#include <gtest/gtest.h>

namespace {

using safecracker::graphMad;
using safecracker::graphMedian;
using safecracker::LowPoint;
using safecracker::lowPoint;
using safecracker::standsOut;

// A graph of `n` positions, all 7000 wide.
struct Graph {
  explicit Graph(int count) : n(count) {
    for (int i = 0; i < n; ++i) {
      w[i] = 7000;
    }
  }
  LowPoint low(bool round) const {
    const int32_t high = graphMedian(w, n);
    return lowPoint(w, n, round, high, graphMad(w, n, high));
  }
  int n;
  int32_t w[safecracker::kMaxGraph] = {};
};

TEST(LowPoint, TheMedianIsTheHighLevelOfAGraphWithALowArea) {
  // Blaze's graphs: most positions lie on one level, a few dip (p. 28).
  Graph g(40);
  g.w[21] = 6250;
  g.w[22] = 6250;
  g.w[3] = 7250;
  EXPECT_EQ(graphMedian(g.w, g.n), 7000);
}

TEST(LowPoint, TheMedianOfAnEvenCountIsTheMeanOfTheMiddleTwo) {
  const int32_t w[4] = {7000, 6000, 6500, 7500};
  EXPECT_EQ(graphMedian(w, 4), 6750);
  const int32_t one[1] = {5000};
  EXPECT_EQ(graphMedian(one, 1), 5000);
  const int32_t three[3] = {9, 1, 5};
  EXPECT_EQ(graphMedian(three, 3), 5);
}

TEST(LowPoint, OneNarrowPositionIsTheLowPoint) {
  Graph g(40);
  g.w[21] = 6250;
  const LowPoint r = g.low(true);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 42);
  EXPECT_EQ(r.high, 7000);
  EXPECT_EQ(r.lowest, 6250);
}

TEST(LowPoint, ALevelGraphHasNoLowPoint) {
  Graph g(40);
  const LowPoint r = g.low(true);
  EXPECT_FALSE(r.found);
  EXPECT_EQ(r.high, 7000);
  EXPECT_EQ(r.lowest, 7000);
}

TEST(LowPoint, AGraphThatOnlyRisesHasNoLowPoint) {
  Graph g(40);
  g.w[5] = 7500;
  EXPECT_FALSE(g.low(true).found);
}

TEST(LowPoint, TheCentreOfSeveralNarrowPositionsIsTheirMiddle) {
  Graph g(11);
  for (int i = 3; i <= 7; ++i) {
    g.w[i] = 6250;
  }
  EXPECT_EQ(g.low(false).centre2, 10);  // position 5
  g.w[7] = 7000;
  EXPECT_EQ(g.low(false).centre2, 9);  // between positions 4 and 5
}

TEST(LowPoint, PositionsAboveTheHalfLevelAreOutsideTheLowArea) {
  // High 7000, lowest 6000: the half level is 6500.
  Graph g(11);
  g.w[4] = 6000;
  g.w[5] = 6500;  // at the half level: inside
  g.w[6] = 6501;  // above it: outside
  g.w[3] = 6900;
  const LowPoint r = g.low(false);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 9);
}

TEST(LowPoint, ASecondLowAreaAwayFromTheNarrowestIsLeftOut) {
  // Two gates show on one graph: the deeper one is the low point.
  Graph g(40);
  g.w[10] = 6500;
  g.w[30] = 6000;
  g.w[31] = 6000;
  const LowPoint r = g.low(true);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 61);
  EXPECT_EQ(r.lowest, 6000);
}

TEST(LowPoint, OfTwoEqualLowAreasTheFirstIsTaken) {
  Graph g(40);
  g.w[10] = 6000;
  g.w[30] = 6000;
  EXPECT_EQ(g.low(true).centre2, 20);
}

TEST(LowPoint, RoundTheDialTheLowAreaPassesFromTheLastPositionToTheFirst) {
  Graph g(40);
  g.w[39] = 6250;
  g.w[0] = 6250;
  g.w[1] = 6250;
  // Positions -1 (39), 0 and 1: the centre is position 0.
  EXPECT_EQ(g.low(true).centre2, 0);
  Graph h(40);
  h.w[38] = 6250;
  h.w[39] = 6250;
  h.w[0] = 6250;
  // Positions -2 (38), -1 (39) and 0: the centre is position -1, which the
  // caller wraps to 39.
  EXPECT_EQ(h.low(true).centre2, -2);
}

TEST(LowPoint, AGraphThatDoesNotGoRoundStopsAtItsEnds) {
  Graph g(11);
  g.w[0] = 6250;
  g.w[10] = 6250;
  const LowPoint r = g.low(false);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 0);
  g.w[0] = 7000;
  g.w[9] = 6250;
  EXPECT_EQ(g.low(false).centre2, 19);
}

TEST(LowPoint, TheHighLevelCanComeFromAnotherGraph) {
  // Narrowing: all eleven positions lie in the low area of the Mapping, so
  // their own median is the low level. Measured from the Mapping's high
  // level they are one low area.
  Graph g(11);
  for (int i = 0; i < 11; ++i) {
    g.w[i] = 6250;
  }
  EXPECT_FALSE(g.low(false).found);
  const LowPoint r = lowPoint(g.w, g.n, false, 7000, 0);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 10);
}

TEST(LowPoint, AGraphWhollyInTheLowAreaRoundTheDialEndsAfterOneTurn) {
  Graph g(40);
  for (int i = 0; i < 40; ++i) {
    g.w[i] = 6000;
  }
  const LowPoint r = lowPoint(g.w, g.n, true, 7000, 0);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 39);  // positions 0 to 39
}

// A graph whose widths are 6900, 7000 and 7100 in turn: the median is 7000
// and the median absolute deviation 100.
Graph scattered() {
  Graph g(40);
  for (int i = 0; i < 40; ++i) {
    g.w[i] = 6900 + (i % 3) * 100;
  }
  return g;
}

TEST(LowPoint, TheScatterIsTheMedianAbsoluteDeviation) {
  const int32_t w[7] = {1, 1, 2, 2, 4, 6, 9};
  // Median 2; the deviations from it are 1, 1, 0, 0, 2, 4 and 7.
  EXPECT_EQ(graphMad(w, 7, 2), 1);
  Graph g(40);
  g.w[21] = 6250;
  EXPECT_EQ(graphMad(g.w, g.n, 7000), 0);
}

TEST(LowPoint, ADipStandsOutAboveAModifiedZScoreOfThreeAndAHalf) {
  // 0.6745 x below / MAD > 3.5: with a MAD of 100 that is a dip above 518.9.
  EXPECT_FALSE(standsOut(518, 100));
  EXPECT_TRUE(standsOut(519, 100));
  EXPECT_TRUE(standsOut(1, 0));
  EXPECT_FALSE(standsOut(0, 0));
}

TEST(LowPoint, ADipInsideTheScatterIsNoLowPoint) {
  Graph g = scattered();
  ASSERT_EQ(graphMedian(g.w, g.n), 7000);
  ASSERT_EQ(graphMad(g.w, g.n, 7000), 100);
  g.w[21] = 6600;  // 400 below the high level
  LowPoint r = g.low(true);
  EXPECT_FALSE(r.found);
  EXPECT_EQ(r.lowest, 6600);
  g.w[21] = 6400;  // 600 below
  r = g.low(true);
  ASSERT_TRUE(r.found);
  EXPECT_EQ(r.centre2, 42);
}

}  // namespace
