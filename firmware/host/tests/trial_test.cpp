// Trial combinations on the simulated robot: the `trial` commands, the
// Final turn that the state machine carries out for the procedure, and the
// `trial` event. The lock is the wheel-pack model, combination 35-80-53
// (docs/firmware/lock-simulator.md).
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
void toRunIdle(Rig& r, bool shortZone = true) {
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  if (shortZone) {
    // A watch zone of 21 numbers, 16 down to 95, keeps the test short. The
    // model's hard stop is at 2.1.
    ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_past_mnum\",\"v\":8000"));
  }
}

// The highest load in a sample of the run, in mN.m from the tare value.
double peakMnm(Rig& r, const sim::LockParams& p) {
  double peak = 0;
  JsonDocument d;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok || d["t"] != "d") {
      continue;
    }
    const double mnm =
        fabs(d["raw"].as<double>() - p.tareCounts) / p.countsPerMnm;
    peak = mnm > peak ? mnm : peak;
  }
  return peak;
}

TEST(Trial, TheRunDialsTheListAndEndsAtTheHardStopOfTheRightCombination) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[10,20,30]"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 200000));  // no host needed
  EXPECT_EQ(r.count("evt", "trial"), 2);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["ph"], 1);
  EXPECT_EQ(d["n"][0], 35);
  EXPECT_EQ(d["n"][1], 80);
  EXPECT_EQ(d["n"][2], 53);
  EXPECT_EQ(d["opened"], true);
  EXPECT_TRUE(d["peak_unm"].isNull());  // sent only by a turn with no stop
  // Every turn reports how far its baseline lay from the reference tare
  // value: the drive cam's 30 mN.m on the model.
  EXPECT_NEAR(d["base_unm"].as<int>(), 30000, 2000);
  // The bolt's travel ends 20 degrees past the contact point at 7.67.
  EXPECT_NEAR(d["stop"].as<double>(), 2.1, 0.5);
  EXPECT_TRUE(r.w().wheelPack->gatesAligned());
  EXPECT_NEAR(r.w().wheelPack->dialNum(), 2.1, 0.5);
  // The turn ended 135 mN.m above its own baseline of 30 mN.m, the drive
  // cam's running torque: half the room below the torque limit of 300 mN.m.
  // That is 165 mN.m, the highest load of the run.
  const double peak = peakMnm(r, p);
  EXPECT_GT(peak, 164.0);
  EXPECT_LT(peak, 180.0);
  EXPECT_FALSE(r.w().stepper.enabled());
  EXPECT_EQ(r.count("evt", "position"), 0);  // the run ended at the opening
}

TEST(Trial, AListThatDoesNotOpenTheLockLeadsIntoTheContactRegion) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[10,20,30]"));
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("wheel_count", 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], false);
  EXPECT_TRUE(d["stop"].isNull());
  // The turn met no stop and reports its highest rise above its baseline:
  // on the model the nose climbing out of the cam gate, below 40 mN.m on a
  // baseline of 30 mN.m.
  ASSERT_TRUE(d["peak_unm"].is<int>()) << r.w().capture.lines.back();
  EXPECT_GT(d["peak_unm"].as<int>(), 0);
  EXPECT_LT(d["peak_unm"].as<int>(), 10000);
  EXPECT_NEAR(d["base_unm"].as<int>(), 30000, 2000);
  // Phase 2 on the wheel pack: the Reset parks all three wheels opposite
  // the region, and the readings find both contact points.
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_NEAR(d["left"].as<double>(), 5.5, 0.125);
  EXPECT_NEAR(d["right"].as<double>(), 12.5, 0.125);
  // Phase 3 then counted the three wheels and left them carried together.
  ASSERT_TRUE(r.last("evt", "wheel_count", d));
  EXPECT_EQ(d["n"], 3);
  for (int k = 1; k <= 3; ++k) {
    EXPECT_NEAR(r.w().wheelPack->wheelNum(k), r.w().wheelPack->dialNum(), 0.01)
        << "wheel " << k;
  }
  // The highest load was the running torque of all three wheels, 150 mN.m.
  // The watched travel stayed far below its stop rise.
  EXPECT_LT(peakMnm(r, p), 160.0);
}

TEST(Trial, AHoldDuringTheFinalTurnDialsTheCombinationAgain) {
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  // Every gate is set and the dial is turning down into the contact region:
  // the watched part of the Final turn.
  int ms = 0;
  while (ms < 60000 && !(r.w().wheelPack->gatesAligned() &&
                         r.w().wheelPack->dialNum() < 15.5 &&
                         r.w().wheelPack->dialNum() > 13.0)) {
    r.w().step();
    ++ms;
  }
  ASSERT_LT(ms, 60000);
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  EXPECT_EQ(r.count("evt", "trial"), 0);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Complete, 200000));
  EXPECT_EQ(r.count("evt", "trial"), 1);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], true);
}

TEST(Trial, WithNoWatchZoneSettingTheTurnIsWatchedRoundToTheLastNumber) {
  // The watched part starts at 13.5 and goes round to 32, 2 numbers before
  // the drive cam would pick the last wheel up again at 30.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r, false);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[10,20,30]"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  int ms = 0;
  while (ms < 400000 && r.count("evt", "trial") == 0) {
    for (int i = 0; i < 100; ++i) r.w().step();
    ms += 100;
  }
  ASSERT_LT(ms, 400000);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], false);
  EXPECT_NEAR(r.w().wheelPack->wheelNum(3), 30.0, 0.01);
  // The right combination then opens the lock inside the same zone.
  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], true);
  EXPECT_NEAR(d["stop"].as<double>(), 2.1, 0.5);
  EXPECT_EQ(r.count("evt", "fault"), 0);
}

TEST(Trial, ASetStopRiseEndsTheFinalTurnCloserToItsBaseline) {
  // fin_stop_unm 20 mN.m on a baseline of 30 mN.m: the turn ends at 50 mN.m,
  // so the highest load of the run is the Reset's running torque.
  const sim::LockParams p = wheelPack();
  Rig r(p);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_stop_unm\",\"v\":20000"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  r.w().capture.lines.clear();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "trial", d));
  EXPECT_EQ(d["opened"], true);
  EXPECT_NEAR(d["stop"].as<double>(), 2.1, 0.5);
  EXPECT_LT(peakMnm(r, p), 160.0);
}

TEST(Trial, TheListChangesInIdleOnly) {
  Rig r;
  r.toManualExecute();
  EXPECT_FALSE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_FALSE(r.cmd("\"op\":\"trials_clear\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
}

TEST(Trial, TheListHoldsSixteenAndOneMoreIsRefused) {
  Rig r;
  r.toIdle();
  for (int i = 0; i < safecracker::kMaxTrials; ++i) {
    ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]")) << i;
  }
  EXPECT_FALSE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  EXPECT_EQ(r.lastWhy, "trials_full");
  EXPECT_TRUE(r.cmd("\"op\":\"trials_clear\""));
  EXPECT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
}

TEST(Trial, StartIsRefusedForATrialThatDoesNotFitTheLock) {
  Rig r;
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80]"));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "trial_wheels");
  ASSERT_TRUE(r.cmd("\"op\":\"trials_clear\""));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,100]"));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "trial_out_of_range");
  ASSERT_TRUE(r.cmd("\"op\":\"trials_clear\""));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_mnps\",\"v\":400001"));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "over_limit:fin_mnps");
  ASSERT_TRUE(r.cmd("\"op\":\"unset\",\"k\":\"fin_mnps\""));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

TEST(Trial, TheDialingSettingsHaveTheirDefaultsAndRanges) {
  Rig r;
  r.toIdle();
  EXPECT_EQ(r.m().settings().get(safecracker::Key::OpenUp), 0);
  EXPECT_EQ(r.m().settings().get(safecracker::Key::Wheels), 3);
  EXPECT_EQ(r.m().settings().get(safecracker::Key::FinalMarginMnum), 1000);
  EXPECT_FALSE(r.m().settings().isSet(safecracker::Key::FinalPastMnum));
  EXPECT_FALSE(r.m().settings().isSet(safecracker::Key::FinalMnps));
  EXPECT_FALSE(r.m().settings().isSet(safecracker::Key::FinalStopUnm));
  EXPECT_FALSE(r.m().settings().isSet(safecracker::Key::OpenStopMnum));
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"wheels\",\"v\":5"));
  EXPECT_EQ(r.lastWhy, "out_of_range");
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"open_up\",\"v\":-1"));
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"wheels\",\"v\":4"));
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"open_stop_mnum\",\"v\":2100"));
}

// ---------------------------------------------------------------- protocol

safecracker::ParseResult parse(const std::string& line,
                               safecracker::Message& m) {
  safecracker::Parser p;
  return p.parse(line.c_str(), line.size(), m);
}

TEST(TrialProtocol, TheCommandsParse) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":7,"op":"trial","n":[35,80,52.5]})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Trial);
  EXPECT_EQ(m.numberCount, 3);
  EXPECT_EQ(m.numbers[0], 35000);
  EXPECT_EQ(m.numbers[1], 80000);
  EXPECT_EQ(m.numbers[2], 52500);
  ASSERT_EQ(parse(R"({"t":"cmd","id":8,"op":"trials_clear"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::TrialsClear);
}

TEST(TrialProtocol, ACombinationHasTwoToFourNumbersOnADial) {
  safecracker::Message m{};
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":35})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":[35]})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":[1,2,3,4,5]})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":[35,-80,53]})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":[35,"80",53]})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"trial","n":[1,2,3,4]})", m),
            safecracker::ParseResult::Ok);
}

TEST(TrialProtocol, TheLongestTrialEventFitsOneLine) {
  sim::CaptureLink link;
  safecracker::Reporter r(link);
  const int32_t n[4] = {999999, 999999, 999999, 999999};
  r.trial(safecracker::kPhaseLastNumber, n, 4, true, 999999, -1, 2147483647,
          4294967295u);
  // A turn with no stop sends its highest rise instead, a longer field.
  r.trial(safecracker::kPhaseLastNumber, n, 4, false, 0, 2147483647, 2147483647,
          4294967295u);
  EXPECT_EQ(r.dropped(), 0u);
  ASSERT_EQ(link.lines.size(), 2u);
  EXPECT_LE(link.lines[0].size(), safecracker::kMaxLine);
  EXPECT_LE(link.lines[1].size(), safecracker::kMaxLine);
  EXPECT_EQ(
      link.lines[0],
      R"({"t":"evt","code":"trial","s":4294967295,"ph":8,"n":[999.999,999.999,999.999,999.999],"opened":true,"stop":999.999,"base_unm":2147483647})");
  EXPECT_EQ(
      link.lines[1],
      R"({"t":"evt","code":"trial","s":4294967295,"ph":8,"n":[999.999,999.999,999.999,999.999],"opened":false,"peak_unm":2147483647,"base_unm":2147483647})");
}

}  // namespace
