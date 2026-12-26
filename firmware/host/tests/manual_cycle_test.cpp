// Manual cycles on the simulated robot: one trial combination, one position
// or the wheel count, run on their own in Execute in Manual mode with the
// moves a run makes for them (docs/firmware-architecture.md, "Manual
// cycles"). The lock is the wheel-pack model: combination 35-80-53, the fence
// on wheel 3, contact region 5.5 to 12.5 (docs/firmware/lock-simulator.md).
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

// Execute in Manual mode with the dial position set and the run settings of
// the wheel-pack model. A watch zone of 21 numbers keeps the Final turn
// short; the model's hard stop is at 2.1.
void toManual(Rig& r) {
  r.toIdle();
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_past_mnum\",\"v\":8000"));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  r.w().capture.lines.clear();
}

// Runs with the host's heartbeat until the cycle's closing event, at most
// `maxMs`. Returns its `end`, or "" when none came.
std::string runCycle(Rig& r, int maxMs) {
  JsonDocument d;
  size_t seen = r.w().capture.lines.size();
  for (int i = 0; i < maxMs; ++i) {
    if (i % 125 == 0) r.w().send("{\"t\":\"ping\",\"n\":1}");
    r.w().step();
    for (; seen < r.w().capture.lines.size(); ++seen) {
      const std::string& line = r.w().capture.lines[seen];
      if (line.find("\"code\":\"cycle\"") != std::string::npos &&
          deserializeJson(d, line) == DeserializationError::Ok) {
        return d["end"].as<std::string>();
      }
    }
  }
  return "";
}

TEST(ManualCycle, TryDialsTheCombinationAndStopsAtTheHardStop) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"try\",\"n\":[35,80,53]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["ph"], safecracker::kPhaseManual);
  EXPECT_EQ(d["n"][0], 35);
  EXPECT_EQ(d["n"][1], 80);
  EXPECT_EQ(d["n"][2], 53);
  EXPECT_EQ(d["opened"], true);
  EXPECT_NEAR(d["stop"].as<double>(), 2.1, 0.5);
  EXPECT_TRUE(r.w().wheelPack->gatesAligned());
  ASSERT_TRUE(r.last("evt", "cycle", d));
  EXPECT_EQ(d["op"], "try");
  // The session goes on: the driver stays on at the stop, in Execute.
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.count("evt", "fault"), 0);
}

TEST(ManualCycle, AWrongCombinationReportsNoStopAndItsHighestRise) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"try\",\"n\":[10,20,30]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], false);
  EXPECT_TRUE(d["peak_unm"].is<int>());
  // Only the one combination: no position, no wheel count.
  EXPECT_EQ(r.count("evt", "trial"), 1);
  EXPECT_EQ(r.count("evt", "position"), 0);
  EXPECT_EQ(r.m().state(), State::Execute);
}

TEST(ManualCycle, APositionReadsBothContactPointsWithTheWheelsParked) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  // Every wheel on 50: a Mapping position away from the gate, 7 numbers
  // wide on the model.
  ASSERT_TRUE(r.cmd("\"op\":\"position\",\"n\":[50,50,50]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["ph"], safecracker::kPhaseManual);
  EXPECT_EQ(d["pos"], 50);
  EXPECT_NEAR(d["left"].as<double>(), 5.5, 0.125);
  EXPECT_NEAR(d["right"].as<double>(), 12.5, 0.125);
  for (int k = 1; k <= 3; ++k) {
    EXPECT_NEAR(r.w().wheelPack->wheelNum(k), 50.0, 0.05) << "wheel " << k;
  }
  ASSERT_TRUE(r.last("evt", "cycle", d));
  EXPECT_EQ(d["op"], "position");
}

TEST(ManualCycle, APositionWithTheFenceWheelOnItsGateReadsNarrower) {
  // Wheel 3 on its gate, the others elsewhere: a test combination as phase 6
  // dials one. The contact region is 6.25 numbers wide with the gate under
  // the fence.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"position\",\"n\":[30,70,53]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_NEAR(d["right"].as<double>() - d["left"].as<double>(), 6.25, 0.125);
  EXPECT_EQ(d["n"][2], 53);
  EXPECT_NEAR(r.w().wheelPack->wheelNum(3), 53.0, 0.05);
}

TEST(ManualCycle, ALastWheelInTheReadingsWayGoesOppositeTheRegion) {
  // A number inside the readings' travel would be pushed by them, so the
  // last wheel goes out of the way, as in a Mapping position (Blaze p. 26).
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"position\",\"n\":[10,10,10]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["n"][0], 10);
  EXPECT_EQ(d["n"][1], 10);
  EXPECT_EQ(d["n"][2], 59);
}

TEST(ManualCycle, TheWheelCountCountsTheWheelPackAndNeverHolds) {
  // With count_wheels 0 and another count in the profile a run holds; a
  // Manual count only reports.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"wheel_count\"")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "wheel_count", d));
  EXPECT_EQ(d["meas"], 3);
  EXPECT_EQ(d["n"], 3);
  EXPECT_EQ(d["at"], 59);
  EXPECT_EQ(r.m().state(), State::Execute);
  ASSERT_TRUE(r.last("evt", "cycle", d));
  EXPECT_EQ(d["op"], "wheel_count");
}

TEST(ManualCycle, AQuietHostStopsTheCycle) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"wheel_count\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("cycle", 3000));  // no ping after the command
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "cycle", d));
  EXPECT_EQ(d["end"], "heartbeat");
  EXPECT_EQ(r.count("evt", "wheel_count"), 0);
  EXPECT_EQ(r.m().state(), State::Execute);
  // The robot takes a manual command again.
  r.w().send("{\"t\":\"ping\",\"n\":1}");
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":20,\"dir\":0,\"turns\":0"))
      << r.lastWhy;
}

TEST(ManualCycle, StopEndsTheCycle) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"position\",\"n\":[50,50,50]")) << r.lastWhy;
  r.keepAlive(1000);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  EXPECT_EQ(runCycle(r, 2000), "stopped");
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  EXPECT_EQ(r.count("evt", "position"), 0);
}

TEST(ManualCycle, OtherManualCommandsAreBusyDuringACycle) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"try\",\"n\":[35,80,53]")) << r.lastWhy;
  r.keepAlive(200);
  EXPECT_FALSE(r.cmd("\"op\":\"goto\",\"to\":20,\"dir\":0,\"turns\":0"));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"wheel_count\""));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"dial\",\"n\":0"));
  EXPECT_EQ(r.lastWhy, "busy");
}

// The DIAG wire check writes driver registers, so it waits for the whole
// cycle, as the other Manual commands do, not only for the move under way.
// It is asked at once and then every 50 ms: often enough to meet the passes
// between the cycle's moves, and seldom enough that the stored command
// lines do not fill the sample ring.
TEST(ManualCycle, TheDiagWireSwitchWaitsForTheWholeCycle) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  ASSERT_TRUE(r.cmd("\"op\":\"try\",\"n\":[35,80,53]")) << r.lastWhy;
  int asked = 0;
  int accepted = 0;
  bool ended = false;
  size_t seen = r.w().capture.lines.size();
  for (int i = 0; i < 200000 && !ended; ++i) {
    if (i % 125 == 0) r.w().send("{\"t\":\"ping\",\"n\":1}");
    if (i % 50 == 0) {
      ++asked;
      if (r.cmd("\"op\":\"diag_test\",\"on\":true")) {
        ++accepted;
      } else {
        EXPECT_EQ(r.lastWhy, "busy");
      }
    }
    r.w().step();
    for (; seen < r.w().capture.lines.size(); ++seen) {
      ended = ended || r.w().capture.lines[seen].find("\"code\":\"cycle\"") !=
                           std::string::npos;
    }
  }
  ASSERT_TRUE(ended);
  EXPECT_GT(asked, 100);
  EXPECT_EQ(accepted, 0);
  ASSERT_EQ(r.m().state(), State::Execute);
  EXPECT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true")) << r.lastWhy;
}

TEST(ManualCycle, TheCommandsAreRefusedWhereTheyCannotRun) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toManual(r);
  EXPECT_FALSE(r.cmd("\"op\":\"try\",\"n\":[35,80]"));
  EXPECT_EQ(r.lastWhy, "trial_wheels");
  EXPECT_FALSE(r.cmd("\"op\":\"position\",\"n\":[35,80,100]"));
  EXPECT_EQ(r.lastWhy, "trial_out_of_range");
  // Production mode: a run's own phases do this.
  Rig q(p);
  q.toProductionIdle();
  EXPECT_FALSE(q.cmd("\"op\":\"wheel_count\""));
  EXPECT_EQ(q.lastWhy, "wrong_state");
}

TEST(ManualCycle, ACycleNeedsTheSettingsAPositionReads) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  r.toIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"grad\",\"v\":100"));
  r.speedProfile();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_FALSE(r.cmd("\"op\":\"wheel_count\""));
  EXPECT_EQ(r.lastWhy, "dial_position_not_set");
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  EXPECT_FALSE(r.cmd("\"op\":\"wheel_count\""));
  EXPECT_EQ(r.lastWhy.rfind("not_set:", 0), 0u) << r.lastWhy;
}

TEST(ManualCycle, ACycleLeavesTheRunsListOfTrialCombinations) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_past_mnum\",\"v\":8000"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"try\",\"n\":[10,20,30]")) << r.lastWhy;
  EXPECT_EQ(runCycle(r, 200000), "complete");
  // Back to a run: it dials the list it had, 35-80-53, and opens.
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"production\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.w().capture.lines.clear();
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["ph"], 1);
  EXPECT_EQ(d["n"][0], 35);
  EXPECT_EQ(d["opened"], true);
}

TEST(ManualCycleProtocol, TheCommandsParse) {
  safecracker::Parser parser;
  safecracker::Message m{};
  const std::string tryLine =
      R"({"t":"cmd","id":1,"op":"try","n":[35,80,53.5]})";
  ASSERT_EQ(parser.parse(tryLine.c_str(), tryLine.size(), m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Try);
  EXPECT_EQ(m.numberCount, 3);
  EXPECT_EQ(m.numbers[2], 53500);
  const std::string pos = R"({"t":"cmd","id":2,"op":"position","n":[1,2]})";
  ASSERT_EQ(parser.parse(pos.c_str(), pos.size(), m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Position);
  const std::string count = R"({"t":"cmd","id":3,"op":"wheel_count"})";
  ASSERT_EQ(parser.parse(count.c_str(), count.size(), m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::WheelCount);
  const std::string bad = R"({"t":"cmd","id":4,"op":"try","n":[1]})";
  EXPECT_EQ(parser.parse(bad.c_str(), bad.size(), m),
            safecracker::ParseResult::BadField);
}

}  // namespace
