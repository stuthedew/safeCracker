// The motor's torque against speed, and the rapid speed it allows
// (motor_model.h). The expected speeds are those of the dial speeds document
// and its script, dial-speeds/speed_limits.py.
#include <gtest/gtest.h>

#include "SafecrackerCore.h"

namespace {

using safecracker::fastestSpeedForTorque;
using safecracker::kMotor17Hs19OnTmc2209;
using safecracker::SpeedForTorque;

// "At VM = 11.5 V: fastest speed with torque >= 2x running torque". The
// script steps the speed by 0.01 rev/s, so the two agree within that step.
TEST(MotorModel, GivesTheSpeedsOfTheDialSpeedsDocument) {
  struct Row {
    int64_t runningUnm;
    int32_t mrps;
    int32_t neededMa;
  };
  const Row rows[] = {{85000, 4430, 772},
                      {114000, 3590, 1036},
                      {141000, 2950, 1281},
                      {170000, 2390, 1544}};
  for (const Row& row : rows) {
    const SpeedForTorque f =
        fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 1680, 2 * row.runningUnm);
    EXPECT_TRUE(f.reached) << row.runningUnm;
    EXPECT_NEAR(f.mrps, row.mrps, 11) << row.runningUnm;
    EXPECT_EQ(f.neededMa, row.neededMa) << row.runningUnm;
  }
}

// "At 0.9 A (VREF as shipped), low-speed torque = 0.198 N.m": twice a
// running torque of 0.170 N.m is out of reach. The speed is then the one at
// which the motor still gets 0.9 A, which is the speed for the torque that
// 0.9 A gives.
TEST(MotorModel, ARunCurrentTooLowGivesTheSpeedOfThatCurrent) {
  const SpeedForTorque f =
      fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 900, 340000);
  EXPECT_FALSE(f.reached);
  EXPECT_EQ(f.neededMa, 1544);
  const SpeedForTorque g =
      fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 900, 198000);
  EXPECT_TRUE(g.reached);
  EXPECT_NEAR(f.mrps, g.mrps, 10);
  EXPECT_NEAR(f.mrps, 4004, 5);
}

TEST(MotorModel, AHigherTorqueNeverAllowsAHigherSpeed) {
  int32_t before = INT32_MAX;
  for (int64_t unm = 10000; unm <= 400000; unm += 10000) {
    const SpeedForTorque f =
        fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 1680, unm);
    EXPECT_GT(f.mrps, 0) << unm;
    EXPECT_LE(f.mrps, before) << unm;
    before = f.mrps;
  }
}

// A run current or a torque that is not positive is a setting that is not
// set or a sample at the tare value, so the answer is "none", not a stop.
TEST(MotorModel, HasNoAnswerForAValueThatIsNotPositive) {
  EXPECT_EQ(fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 0, 100000).mrps, 0);
  EXPECT_EQ(fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 900, 0).mrps, 0);
  EXPECT_EQ(fastestSpeedForTorque(kMotor17Hs19OnTmc2209, -1, -1).mrps, 0);
}

// A supply too low to push the current even at standstill.
TEST(MotorModel, HasNoAnswerWhenTheSupplyCannotPushTheCurrent) {
  safecracker::MotorModel m = kMotor17Hs19OnTmc2209;
  m.supplyMv = 3000;
  const SpeedForTorque f = fastestSpeedForTorque(m, 1680, 370000);
  EXPECT_EQ(f.mrps, 0);
  EXPECT_TRUE(f.reached);
}

}  // namespace
