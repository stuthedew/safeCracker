// The simulated wheel pack alone (sim/lock_model.h), driven the way a person
// dials: whole turns to a number, then a slow turn into the contact region.
// The dialing sequences are those of Blaze 2004 (p. 15) and the Sparrows
// manual (pp. 1, 4, 10). docs/firmware/lock-simulator.md has the model.
#include "lock_model.h"

#include <gtest/gtest.h>
#include <math.h>

#include <vector>

namespace {

using sim::LockModel;
using sim::LockModelParams;

constexpr double kFineDeg = 0.02;  // step of a slow turn
constexpr double kStallMnm = 300;  // torque at which a test calls it a stop

// Turns the dial `num` numbers in direction `dir` (+1 or -1), in steps of
// `stepDeg`. Stops early where the torque passes `stopMnm`, as a motor stalls
// at a hard stop. Returns the largest torque magnitude met.
double turnNumbers(LockModel& m, int dir, double num, double stepDeg = 1.0,
                   double stopMnm = INFINITY) {
  const double degPerNum = 360.0 / m.params().graduations;
  const double end = m.dialDeg() + dir * num * degPerNum;
  double peak = 0;
  double deg = m.dialDeg();
  while (dir * (end - deg) > 0 && peak <= stopMnm) {
    deg = dir > 0 ? fmin(deg + stepDeg, end) : fmax(deg - stepDeg, end);
    peak = fmax(peak, fabs(m.turnTo(deg)));
  }
  return peak;
}

// Turns in `dir` and stops when `number` is at the index for the
// `passes`-th time (Blaze p. 15: "the fourth time").
void dialTo(LockModel& m, int dir, int passes, double number) {
  const double g = m.params().graduations;
  double first = fmod(dir * (number - m.dialNum()), g);
  if (first <= 0) first += g;
  (void)turnNumbers(m, dir, first + (passes - 1) * g);
}

// Dials `combo` (wheel 1 first) and makes the final turn, at most one full
// turn. Returns true if the dial met a hard stop.
bool dialCombination(LockModel& m, const std::vector<double>& combo) {
  const int n = static_cast<int>(combo.size());
  const int open = m.params().openDir;
  for (int k = 0; k < n; ++k) {
    // The last number is dialed against the opening direction.
    const int dir = ((n - 1 - k) % 2 == 0) ? -open : open;
    dialTo(m, dir, n + 1 - k, combo[static_cast<size_t>(k)]);
  }
  return turnNumbers(m, open, m.params().graduations, kFineDeg, kStallMnm) >
         kStallMnm;
}

// Turns slowly in `dir` until the torque rises above the drag it started
// with, and returns that dial number: what one reading finds.
double readContact(LockModel& m, int dir) {
  const double base = fabs(m.turnTo(m.dialDeg() + dir * kFineDeg));
  for (int i = 0; i < 20000; ++i) {
    const double t = fabs(m.turnTo(m.dialDeg() + dir * kFineDeg));
    if (t > base + 1e-6) return m.dialNum();
  }
  return NAN;
}

// Reads the contact point on side `side` (-1: low, +1: high) with every
// wheel parked on `position`, as the Mapping phase does. The turn from the
// parking turn to the contact point must stay under one full turn, or the
// cam picks up wheel N again. A position inside the contact region therefore
// needs its own entry (Blaze p. 28: "entering the contact region twice"):
// park from the reading's direction and read from the position itself.
// Parking from either side puts a wheel on the same number only with a
// movable fly (Blaze p. 11).
double readSide(LockModel& m, double position, int side) {
  const LockModelParams& p = m.params();
  const int passes = p.wheelCount + 1;
  const double low = p.lowContactNum;
  const double high = p.highContactNum;
  const double middle = (low + high) / 2;
  const bool inside = side < 0 ? (position >= low && position < middle)
                               : (position >= middle && position <= high);
  if (inside) {
    dialTo(m, -side, passes, position);
  } else {
    dialTo(m, side, passes, position);
    dialTo(m, -side, 1, middle);
  }
  return readContact(m, side);
}

// Both contact points at `position`; returns the contact region width.
double readWidth(LockModel& m, double position) {
  const double low = readSide(m, position, -1);
  return readSide(m, position, 1) - low;
}

TEST(LockModel, DefaultsAreValid) {
  EXPECT_TRUE(sim::validLockParams(LockModelParams()));
  EXPECT_TRUE(sim::validLockParams(sim::sparrowsManualExample()));
}

TEST(LockModel, RejectsValuesItCannotRun) {
  LockModelParams p;
  p.wheelCount = 0;
  EXPECT_FALSE(sim::validLockParams(p));
  p = LockModelParams();
  p.indicationNum = p.toleranceNum - 0.1;
  EXPECT_FALSE(sim::validLockParams(p));
  p = LockModelParams();
  p.openDir = 0;
  EXPECT_FALSE(sim::validLockParams(p));
  p = LockModelParams();
  p.highSideShare = 1.5;
  EXPECT_FALSE(sim::validLockParams(p));
}

TEST(LockModel, DialingTheCombinationOpensIt) {
  LockModel m{LockModelParams()};
  EXPECT_TRUE(dialCombination(m, {35, 80, 53}));
  EXPECT_TRUE(m.gatesAligned());
  EXPECT_NEAR(m.wheelNum(1), 35, 1e-9);
  EXPECT_NEAR(m.wheelNum(2), 80, 1e-9);
  EXPECT_NEAR(m.wheelNum(3), 53, 1e-9);
}

TEST(LockModel, OpensFromAnyStartingState) {
  for (int start = 0; start < 100; start += 7) {
    LockModelParams p;
    p.startDialDeg = start * 3.6 + 1000;
    p.wheels[0].startNum = start;
    p.wheels[1].startNum = 99 - start;
    p.wheels[2].startNum = (start * 3) % 100;
    LockModel m{p};
    EXPECT_TRUE(dialCombination(m, {35, 80, 53})) << start;
  }
}

TEST(LockModel, AWrongNumberDoesNotOpen) {
  const std::vector<std::vector<double>> wrong = {
      {38, 80, 53}, {35, 77, 53}, {35, 80, 56}, {53, 80, 35}};
  for (const auto& combo : wrong) {
    LockModel m{LockModelParams()};
    EXPECT_FALSE(dialCombination(m, combo)) << combo[0] << combo[1] << combo[2];
    EXPECT_FALSE(m.gatesAligned());
  }
}

TEST(LockModel, OpensWithinTheDialingTolerance) {
  // UL Group 2: up to +-1.25 numbers (Blaze p. 6), the default tolerance.
  for (double off : {-1.25, -1.0, 0.5, 1.25}) {
    LockModel m{LockModelParams()};
    EXPECT_TRUE(dialCombination(m, {35, 80 + off, 53})) << off;
  }
  for (double off : {-1.5, 1.5}) {
    LockModel m{LockModelParams()};
    EXPECT_FALSE(dialCombination(m, {35, 80 + off, 53})) << off;
  }
}

TEST(LockModel, ReversingLeavesTheWheelsUntilOneFullTurn) {
  LockModel m{LockModelParams()};
  dialTo(m, 1, 4, 20);
  ASSERT_EQ(m.carriedWheels(), 3);
  // Lost motion: the cam turns alone for one full turn after a reversal.
  (void)turnNumbers(m, -1, 99.5);
  EXPECT_EQ(m.carriedWheels(), 0);
  EXPECT_NEAR(m.wheelNum(3), 20, 1e-9);
  (void)turnNumbers(m, -1, 1.0);
  EXPECT_EQ(m.carriedWheels(), 1);
  EXPECT_NEAR(m.wheelNum(3), 19.5, 1e-9);
  EXPECT_NEAR(m.wheelNum(2), 20, 1e-9);
}

TEST(LockModel, TheWheelCountShowsAsTorqueSteps) {
  // Phase 3: start opposite the contact region, turn 6 times one way and
  // count the steps in running torque.
  LockModel m{LockModelParams()};
  dialTo(m, -1, 4, 60);
  std::vector<double> levels;
  double last = NAN;
  for (int i = 0; i < 6 * 360; ++i) {
    const double t = m.turnTo(m.dialDeg() + 1.0);
    // Steps larger than the contact rise (slope x ramp = 3.3 mN.m).
    if (isnan(last) || fabs(t - last) > 10) levels.push_back(t);
    last = t;
  }
  // Cam alone, then each wheel added.
  ASSERT_EQ(levels.size(), 4u);
  EXPECT_NEAR(levels[0], 30, 0.01);
  EXPECT_NEAR(levels[3], 150, 0.01);
  int steps = 0;
  for (size_t i = 1; i < levels.size(); ++i) {
    if (levels[i] - levels[i - 1] > 10) ++steps;
  }
  EXPECT_EQ(steps, 3);
}

TEST(LockModel, TheContactRegionIsNarrowestAtAGate) {
  // Phase 4, Mapping: 40 positions 2.5 apart with all wheels parked on each.
  LockModel m{LockModelParams()};
  double narrowest = 1e9;
  double lowPoint = NAN;
  double widest = 0;
  for (int i = 0; i < 40; ++i) {
    const double position = i * 2.5;
    const double width = readWidth(m, position);
    if (width < narrowest) {
      narrowest = width;
      lowPoint = position;
    }
    widest = fmax(widest, width);
  }
  // The highest wheel, wheel 3, has its gate at 53.
  EXPECT_NEAR(lowPoint, 53, 1.25);
  EXPECT_NEAR(widest, 7.0, 0.05);
  // Blaze's Figure 16: 0.75 number narrower at the low point.
  EXPECT_NEAR(widest - narrowest, 0.75, 0.05);
}

TEST(LockModel, BothContactPointsMoveInAtTheGate) {
  LockModel m{LockModelParams()};
  dialTo(m, 1, 4, 30);
  const double lowHigh = m.lowContactNum();
  const double highHigh = m.highContactNum();
  dialTo(m, 1, 4, 53);
  // Blaze's Figure 16: the high side moves 0.5, the low side 0.25.
  EXPECT_NEAR(m.lowContactNum() - lowHigh, 0.25, 1e-9);
  EXPECT_NEAR(highHigh - m.highContactNum(), 0.5, 1e-9);
}

TEST(LockModel, AReadingFindsTheContactPointTheModelReports) {
  LockModel m{LockModelParams()};
  dialTo(m, 1, 4, 53);
  dialTo(m, -1, 1, 9);
  const double expected = m.lowContactNum();
  EXPECT_NEAR(readContact(m, -1), expected, 0.01);
}

TEST(LockModel, TheContactRiseHasTheSetSlopeAndEnds) {
  LockModel m{LockModelParams()};
  dialTo(m, 1, 4, 30);
  dialTo(m, -1, 1, 9);
  const double contactDeg = m.dialDeg() - (9 - m.lowContactNum()) * 3.6;
  const double drag = m.turnTo(contactDeg + 0.5);
  EXPECT_NEAR(drag, -30, 1e-9);
  EXPECT_NEAR(m.turnTo(contactDeg - 2.0), -30 - 0.55 * 2.0, 1e-9);
  // Past the ramp the nose is back on the cam's rim.
  EXPECT_NEAR(m.turnTo(contactDeg - 6.5), -30, 1e-9);
}

TEST(LockModel, WheelIdentificationFindsTheWheelThatOwnsTheGate) {
  // Phase 6: the low point on two wheels and a distant number on the third.
  // Only moving the highest wheel off it widens the contact region.
  const double wide = 7.0;
  const double narrow = 6.25;
  const struct {
    std::vector<double> combo;
    double width;
  } cases[] = {
      {{90, 53, 53}, narrow}, {{53, 90, 53}, narrow}, {{53, 53, 90}, wide}};
  for (const auto& c : cases) {
    LockModel m{LockModelParams()};
    for (int k = 0; k < 3; ++k) {
      const int dir = (k % 2 == 0) ? 1 : -1;
      dialTo(m, dir, 4 - k, c.combo[static_cast<size_t>(k)]);
    }
    EXPECT_NEAR(m.highContactNum() - m.lowContactNum(), c.width, 1e-9)
        << c.combo[0] << " " << c.combo[1] << " " << c.combo[2];
  }
}

TEST(LockModel, AFixedFlyShiftsTheNumberDialedTheOtherWay) {
  LockModelParams p;
  p.flyOffsetNum = 1.0;
  LockModel m{p};
  // Carried positive: on the number dialed.
  dialTo(m, 1, 4, 40);
  EXPECT_NEAR(m.wheelNum(1), 40, 1e-9);
  // Carried negative: one number lower for each pin and fly between the
  // wheel and the cam (Blaze p. 28, note 9).
  dialTo(m, -1, 4, 40);
  EXPECT_NEAR(m.wheelNum(3), 39, 1e-9);
  EXPECT_NEAR(m.wheelNum(2), 38, 1e-9);
  EXPECT_NEAR(m.wheelNum(1), 37, 1e-9);
  // A movable fly parks on the same number from either side.
  LockModel movable{LockModelParams()};
  dialTo(movable, -1, 4, 40);
  EXPECT_NEAR(movable.wheelNum(1), 40, 1e-9);
}

TEST(LockModel, TheSparrowsExampleOpensOnTwoNumbers) {
  // Lever #1 opens on two numbers (manual p. 6): wheel 1 never holds the
  // fence, so any first number opens with 25 and 82.
  for (double first : {0.0, 47.0, 90.0}) {
    LockModel m{sim::sparrowsManualExample()};
    EXPECT_TRUE(dialCombination(m, {first, 25, 82})) << first;
  }
  LockModel m{sim::sparrowsManualExample()};
  EXPECT_FALSE(dialCombination(m, {0, 30, 82}));
}

TEST(LockModel, TheSparrowsExampleNarrowsByTwoNumbersAtItsGate) {
  // Manual p. 5: 31 and 41 move in to about 32 and 40 at 82.
  LockModel m{sim::sparrowsManualExample()};
  EXPECT_NEAR(readWidth(m, 50), 10.0, 0.05);
  EXPECT_NEAR(readWidth(m, 82.5), 8.0, 0.05);
}

TEST(LockModel, PeekDoesNotMoveAnything) {
  LockModel m{LockModelParams()};
  dialTo(m, 1, 4, 20);
  const double deg = m.dialDeg();
  const double before = m.wheelNum(3);
  (void)m.peekTorque(deg - 400);
  EXPECT_EQ(m.dialDeg(), deg);
  EXPECT_EQ(m.wheelNum(3), before);
  EXPECT_EQ(m.peekTorque(deg - 1), m.turnTo(deg - 1));
}

TEST(LockModel, DragHoldsAtRestAndRelaxesWhenReleased) {
  LockModel m{LockModelParams()};
  EXPECT_EQ(m.torqueMnm(), 0);
  dialTo(m, 1, 4, 70);
  EXPECT_NEAR(m.turnTo(m.dialDeg()), 150, 1e-9);
  m.relax();
  EXPECT_EQ(m.torqueMnm(), 0);
}

TEST(LockModel, TheHardStopIsWhereTheBoltEnds) {
  LockModel m{LockModelParams()};
  ASSERT_TRUE(dialCombination(m, {35, 80, 53}));
  // The final turn ends one bolt travel past the open-side contact point,
  // plus the travel into the hard stop that reaches the stall torque:
  // drag 30 + 0.55 x 20 = 41 mN.m, then 200 mN.m per degree.
  const double intoStopDeg = (kStallMnm - 41) / 200;
  const double stopNum = m.lowContactNum() - (20 + intoStopDeg) / 3.6;
  EXPECT_NEAR(m.dialNum(), stopNum, 0.01);
}

}  // namespace

namespace {

// The nose seats in the cam gate only when the gate comes under it, so the
// final turn must reach the contact region before the bolt retracts (Blaze
// pp. 9-10). A last number far from the contact region on the opening side
// must still open there, not where the final turn starts. The last numbers
// lie 5.6 to 50 numbers past the open-side contact point, where an earlier
// version stopped at once, and close enough to the stop that the final turn
// stays under one full turn.
TEST(LockModel, TheFinalTurnReachesTheContactRegionBeforeTheBoltRetracts) {
  LockModelParams p;
  p.wheels[1].gateNum = 53;
  p.wheels[2].gateNum = 80;
  for (double last : {60.0, 80.0, 95.0}) {
    p.wheels[2].gateNum = last;
    LockModel m{p};
    dialTo(m, 1, 4, 35);
    dialTo(m, -1, 3, 53);
    dialTo(m, 1, 2, last);
    ASSERT_TRUE(m.gatesAligned());
    EXPECT_FALSE(m.noseSeated());
    // The first steps of the final turn meet only the cam's drag.
    EXPECT_NEAR(m.turnTo(m.dialDeg() - 1.0), -30, 1e-9) << last;
    EXPECT_TRUE(turnNumbers(m, -1, 100, kFineDeg, kStallMnm) > kStallMnm);
    const double intoStopDeg = (kStallMnm - 41) / 200;
    const double stopNum = m.lowContactNum() - (20 + intoStopDeg) / 3.6;
    EXPECT_NEAR(m.dialNum(), stopNum, 0.01) << last;
    EXPECT_TRUE(m.noseSeated());
  }
}

// Turning back out over the other wall lifts the nose out again; the next
// final turn must reach the contact region again.
TEST(LockModel, TurningBackOutLiftsTheNose) {
  LockModel m{LockModelParams()};
  ASSERT_TRUE(dialCombination(m, {35, 80, 53}));
  ASSERT_TRUE(m.noseSeated());
  (void)turnNumbers(m, 1, 10, kFineDeg);
  EXPECT_FALSE(m.noseSeated());
  EXPECT_TRUE(m.gatesAligned());
}

}  // namespace
