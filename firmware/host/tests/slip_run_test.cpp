// The dial slip check on the simulated robot (slip_check.h, Procedure::
// slipped, Machine::procEnd): a run whose contact region moves against the
// angle sensor, as when the dial holder slips on the motor shaft.
#include <gtest/gtest.h>

#include <string>

#include "helpers.h"
#include "safecracker/procedure.h"
#include "safecracker/protocol.h"

namespace {

using safecracker::State;
using test::Rig;

// The plain lock: contact points at 10 and 20 whatever is dialed, so the
// first Mapping ends in the no_low_point hold with the reference set (phase
// 2 and the 40 positions).
void toHeldAfterTheFirstMapping(Rig& r) {
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  r.w().capture.lines.clear();
  r.w().capture.wireSamples = false;
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Held, 2400000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "state", d));
  ASSERT_EQ(d["why"], "no_low_point");
}

TEST(SlipRun, ALockWhoseRegionStaysPutShowsNoSlip) {
  Rig r;
  toHeldAfterTheFirstMapping(r);
  EXPECT_EQ(r.count("evt", "dial_slip"), 0);
  // The second Mapping is checked against the reference: still none.
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 2400000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "no_low_point");
  EXPECT_EQ(r.count("evt", "dial_slip"), 0);
}

TEST(SlipRun, ASlipHoldsClearsTheDialPositionAndRefusesUnhold) {
  Rig r;
  toHeldAfterTheFirstMapping(r);
  // The dial slips half a number toward higher numbers on the holder: the
  // angle sensor on the motor sees nothing, and the contact points read
  // half a number higher.
  r.w().lock.leftContactDeg += 1.8;
  r.w().lock.rightContactDeg += 1.8;
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 2400000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "dial_slip");
  // On the first position after the slip.
  ASSERT_TRUE(r.last("evt", "dial_slip", d));
  EXPECT_EQ(d["ph"], safecracker::kPhaseMapping);
  EXPECT_EQ(d["pos"], 0);
  EXPECT_EQ(d["at"], 41);
  EXPECT_NEAR(d["shift"].as<double>(), 0.5, 0.125);
  EXPECT_NEAR(d["ref"][0].as<double>(), 10.0, 0.125);
  EXPECT_NEAR(d["ref"][1].as<double>(), 20.0, 0.125);
  EXPECT_GT(d["lim"][0].as<double>(), 0.0);
  EXPECT_LT(d["lim"][0].as<double>(), 0.5);
  // The dial position is cleared, named by the slip.
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_TRUE(d["am"].isNull());
  EXPECT_EQ(d["why"], "dial_slip");
  // Unhold waits for Set zero; the run stays held.
  EXPECT_FALSE(r.cmd("\"op\":\"unhold\""));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");
  r.w().runMs(500);
  EXPECT_EQ(r.w().machine.state(), State::Held);
  EXPECT_EQ(r.count("evt", "fault"), 0);
}

}  // namespace
