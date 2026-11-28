// The wheel count from the running torque of six turns (wheel_count.h).
#include "safecracker/wheel_count.h"

#include <gtest/gtest.h>

namespace {

using safecracker::kCountTurns;
using safecracker::WheelCount;
using safecracker::WheelCountResult;

constexpr int32_t kTare = 500000;
constexpr int32_t kPerMnm = 1000;  // load cell counts for 1 mN.m
constexpr int32_t kMinRise = 2 * kPerMnm;
constexpr int32_t kTurn = 360000;

// Six turns of a lock whose drive cam alone takes 30 mN.m. Each entry of
// `pickupMdeg` is the travel at which one more wheel is picked up, and each
// wheel adds `riseMnm`. Two samples in every hundredth of a turn.
struct Turns {
  explicit Turns(int wheels) {
    for (int i = 0; i < wheels; ++i) {
      pickupMdeg[i] = (i + 1) * kTurn;
    }
    n = wheels;
  }
  // Drag ripple, the same at one dial angle in every turn.
  int32_t ripple(int32_t travelMdeg) const {
    const int b = (travelMdeg % kTurn) / (kTurn / 4);
    return rippleMnm * kPerMnm * (b % 2 == 0 ? 1 : -1);
  }
  int32_t load(int32_t travelMdeg) const {
    int32_t mnm = 30;
    for (int i = 0; i < n; ++i) {
      mnm += travelMdeg >= pickupMdeg[i] ? riseMnm : 0;
    }
    return sign * (mnm * kPerMnm + ripple(travelMdeg));
  }
  WheelCountResult count(int32_t toMdeg = kCountTurns * kTurn + kTurn / 4) {
    WheelCount c;
    c.begin(kTare, kMinRise);
    for (int32_t t = fromMdeg; t < toMdeg; t += 1800) {
      c.sample(t, kTare + load(t));
    }
    return c.result();
  }

  int n = 0;
  int32_t pickupMdeg[8] = {};
  int riseMnm = 40;
  int rippleMnm = 0;
  int sign = 1;
  int32_t fromMdeg = 1000;  // the reversal zone is left out
};

TEST(WheelCount, ThreeWheelsShowAsThreeRisesAndLevelTurnsAfter) {
  // S&G: contact "on the 1st three turns of the dial", and "The fourth turn
  // of the dial will reveal nothing" (guide p. 11).
  Turns t(3);
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  const int mnm[kCountTurns] = {30, 70, 110, 150, 150, 150};
  for (int i = 0; i < kCountTurns; ++i) {
    EXPECT_EQ(r.level[i], mnm[i] * kPerMnm) << "turn " << i + 1;
  }
}

TEST(WheelCount, EachPickupIsLocatedAtTheParkedNumber) {
  Turns t(3);
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  for (int i = 0; i < 3; ++i) {
    EXPECT_TRUE(r.pickupFound[i]) << i;
    EXPECT_EQ(r.pickupCturn[i], 0) << i;
  }
}

TEST(WheelCount, TwoAndFourWheelsAreCounted) {
  Turns two(2);
  WheelCountResult r = two.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 2);
  // Four wheels leave one turn with no new pickup: S&G's "another
  // revolution of the dial to be sure".
  Turns four(4);
  r = four.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 4);
  EXPECT_EQ(r.level[4], 190 * kPerMnm);
  EXPECT_EQ(r.level[5], 190 * kPerMnm);
}

TEST(WheelCount, TheLoadCanFallBelowTheTareValue) {
  // The other way round the dial the load cell reads below its tare value.
  Turns t(3);
  t.sign = -1;
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  EXPECT_EQ(r.level[0], 30 * kPerMnm);
  EXPECT_EQ(r.level[5], 150 * kPerMnm);
  EXPECT_EQ(r.pickupCturn[2], 0);
}

TEST(WheelCount, FiveRisesAreMoreThanSixTurnsCanConfirm) {
  Turns t(5);
  const WheelCountResult r = t.count();
  EXPECT_FALSE(r.clear);
  EXPECT_EQ(r.wheels, 0);
  EXPECT_EQ(r.level[5], 230 * kPerMnm);  // the turn means are still reported
}

TEST(WheelCount, NoRiseOrOneRiseIsNotAClearCount) {
  Turns none(0);
  EXPECT_FALSE(none.count().clear);
  Turns one(1);
  EXPECT_FALSE(one.count().clear);
}

TEST(WheelCount, ARiseAfterALevelTurnIsNotAClearCount) {
  // A pickup that is missing on the third turn and comes on the fourth.
  Turns t(3);
  t.pickupMdeg[2] = 4 * kTurn;
  EXPECT_FALSE(t.count().clear);
}

TEST(WheelCount, AFallIsNotAClearCount) {
  // Three rises, then the load drops by 80 mN.m on the fifth turn.
  Turns t(3);
  WheelCount c;
  c.begin(kTare, kMinRise);
  for (int32_t x = 1000; x < kCountTurns * kTurn; x += 1800) {
    const int32_t fall = x >= 4 * kTurn ? 80 * kPerMnm : 0;
    c.sample(x, kTare + t.load(x) - fall);
  }
  const WheelCountResult r = c.result();
  EXPECT_FALSE(r.clear);
  EXPECT_EQ(r.level[4], 70 * kPerMnm);
}

TEST(WheelCount, ARiseCountsFromTheSmallestRiseUp) {
  Turns t(3);
  t.riseMnm = 2;  // the smallest rise, 2 mN.m
  WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  t.riseMnm = 1;
  r = t.count();
  EXPECT_FALSE(r.clear);  // every turn is level: no wheel was counted
}

TEST(WheelCount, FixedFlysAreCountedAndTheirEarlyPickupsLocated) {
  // S&G reads a pickup "ten to twelve numbers before" as a fly that does
  // not move (guide p. 11). With every fly fixed each pickup comes 10
  // hundredths of a turn earlier than the one before.
  Turns t(3);
  for (int i = 0; i < 3; ++i) {
    t.pickupMdeg[i] = (i + 1) * (kTurn - 36000);
  }
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  EXPECT_EQ(r.pickupCturn[0], -10);
  EXPECT_EQ(r.pickupCturn[1], -20);
  EXPECT_EQ(r.pickupCturn[2], -30);
}

TEST(WheelCount, HealthyPickupsALittleAfterTheParkedNumberAreLocated) {
  // S&G's example: parked at 60, contact "at 60 1/2, 61 and 61 1/2".
  Turns t(3);
  for (int i = 0; i < 3; ++i) {
    t.pickupMdeg[i] = (i + 1) * kTurn + (i + 1) * 1800;
  }
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.pickupCturn[0], 0);  // 60 1/2 lies in the hundredth from 60
  EXPECT_EQ(r.pickupCturn[1], 1);
  EXPECT_EQ(r.pickupCturn[2], 1);
}

TEST(WheelCount, DragRippleLargerThanARiseDoesNotMoveThePickups) {
  // A ripple of 30 mN.m either way on a rise of 40: without the last turn
  // as the reference, the first crossing of the half level would come a
  // quarter turn early.
  Turns t(3);
  t.rippleMnm = 30;
  const WheelCountResult r = t.count();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  for (int i = 0; i < 3; ++i) {
    EXPECT_TRUE(r.pickupFound[i]) << i;
    EXPECT_EQ(r.pickupCturn[i], 0) << i;
  }
  EXPECT_EQ(r.level[0], 30 * kPerMnm);  // the ripple cancels in a whole turn
}

TEST(WheelCount, TurnsCutShortGiveNoCount) {
  Turns t(3);
  const WheelCountResult r = t.count(4 * kTurn);
  EXPECT_FALSE(r.clear);
  EXPECT_EQ(r.wheels, 0);
}

TEST(WheelCount, SamplesPastTheSixTurnsAreIgnored) {
  // The dial slows down in the quarter turn after the six; a load there
  // changes nothing.
  Turns t(3);
  WheelCount c;
  c.begin(kTare, kMinRise);
  for (int32_t x = 1000; x < kCountTurns * kTurn; x += 1800) {
    c.sample(x, kTare + t.load(x));
  }
  c.sample(kCountTurns * kTurn + 5000, kTare + 900 * kPerMnm);
  const WheelCountResult r = c.result();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.level[5], 150 * kPerMnm);
}

TEST(WheelCount, HundredthsWithNoSampleAreLeftOut) {
  // One sample every 2.5 hundredths of a turn: most hundredths are empty.
  Turns t(3);
  WheelCount c;
  c.begin(kTare, kMinRise);
  for (int32_t x = 1000; x < kCountTurns * kTurn; x += 9000) {
    c.sample(x, kTare + t.load(x));
  }
  const WheelCountResult r = c.result();
  ASSERT_TRUE(r.clear);
  EXPECT_EQ(r.wheels, 3);
  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(r.pickupFound[i]) << i;
    EXPECT_LE(r.pickupCturn[i], 2) << i;
    EXPECT_GE(r.pickupCturn[i], 0) << i;
  }
}

TEST(WheelCount, ASecondCountStartsFromNothing) {
  Turns four(4);
  Turns three(3);
  WheelCount c;
  c.begin(kTare, kMinRise);
  for (int32_t x = 1000; x < kCountTurns * kTurn; x += 1800) {
    c.sample(x, kTare + four.load(x));
  }
  EXPECT_EQ(c.result().wheels, 4);
  c.begin(kTare, kMinRise);
  for (int32_t x = 1000; x < kCountTurns * kTurn; x += 1800) {
    c.sample(x, kTare + three.load(x));
  }
  EXPECT_EQ(c.result().wheels, 3);
}

}  // namespace
