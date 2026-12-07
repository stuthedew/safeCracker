// The stand-in angle sensor: the dial angle from the step count, for a
// robot without an angle sensor (docs/firmware-architecture.md, "Dial angle
// from the step count").
#include <cmath>
#include <map>
#include <string>

#include "helpers.h"

using safecracker::Fault;
using safecracker::State;
using test::Rig;

namespace {

// A robot that starts with the setting angle_src at 1.
struct StepRig : Rig {
  explicit StepRig(const sim::LockParams& p = sim::LockParams()) : Rig(p) {
    w().store.values["angle_src"] = 1;
    // The two settings that compare the angle sensor with the step count.
    w().store.values.erase("step_sign");
    w().store.values.erase("ferr_lim_mdeg");
  }
};

void hello(Rig& r, JsonDocument& d) {
  r.w().capture.lines.clear();
  r.w().send(R"({"t":"hello","proto":2})");
  ASSERT_EQ(deserializeJson(d, r.w().capture.lines[0]),
            DeserializationError::Ok);
  ASSERT_EQ(d["t"], "hello");
}

}  // namespace

TEST(StepAngle, CountsOneTurnOfStepsAndWrapsBothWays) {
  sim::SimStepper stepper;
  safecracker::StepAngle a(stepper, 3200);
  EXPECT_STREQ(a.name(), "steps");
  EXPECT_EQ(a.countsPerRev(), 3200u);
  EXPECT_TRUE(a.fromSteps());
  EXPECT_EQ(a.selfTest(), safecracker::Status::Ok);
  const std::map<int32_t, uint16_t> expect = {
      {0, 0},    {1, 1},     {3199, 3199}, {3200, 0},
      {6401, 1}, {-1, 3199}, {-3200, 0},   {-3201, 3199}};
  for (const auto& [pulses, counts] : expect) {
    stepper.setPosition(pulses);
    uint16_t c = 9999;
    EXPECT_EQ(a.read(c), safecracker::Status::Ok);
    EXPECT_EQ(c, counts) << pulses;
  }
}

TEST(StepAngle, TheAngleSensorIsTheSourceUnlessTheSettingSaysSteps) {
  Rig r;
  r.toIdle();
  JsonDocument d;
  hello(r, d);
  EXPECT_EQ(d["sensors"]["angle"]["name"], "SimAngle");
  EXPECT_TRUE(d["ferr_check"].as<bool>());
  EXPECT_EQ(d["sensors"]["angle"]["lat_us"], 2200);
  EXPECT_FALSE(r.w().angleSource.fromSteps());
}

TEST(StepAngle, AMissingAngleSensorDoesNotSwitchToTheStepCount) {
  Rig r;
  r.w().angle.magnetOk = false;
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.w().runMs(300);
  EXPECT_EQ(r.m().state(), State::Aborted);
  EXPECT_EQ(r.m().fault(), Fault::SelfTest);
  EXPECT_FALSE(r.w().angleSource.fromSteps());
  JsonDocument d;
  hello(r, d);
  EXPECT_EQ(d["sensors"]["angle"]["name"], "SimAngle");
}

TEST(StepAngle, HelloNamesStepsAndReportsTheFollowingErrorCheckAsOff) {
  StepRig r;
  r.toIdle();
  JsonDocument d;
  hello(r, d);
  EXPECT_EQ(d["sensors"]["angle"]["name"], "steps");
  EXPECT_NEAR(d["sensors"]["angle"]["res"].as<double>(), 360.0 / 3200, 1e-6);
  EXPECT_EQ(d["sensors"]["angle"]["lat_us"], 0);
  ASSERT_TRUE(d["ferr_check"].is<bool>());
  EXPECT_FALSE(d["ferr_check"].as<bool>());
}

TEST(StepAngle, TheSelfTestPassesWithNoAngleSensorWhenStepsAreChosen) {
  StepRig r;
  r.w().angle.magnetOk = false;
  r.w().angle.readResult = safecracker::Status::IoError;
  r.toIdle();
  EXPECT_EQ(r.m().fault(), Fault::None);
}

TEST(StepAngle, StartNeedsNoStepSignAndNoFollowingErrorLimit) {
  StepRig r;
  r.toManualExecute();  // Start was accepted without the two settings
  EXPECT_EQ(r.m().state(), State::Execute);

  Rig sensor;  // with the angle sensor both are needed
  sensor.w().store.values.erase("step_sign");
  sensor.toIdle();
  sensor.runSettings();
  EXPECT_FALSE(sensor.cmd("\"op\":\"start\""));
  EXPECT_EQ(sensor.lastWhy, "not_set:step_sign");
}

TEST(StepAngle, AMoveGoesToTheDialNumberAndTheAngleIsTheStepCount) {
  StepRig r;
  r.w().angle.readResult = safecracker::Status::IoError;  // no sensor at all
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":5,\"dir\":1"));
  r.keepAlive(3000);
  EXPECT_EQ(r.m().state(), State::Execute);
  // 5 numbers of 100 are 18 degrees: 160 steps of 3200.
  EXPECT_EQ(r.w().stepper.pulsePosition(), 160);
  EXPECT_NEAR(r.w().angle.dialDeg, 18.0, 0.12);
  JsonDocument d;
  ASSERT_TRUE(r.last("d", nullptr, d));
  EXPECT_NEAR((d["am"].as<double>() / 1000.0), 18.0, 0.001);
}

TEST(StepAngle, AStallDoesNotShowAndTheAngleThenDiffersFromTheDial) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;
  p.stallMnm = 40.0;  // the motor stalls before the torque limit of 60 mN.m
  StepRig r(p);
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":1"));
  r.keepAlive(3000);
  // With the angle sensor this is the fault following_error
  // (Faults.FollowingErrorWhenTheMotorStalls).
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.m().fault(), Fault::None);
  EXPECT_LT(r.w().angle.dialDeg, 100.5);  // the dial stands at the stop
  JsonDocument d;
  ASSERT_TRUE(r.last("d", nullptr, d));
  EXPECT_NEAR((d["am"].as<double>() / 1000.0), 144.0,
              0.001);  // the robot reports 40
}

TEST(StepAngle, TheTorqueLimitStillStopsTheMotor) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;  // the default stall torque is above the limit
  StepRig r(p);
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":1"));
  r.keepAlive(3000);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  EXPECT_EQ(r.m().fault(), Fault::TorqueLimit);
}

TEST(StepAngle, SamplesAfterAReversalAreMarkedForTheDegreeAndThePlay) {
  StepRig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":10,\"dir\":1"));
  r.keepAlive(3000);
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":5,\"dir\":-1"));
  r.keepAlive(3000);
  JsonDocument d;
  double first = NAN, lastMarked = NAN;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok || d["t"] != "d")
      continue;
    if (std::isnan(first)) first = (d["am"].as<double>() / 1000.0);
    if ((d["f"].as<int>() & safecracker::kFlagNotForFit) != 0)
      lastMarked = (d["am"].as<double>() / 1000.0);
  }
  // 1 degree, and the setting rev_play_mdeg at its default of 1.2 degrees.
  EXPECT_NEAR(first - lastMarked, 2.2, 0.2);
}

TEST(StepAngle, TheSettingTakesEffectAtTheNextStartAndSaysSo) {
  Rig r;
  r.toIdle();
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"angle_src\",\"v\":1"));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "restart_needed", d));
  EXPECT_EQ(d["key"], "angle_src");
  EXPECT_FALSE(r.w().angleSource.fromSteps());    // the source it started with
  EXPECT_EQ(r.w().store.values["angle_src"], 1);  // saved for the next start
  // Back at the value in use: nothing waits for a restart.
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"angle_src\",\"v\":0"));
  EXPECT_EQ(r.count("evt", "restart_needed"), 0);
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"angle_src\",\"v\":2"));
  EXPECT_EQ(r.lastWhy, "out_of_range");
}

TEST(StepAngle, ARunFindsBothContactPoints) {
  StepRig r;
  r.w().angle.readResult = safecracker::Status::IoError;  // no sensor at all
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("position", 120000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_NEAR(d["left"].as<double>(), 10.0, 0.125);
  EXPECT_NEAR(d["right"].as<double>(), 20.0, 0.125);
}
