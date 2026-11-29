// Mapping and Narrowing on the simulated robot: phases 4 and 5 of a run,
// carried out by the state machine on the wheel-pack model with the
// simulator's load cell noise (docs/firmware/lock-simulator.md).
#include <gtest/gtest.h>

#include <string>
#include <vector>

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

// The contact region widths of one phase, by position.
std::vector<double> widths(Rig& r, int phase) {
  std::vector<double> w;
  JsonDocument d;
  for (const std::string& line : r.w().capture.lines) {
    if (line.find("\"code\":\"position\"") == std::string::npos ||
        deserializeJson(d, line) != DeserializationError::Ok ||
        d["ph"] != phase) {
      continue;
    }
    w.push_back(d["right"].as<double>() - d["left"].as<double>());
  }
  return w;
}

TEST(MappingRun, ARunFindsTheGateOfTheWheelTheFenceRestsOn) {
  // The model: the fence rests on wheel 3, whose gate is at 53. With the
  // gate under the fence the contact region is 6.25 numbers wide, 7
  // elsewhere. About 19 minutes of dialing at 1 rev/s and 1 number/s with
  // one kept reading a side after its locating reading.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  r.w().capture.lines.clear();
  r.w().capture.wireSamples = false;
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  // To the end of the Narrowing; no host needed.
  ASSERT_TRUE(r.runUntilEvent("low_point", 1200000));
  ASSERT_TRUE(r.runUntilEvent("low_point", 1200000));
  EXPECT_EQ(r.count("evt", "fault"), 0);

  const std::vector<double> map = widths(r, safecracker::kPhaseMapping);
  ASSERT_EQ(map.size(), 40U);
  for (int i = 0; i < 40; ++i) {
    const bool gate = i == 21 || i == 22;  // 52.5 and 55
    EXPECT_NEAR(map[i], gate ? 6.25 : 7.0, 0.125) << "position " << i * 2.5;
  }
  const std::vector<double> narrow = widths(r, safecracker::kPhaseNarrowing);
  ASSERT_EQ(narrow.size(), 11U);
  for (int i = 0; i < 11; ++i) {
    const bool gate = i >= 2 && i <= 6;  // 51 to 55 of 49 to 59
    EXPECT_NEAR(narrow[i], gate ? 6.25 : 7.0, 0.125) << "position " << 49 + i;
  }

  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "low_point", d));
  EXPECT_EQ(d["ph"], 5);
  EXPECT_EQ(d["n"], 53);
  EXPECT_NEAR(d["w"].as<double>(), 6.25, 0.125);
  EXPECT_NEAR(d["high"].as<double>(), 7.0, 0.125);
  EXPECT_EQ(r.count("evt", "low_point"), 2);
  // The positions took the three free-running lines in turn, and each side
  // of each position had its locating reading: 52 positions, 2 sides, the
  // locating reading and the one that is kept.
  int line[3] = {0, 0, 0}, locating = 0;
  for (const std::string& text : r.w().capture.lines) {
    if (deserializeJson(d, text) != DeserializationError::Ok ||
        d["code"] != "reading")
      continue;
    EXPECT_EQ(d["fit"], "ok") << text;
    const int bo = d["bo"] | 0;
    ASSERT_TRUE(bo == 3 || bo == 5 || bo == 8) << text;
    ++line[bo == 3 ? 0 : (bo == 5 ? 1 : 2)];
    locating += (d["loc"] | false) ? 1 : 0;
  }
  EXPECT_EQ(locating, 104);
  EXPECT_EQ(line[0],
            4 * (14 + 4));  // Mapping 0, 3, .. 39; Narrowing 0, 3, 6, 9
  EXPECT_EQ(line[1], 4 * (1 + 13 + 4));  // phase 2 as well
  EXPECT_EQ(line[2], 4 * (13 + 3));
  // The wheels are where the last position put them, on 59.
  for (int k = 1; k <= 3; ++k) {
    EXPECT_NEAR(r.w().wheelPack->wheelNum(k), 59.0, 0.05) << "wheel " << k;
  }
}

TEST(MappingRun, AHoldInAMappingPositionDoesNotDialTheWheelsAgain) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  // To the third position of the Mapping, 5, then into its first reading.
  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(r.runUntilEvent("position", 200000));  // phase 2, 0 and 2.5
  }
  ASSERT_TRUE(r.runUntilEvent("reading", 200000));
  r.w().runMs(1500);
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 2000));
  const double w1 = r.w().wheelPack->wheelNum(1);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.runUntilEvent("position", 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["ph"], 4);
  EXPECT_EQ(d["pos"], 5);
  EXPECT_NEAR(d["right"].as<double>() - d["left"].as<double>(), 7.0, 0.125);
  // The wheels were not dialed again: wheel 1 is where the hold found it.
  EXPECT_NEAR(r.w().wheelPack->wheelNum(1), w1, 0.01);
  EXPECT_NEAR(w1, 5.0, 0.05);
  EXPECT_EQ(r.count("evt", "position"), 4);
}

TEST(MappingRun, ALockWithNoLowPointHoldsAndResumeMapsAgain) {
  // The simulator's plain lock has one contact region whatever is dialed:
  // contact points at 10 and 20. No position stands out from the scatter of
  // the forty widths.
  Rig r;
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  r.w().capture.lines.clear();
  r.w().capture.wireSamples = false;
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Held, 2400000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "no_low_point");
  ASSERT_TRUE(r.last("evt", "low_point", d));
  EXPECT_EQ(d["ph"], 4);
  EXPECT_TRUE(d["n"].isNull());
  EXPECT_NEAR(d["high"].as<double>(), 10.0, 0.125);
  EXPECT_NEAR(d["w"].as<double>(), 10.0, 0.125);
  EXPECT_EQ(widths(r, safecracker::kPhaseMapping).size(), 40U);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  // Resume: the Mapping starts again from its first position.
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.runUntilEvent("position", 200000));
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_EQ(d["ph"], 4);
  EXPECT_EQ(d["pos"], 0);
}

}  // namespace
