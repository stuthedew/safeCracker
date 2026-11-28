// A whole run on the simulated robot: phases 2 to 8 carried out by the state
// machine on the wheel-pack model with the simulator's load cell noise
// (docs/firmware/lock-simulator.md), from Start to the open lock.
#include <gtest/gtest.h>

#include <string>

#include "helpers.h"
#include "safecracker/procedure.h"
#include "safecracker/protocol.h"

namespace {

using safecracker::State;
using test::Rig;

TEST(WheelIdRun, ARunFindsTheCombinationAndOpensTheLock) {
  // The model's lock is 35-80-53 (the Sparrows manual's fictional code).
  // Phase 6 finds 53 on wheel 3, phase 7 finds 80 on wheel 2 with wheel 3
  // parked on 53, and phase 8 opens at 35. The run settings are those of
  // the wheel-pack model: contact region 5.5 to 12.5, one kept reading a
  // side.
  sim::LockParams p;
  p.wheelPack = sim::LockModelParams();
  Rig r(p);
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  r.w().capture.lines.clear();
  r.w().capture.wireSamples = false;
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 7200000));  // no host needed
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_EQ(r.count("evt", "reading_rejected"), 0);
  EXPECT_FALSE(r.w().stepper.enabled());

  EXPECT_EQ(r.count("evt", "wheel_id"), 2);
  JsonDocument d;
  bool first = true;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok ||
        d["code"] != "wheel_id") {
      continue;
    }
    // The first gate is tested on all three wheels, the second on the two
    // still unknown.
    EXPECT_EQ(d["n"], first ? 53 : 80) << line;
    EXPECT_EQ(d["wheel"], first ? 3 : 2) << line;
    EXPECT_EQ(d["w"][2].isNull(), !first) << line;
    first = false;
  }
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["ph"], 8);
  EXPECT_TRUE(d["opened"].as<bool>());
  EXPECT_EQ(d["n"][0], 35);
  EXPECT_EQ(d["n"][1], 80);
  EXPECT_EQ(d["n"][2], 53);
  EXPECT_TRUE(r.w().wheelPack->gatesAligned());
}

}  // namespace
