// The wheel count on the simulated robot: phase 3 of a run, carried out by
// the state machine on the wheel-pack model with the simulator's load cell
// noise (docs/firmware/lock-simulator.md).
#include <gtest/gtest.h>

#include <string>

#include "helpers.h"
#include "safecracker/procedure.h"
#include "safecracker/protocol.h"

namespace {

using safecracker::State;
using test::Rig;

sim::LockParams wheelPack() {
  sim::LockParams p;
  p.wheelPack = sim::LockModelParams();
  return p;
}

// Idle in Production mode with the dial position set and the run settings
// of the wheel-pack model: contact region 5.5 to 12.5.
void toRunIdle(Rig& r) {
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
}

// Runs until the run's `wheel_count` event has come.
void toTheCount(Rig& r, JsonDocument& d) {
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  int ms = 0;
  while (ms < 200000 && r.count("evt", "wheel_count") == 0 &&
         r.m().state() != State::Aborted) {
    for (int i = 0; i < 100; ++i) r.w().step();
    ms += 100;
  }
  ASSERT_TRUE(r.last("evt", "wheel_count", d));
}

// The dial's speed in rev/s halfway between two sample sequence numbers.
double speedRps(Rig& r, uint32_t from, uint32_t to) {
  JsonDocument d;
  double a0 = 0;
  double a1 = 0;
  double t0 = 0;
  double t1 = 0;
  const uint32_t mid = from + (to - from) / 2;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok || d["t"] != "d") {
      continue;
    }
    if (d["s"] == mid) {
      a0 = d["am"].as<double>() / 1000.0;
      t0 = d["us"];
    } else if (d["s"] == mid + 80) {
      a1 = d["am"].as<double>() / 1000.0;
      t1 = d["us"];
    }
  }
  return fabs(a1 - a0) / 360.0 / ((t1 - t0) / 1e6);
}

TEST(CountRun, ARunCountsTheThreeWheelsOfTheWheelPack) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  JsonDocument d;
  toTheCount(r, d);
  EXPECT_EQ(d["n"], 3);
  EXPECT_EQ(d["meas"], 3);
  EXPECT_EQ(d["at"], 59);
  // Cam drag 30 mN.m and 40 mN.m for each carried wheel.
  const double mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 150, 150};
  for (int t = 0; t < safecracker::kCountTurns; ++t) {
    EXPECT_NEAR(d["unm"][t].as<double>() / 1000.0, mnm[t], 1.0)
        << "turn " << t + 1;
  }
  // Each pickup as the dial passes the parked number, within S&G's 2
  // numbers (guide p. 11).
  ASSERT_EQ(d["pick"].size(), 3u);
  for (int i = 0; i < 3; ++i) {
    EXPECT_GE(d["pick"][i].as<double>(), 59.0) << i;
    EXPECT_LE(d["pick"][i].as<double>(), 61.0) << i;
  }
  // The event comes as the turns end: all three wheels are carried.
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_EQ(r.w().wheelPack->carriedWheels(), 3);
}

TEST(CountRun, TheSixTurnsRunAtFourTenthsOfATurnASecond) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  JsonDocument d;
  toTheCount(r, d);
  const uint32_t end = d["s"];
  ASSERT_TRUE(r.last("evt", "position", d));
  const uint32_t start = d["s"];
  // The six turns and a quarter take 15.6 s, the larger part of the phase:
  // its middle lies in them.
  EXPECT_NEAR(speedRps(r, end - 1250, end), 0.4, 0.01);
  EXPECT_GT(end - start, 1250u);
}

TEST(CountRun, ASlowerRapidSpeedSlowsTheSixTurns) {
  // A watched travel never runs faster than the lock profile's rapid speed.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"rapid_mrps\",\"v\":200"));
  JsonDocument d;
  toTheCount(r, d);
  EXPECT_EQ(d["meas"], 3);
  const uint32_t end = d["s"];
  EXPECT_NEAR(speedRps(r, end - 2500, end), 0.2, 0.01);
}

TEST(CountRun, AHoldInTheSixTurnsStartsTheCountAgain) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  // Two wheels are carried toward higher numbers: the dial is in the third
  // of the six turns. (The park before them turns toward lower numbers.)
  int ms = 0;
  double before = r.w().wheelPack->dialDeg();
  bool third = false;
  while (ms < 100000 && !third) {
    for (int i = 0; i < 100; ++i) r.w().step();
    ms += 100;
    const double now = r.w().wheelPack->dialDeg();
    third = r.w().wheelPack->carriedWheels() == 2 && now > before + 1.0;
    before = now;
  }
  ASSERT_TRUE(third);
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 2000));
  EXPECT_EQ(r.count("evt", "position"), 1);
  EXPECT_EQ(r.count("evt", "wheel_count"), 0);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.runUntilEvent("wheel_count", 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "wheel_count", d));
  EXPECT_EQ(d["n"], 3);
  EXPECT_EQ(d["meas"], 3);
  EXPECT_EQ(r.count("evt", "wheel_count"), 1);
}

TEST(CountRun, WithCountWheelsOffADifferentCountHoldsTheRun) {
  // The profile says two wheels, the lock has three: "Hold, and ask on the
  // dashboard" (design, user requirement U6).
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"wheels\",\"v\":2"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"count_wheels\",\"v\":0"));
  JsonDocument d;
  toTheCount(r, d);
  EXPECT_EQ(d["n"], 2);
  EXPECT_EQ(d["meas"], 3);
  ASSERT_TRUE(r.w().runUntil(State::Held, 2000));
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "wheel_count");
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  // The run goes on with the profile's two wheels: the first position of
  // the Mapping dials two numbers.
  ASSERT_TRUE(r.runUntilEvent("position", 60000));
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["ph"], 4);
  EXPECT_EQ(d["n"].size(), 2U);
}

// Held with the cause wheel_count: the profile says two wheels, the lock
// has three.
void toTheCountHold(Rig& r) {
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"wheels\",\"v\":2"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"count_wheels\",\"v\":0"));
  JsonDocument d;
  toTheCount(r, d);
  ASSERT_TRUE(r.w().runUntil(State::Held, 2000));
}

TEST(CountRun, UnholdWithTheMeasuredCountGoesOnWithIt) {
  // The dashboard's "Use measured": the answer to "Hold, and ask on the
  // dashboard" (design, U6).
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toTheCountHold(r);
  ASSERT_EQ(r.count("evt", "wheel_count"), 1);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\",\"wheels\":3")) << r.lastWhy;
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "wheel_count", d));
  EXPECT_EQ(d["n"], 3);
  EXPECT_EQ(d["meas"], 3);
  EXPECT_EQ(r.count("evt", "wheel_count"), 2);
  ASSERT_TRUE(r.runUntilEvent("position", 60000));
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["ph"], 4);
  EXPECT_EQ(d["n"].size(), 3U);
  EXPECT_EQ(r.count("evt", "fault"), 0);
}

TEST(CountRun, UnholdWithACountThatIsNotOfferedIsRefusedAndTheHoldStays) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toTheCountHold(r);
  EXPECT_FALSE(r.cmd("\"op\":\"unhold\",\"wheels\":4"));
  EXPECT_EQ(r.lastWhy, "wheels_not_offered");
  r.w().runMs(500);
  EXPECT_EQ(r.m().state(), State::Held);
  EXPECT_EQ(r.count("evt", "wheel_count"), 1);
  // The profile's own count is offered.
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\",\"wheels\":2")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("position", 60000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["n"].size(), 2U);
}

TEST(CountRun, UnholdWithACountIsRefusedInAnyOtherHold) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  // Not held at all.
  EXPECT_FALSE(r.cmd("\"op\":\"unhold\",\"wheels\":3"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  r.w().runMs(2000);
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 2000));
  // Held by the host's command.
  EXPECT_FALSE(r.cmd("\"op\":\"unhold\",\"wheels\":3"));
  EXPECT_EQ(r.lastWhy, "wheels_not_offered");
  EXPECT_EQ(r.m().state(), State::Held);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
}

TEST(CountRun, TheSettingsHaveTheirDefaults) {
  Rig r;
  r.toIdle();
  EXPECT_EQ(r.m().settings().get(safecracker::Key::CountWheels), 1);
  // 2 mN.m, preliminary.
  EXPECT_EQ(r.m().settings().get(safecracker::Key::CountRiseUnm), 2000);
}

}  // namespace
