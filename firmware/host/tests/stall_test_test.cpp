// The skipped-step test (stall_test.h, machine_stall.cpp).
#include "safecracker/stall_test.h"

#include <gtest/gtest.h>

#include "helpers.h"

using safecracker::fastestSpeedForTorque;
using safecracker::kMotor17Hs19OnTmc2209;
using safecracker::ModelCheck;
using safecracker::StallEnd;
using safecracker::State;
using test::Rig;

namespace {

// ------------------------------------------------------------ arithmetic

// The design's numbers (design, "Following error"): with the encoder's
// default latency of 2.2 ms the lag is 1.15 degrees for each rev/s, and the
// nonlinearity and the play take 2.2 degrees of the limit.
TEST(StallArithmetic, TheTopIsWhereTheLagFillsTheFollowingErrorLimit) {
  // 7.2 degrees: (7.2 - 2.2) / 1.152 = 4.34 rev/s, down to the step.
  EXPECT_EQ(safecracker::stallTopMrps(7200, 2200, 1200, 0), 4300);
  // The simulator's 3.4 degrees leave room for 1.04 rev/s.
  EXPECT_EQ(safecracker::stallTopMrps(3400, 2200, 1200, 0), 1000);
  // Below the first test speed there is no test.
  EXPECT_EQ(safecracker::stallTopMrps(3000, 2200, 1200, 0), 0);
  EXPECT_EQ(safecracker::stallTopMrps(2000, 2200, 1200, 0), 0);
  // A faster encoder (latency 0.286 ms) allows more: 5 / 0.463 = 10.8.
  EXPECT_EQ(safecracker::stallTopMrps(7200, 286, 1200, 0), 10800);
  // Never past the speed where the motor has no torque left, rounded up so
  // that the test still reaches it.
  EXPECT_EQ(safecracker::stallTopMrps(7200, 286, 1200, 9880), 9900);
}

// With the speed ramp the limit at rest is lower, so the top can come
// earlier: 3.6 degrees at rest rising to 8.2 at 4 rev/s keeps 1.4 degrees
// above the error at every speed (procedures.md, "Requirements outside the
// procedure"), and 8.2 flat would allow (8.2 - 2.2) / 1.152 = 5.2 rev/s.
TEST(StallArithmetic, TheSpeedRampSetsTheTopWhereTheErrorMeetsTheRamp) {
  EXPECT_EQ(safecracker::stallTopMrps(8200, 3600, 4000, 2200, 1200, 0), 5200);
  // No ramp: the flat limit's top.
  EXPECT_EQ(safecracker::stallTopMrps(7200, 0, 4000, 2200, 1200, 0), 4300);
  // A ramp that rises more slowly than the lag: 3.4 degrees at rest to 5.0
  // at 4 rev/s is 3.4 + 0.4 v against 2.2 + 1.152 v, which meet at 1.6 rev/s.
  EXPECT_EQ(safecracker::stallTopMrps(5000, 3400, 4000, 2200, 1200, 0), 1500);
  // 3.2 at rest rising to 3.6: 3.3 at 1 rev/s, below the error of 3.35 at the
  // first test speed, so there is no test.
  EXPECT_EQ(safecracker::stallTopMrps(3600, 3200, 4000, 2200, 1200, 0), 0);
}

TEST(StallArithmetic, TheBackEmfLimitIsTheModelWithTheWholeSupply) {
  // 11.5 V / sqrt(2) over 0.131 V per rad/s: 62 rad/s, 9.9 rev/s.
  const int32_t v = safecracker::backEmfLimitMrps(kMotor17Hs19OnTmc2209, 900);
  EXPECT_GT(v, 9800);
  EXPECT_LT(v, 9950);
}

TEST(StallArithmetic, OneStallIsFourFullSteps) {
  // 360 / 50 rotor teeth = 7.2 degrees; the limit is half of it.
  EXPECT_EQ(safecracker::stallLossLimitMdeg(kMotor17Hs19OnTmc2209), 3600);
}

TEST(StallArithmetic, EachMoveSlowsDownOverAQuarterTurn) {
  EXPECT_EQ(safecracker::stallAccelMrps2(1000, 32000), 2000);
  EXPECT_EQ(safecracker::stallAccelMrps2(2400, 32000), 11520);
  EXPECT_EQ(safecracker::stallAccelMrps2(4300, 32000), 32000);
}

TEST(StallArithmetic, TheMaximumIsFifteenPercentBelowTheLastCleanSpeed) {
  EXPECT_EQ(safecracker::stallMaxMrps(4200), 3500);  // 3.57, down to 3.5
  EXPECT_EQ(safecracker::stallMaxMrps(4000), 3400);
  EXPECT_EQ(safecracker::stallMaxMrps(1000), 800);  // 0.85 down to 0.8
  EXPECT_EQ(safecracker::stallMaxMrps(0), 0);
}

// The audit's case: 0.141 N.m at 1.28 A, where the model says the motor
// stops giving the torque at 4.9 rev/s (backoff_margin.py).
safecracker::StallInputs auditCase(StallEnd end, int32_t skip, int32_t clean,
                                   int32_t top) {
  return {end, skip, clean, top, 1280, 141000};
}

TEST(StallModel, TheAuditsCaseIsPredictedAtFourPointNine) {
  const auto v = safecracker::judgeStallTest(
      kMotor17Hs19OnTmc2209, auditCase(StallEnd::Ferr, 4900, 4800, 9900));
  EXPECT_NEAR(v.predMrps, 4910, 20);
  EXPECT_EQ(v.check, ModelCheck::Ok);
  EXPECT_EQ(v.fittedPermille, 0);
}

TEST(StallModel, OneStepBelowThePredictionIsStillAgreement) {
  // Skipped at 4.9: the motor skipped between 4.8 and 4.9, within a step
  // of 4.91. Faster than the model says is agreement too: the model is fitted
  // under the maker's curve, so it understates.
  for (int32_t skip : {4900, 5000, 5600}) {
    const auto v = safecracker::judgeStallTest(
        kMotor17Hs19OnTmc2209,
        auditCase(StallEnd::Lost, skip, skip - 100, 9900));
    EXPECT_EQ(v.check, ModelCheck::Ok) << skip;
  }
  // Skipped at 4.8: the motor skipped at or below 4.8, more than a step
  // below 4.91.
  const auto v = safecracker::judgeStallTest(
      kMotor17Hs19OnTmc2209, auditCase(StallEnd::Lost, 4800, 4700, 9900));
  EXPECT_EQ(v.check, ModelCheck::Over);
}

TEST(StallModel, ASkipClearlyBelowThePredictionRefitsTheModel) {
  const auto v = safecracker::judgeStallTest(
      kMotor17Hs19OnTmc2209, auditCase(StallEnd::Ferr, 4500, 4400, 9900));
  EXPECT_EQ(v.check, ModelCheck::Over);
  ASSERT_GT(v.fittedPermille, 0);
  EXPECT_LT(v.fittedPermille, kMotor17Hs19OnTmc2209.usableSupplyPermille);
  // The refitted model gives the torque up to the last clean speed and not
  // past it: one permille more would.
  safecracker::MotorModel m = kMotor17Hs19OnTmc2209;
  m.usableSupplyPermille = v.fittedPermille;
  EXPECT_LE(fastestSpeedForTorque(m, 1280, 141000).mrps, 4400);
  m.usableSupplyPermille = v.fittedPermille + 1;
  EXPECT_GT(fastestSpeedForTorque(m, 1280, 141000).mrps, 4400);
}

TEST(StallModel, ASkipAtTheFirstSpeedHasNoRefit) {
  const auto v = safecracker::judgeStallTest(
      kMotor17Hs19OnTmc2209, auditCase(StallEnd::Lost, 1000, 0, 9900));
  EXPECT_EQ(v.check, ModelCheck::Over);
  EXPECT_EQ(v.fittedPermille, 0);
}

TEST(StallModel, NoSkipUpToTheTopConfirmsOnlyAPredictionBelowIt) {
  auto v = safecracker::judgeStallTest(kMotor17Hs19OnTmc2209,
                                       auditCase(StallEnd::Top, 0, 4300, 4300));
  EXPECT_EQ(v.check, ModelCheck::Unchecked);  // 4.9 lies above the top
  v = safecracker::judgeStallTest(kMotor17Hs19OnTmc2209,
                                  auditCase(StallEnd::Top, 0, 5000, 5000));
  EXPECT_EQ(v.check, ModelCheck::Ok);  // the motor did better than 4.9
}

TEST(StallModel, AnEndWithoutAResultChecksNothing) {
  for (StallEnd e : {StallEnd::Stopped, StallEnd::Heartbeat, StallEnd::Fault,
                     StallEnd::Refused}) {
    const auto v = safecracker::judgeStallTest(kMotor17Hs19OnTmc2209,
                                               auditCase(e, 0, 3000, 4300));
    EXPECT_EQ(v.check, ModelCheck::Unchecked);
    EXPECT_GT(v.predMrps, 0);
  }
}

TEST(StallModel, ACurrentTooLowForTheTorquePredictsASkipAtOnce) {
  // 0.141 N.m needs 640 mA at low speed (0.37 N.m at 1.68 A).
  const auto v = safecracker::judgeStallTest(
      kMotor17Hs19OnTmc2209, {StallEnd::Lost, 2000, 1900, 4300, 500, 141000});
  EXPECT_EQ(v.predMrps, 0);
  EXPECT_EQ(v.check, ModelCheck::Ok);  // the motor did better
}

TEST(MotorModel, TorqueAtSpeedIsTheInverseOfTheFastestSpeed) {
  for (int32_t mrps : {3000, 4300, 5600, 7000}) {
    const int64_t unm =
        safecracker::torqueAtSpeedUnm(kMotor17Hs19OnTmc2209, 1280, mrps);
    const auto f = fastestSpeedForTorque(kMotor17Hs19OnTmc2209, 1280, unm);
    EXPECT_NEAR(f.mrps, mrps, 5) << mrps;
  }
  // Below the corner the torque is the run current's share of the pull-out.
  EXPECT_NEAR(safecracker::torqueAtSpeedUnm(kMotor17Hs19OnTmc2209, 840, 100),
              185000, 1);
  EXPECT_EQ(safecracker::torqueAtSpeedUnm(kMotor17Hs19OnTmc2209, 0, 100), 0);
}

// ------------------------------------------------------- on the simulator

// A rig whose simulated motor skips steps at speed. `trueKv` is the motor's
// real usable share of the supply; the firmware's model keeps 737.
struct StallRig {
  explicit StallRig(double dragMnm, int32_t ferrLimMdeg, int32_t trueKv = 737)
      : r(lock(dragMnm)) {
    safecracker::MotorModel m = kMotor17Hs19OnTmc2209;
    m.usableSupplyPermille = trueKv;
    r.w().motor = m;
    r.w().store.values["ferr_lim_mdeg"] = ferrLimMdeg;
    r.w().store.values["torque_lim_unm"] = 400000;
  }
  static sim::LockParams lock(double dragMnm) {
    sim::LockParams p;
    p.dragMnm = dragMnm;
    return p;
  }
  // Starts the test and runs until its result, with the host's heartbeat.
  bool run(int dir, JsonDocument& result) {
    if (!r.cmd("\"op\":\"stall_test\",\"dir\":" + std::to_string(dir))) {
      return false;
    }
    for (int i = 0; i < 1000; ++i) {
      r.w().send("{\"t\":\"ping\",\"n\":1}");
      if (r.runUntilEvent("stall_test", 400)) {
        return r.last("evt", "stall_test", result);
      }
    }
    return false;
  }
  Rig r;
};

// The motor is the model: 180 mN.m at 900 mA skips above 4.27 rev/s. The
// following error check stops it at the first speed past that.
TEST(StallTest, TheMotorSkipsWhereTheModelSays) {
  StallRig s(180.0, 7200);
  s.r.toManualExecute();
  JsonDocument doc;
  ASSERT_TRUE(s.run(1, doc));
  EXPECT_EQ(doc["end"], "ferr");
  EXPECT_EQ(doc["top_mrps"], 4300);
  EXPECT_EQ(doc["skip_mrps"], 4300);
  EXPECT_EQ(doc["clean_mrps"], 4200);
  EXPECT_EQ(doc["model"], "ok");
  EXPECT_EQ(doc["max_mrps"], 3500);
  EXPECT_TRUE(doc["kv_pm"].isNull());
  EXPECT_EQ(doc["ma"], 900);
  EXPECT_EQ(doc["vm_mv"], 11500);
  EXPECT_NEAR(doc["unm"].as<int>(), 183000, 2000);  // drag + contact ramp
  EXPECT_NEAR(doc["pred_mrps"].as<int>(), 4260, 60);
  EXPECT_EQ(doc["pred_vm_mrps"], doc["pred_mrps"]);  // the supply assumed
  // One step line for each clean speed, 1.0 to 4.2 rev/s.
  EXPECT_EQ(s.r.count("evt", "stall_step"), 33);
  // The stall is the fault following_error, with its single cause.
  ASSERT_TRUE(s.r.w().runUntil(State::Aborted, 2000));
  JsonDocument fault;
  ASSERT_TRUE(s.r.last("evt", "fault", fault));
  EXPECT_EQ(fault["fault"], "following_error");
  EXPECT_EQ(fault["why"], "stall_test");
}

// A motor weaker than the model: the test finds it, fits the model's usable
// share again, and a second test with that share agrees.
TEST(StallTest, AModelThatOverstatesTheMotorIsFittedAgain) {
  StallRig s(150.0, 7200, 600);
  s.r.toManualExecute();
  JsonDocument doc;
  ASSERT_TRUE(s.run(-1, doc));
  EXPECT_EQ(doc["end"], "ferr");
  // The real motor skips above 3.6 rev/s, the model says 4.7 rev/s.
  const int skip = doc["skip_mrps"].as<int>();
  EXPECT_GE(skip, 3600);
  EXPECT_LE(skip, 3700);
  EXPECT_EQ(doc["clean_mrps"].as<int>(), skip - 100);
  EXPECT_GT(doc["pred_mrps"].as<int>(), 4600);
  EXPECT_EQ(doc["model"], "over");
  EXPECT_EQ(doc["max_mrps"].as<int>(), (skip - 100) * 85 / 10000 * 100);
  const int kv = doc["kv_pm"].as<int>();
  EXPECT_GT(kv, 560);
  EXPECT_LT(kv, 610);

  ASSERT_TRUE(s.r.w().runUntil(State::Aborted, 2000));
  // The save after the fault ends first: a robot setting waits for it.
  const std::string set =
      "\"op\":\"set\",\"k\":\"motor_kv_pm\",\"v\":" + std::to_string(kv);
  bool accepted = s.r.cmd(set);
  for (int i = 0; i < 50 && !accepted && s.r.lastWhy == "busy"; ++i) {
    for (int j = 0; j < 100; ++j) s.r.w().step();
    accepted = s.r.cmd(set);
  }
  ASSERT_TRUE(accepted) << s.r.lastWhy;
  ASSERT_TRUE(s.r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(s.r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(s.r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(s.r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(s.r.cmd("\"op\":\"start\"")) << s.r.lastWhy;
  ASSERT_TRUE(s.r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(s.run(-1, doc));
  EXPECT_EQ(doc["skip_mrps"].as<int>(), skip);
  EXPECT_EQ(doc["model"], "ok");
  // The second run's peak torque differs a little from the first's, so the
  // prediction lands within a step of the clean speed rather than on it.
  EXPECT_LE(doc["pred_mrps"].as<int>(), skip);
  EXPECT_TRUE(doc["kv_pm"].isNull());
}

// With a following error limit far above any stall, only the comparison at
// rest sees the skipped steps. The robot stays in Execute.
TEST(StallTest, TheDialAtRestShowsTheLoss) {
  StallRig s(180.0, 1000000);
  s.r.toManualExecute();
  JsonDocument doc;
  ASSERT_TRUE(s.run(1, doc));
  EXPECT_EQ(doc["end"], "lost");
  EXPECT_EQ(doc["skip_mrps"], 4300);
  EXPECT_EQ(doc["clean_mrps"], 4200);
  // The top is the speed where the motor has no torque left.
  EXPECT_EQ(doc["top_mrps"], 9900);
  EXPECT_EQ(s.r.m().state(), State::Execute);
  JsonDocument step;
  ASSERT_TRUE(s.r.last("evt", "stall_step", step));
  EXPECT_EQ(step["mrps"], 4300);
  EXPECT_GT(step["lost_mdeg"].as<int>(), 3600);
  // A stall may have let the dial holder slip, so the dial position is
  // gone until Set zero; jog and Set zero still work in Execute.
  JsonDocument zero;
  ASSERT_TRUE(s.r.last("evt", "dial_zero", zero));
  EXPECT_TRUE(zero["am"].isNull());
  EXPECT_EQ(zero["why"], "stall_test");
  EXPECT_FALSE(s.r.m().dialPositionKnown());
  EXPECT_FALSE(s.r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  EXPECT_EQ(s.r.lastWhy, "dial_position_lost");
  ASSERT_TRUE(s.r.cmd("\"op\":\"dial\",\"n\":0"));
  // Another test can follow at once.
  ASSERT_TRUE(s.r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"))
      << s.r.lastWhy;
}

// A light lock: nothing skips up to the top. The maximum is still 15% below
// the fastest speed that ran, and the model, which says 5.6 rev/s, is not
// confirmed.
TEST(StallTest, NoSkipUpToTheTop) {
  StallRig s(100.0, 7200);
  s.r.toManualExecute();
  JsonDocument doc;
  ASSERT_TRUE(s.run(1, doc));
  EXPECT_EQ(doc["end"], "top");
  EXPECT_EQ(doc["skip_mrps"], 0);
  EXPECT_EQ(doc["clean_mrps"], 4300);
  EXPECT_EQ(doc["max_mrps"], 3600);
  EXPECT_EQ(doc["model"], "unchecked");
  EXPECT_EQ(s.r.m().state(), State::Execute);
}

// The DIAG wire check writes driver registers, so it waits for the whole
// test, as the other Manual commands do, not only for the move under way.
// Asked at once and then every 50 ms, it also meets the dial's rest after
// each test move.
TEST(StallTest, TheDiagWireSwitchWaitsForTheWholeTest) {
  StallRig s(100.0, 7200);  // no skip: the test ends in Execute
  s.r.toManualExecute();
  ASSERT_TRUE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
  int asked = 0;
  int accepted = 0;
  bool ended = false;
  size_t seen = s.r.w().capture.lines.size();
  for (int i = 0; i < 400000 && !ended; ++i) {
    if (i % 125 == 0) s.r.w().send("{\"t\":\"ping\",\"n\":1}");
    if (i % 50 == 0) {
      ++asked;
      if (s.r.cmd("\"op\":\"diag_test\",\"on\":true")) {
        ++accepted;
      } else {
        EXPECT_EQ(s.r.lastWhy, "busy");
      }
    }
    s.r.w().step();
    for (; seen < s.r.w().capture.lines.size(); ++seen) {
      ended = ended || s.r.w().capture.lines[seen].find(
                           "\"code\":\"stall_test\"") != std::string::npos;
    }
  }
  ASSERT_TRUE(ended);
  EXPECT_GT(asked, 100);
  EXPECT_EQ(accepted, 0);
  ASSERT_EQ(s.r.m().state(), State::Execute);
  EXPECT_TRUE(s.r.cmd("\"op\":\"diag_test\",\"on\":true")) << s.r.lastWhy;
}

TEST(StallTest, RefusedOutsideManualExecuteAndWithoutTheAngleSensor) {
  {
    StallRig s(20.0, 7200);
    s.r.toIdle();
    EXPECT_FALSE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_EQ(s.r.lastWhy, "wrong_state");
  }
  {
    StallRig s(20.0, 3000);  // too small to tell a stall from the lag
    s.r.toManualExecute();
    EXPECT_FALSE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_EQ(s.r.lastWhy, "ferr_lim_low");
  }
  {
    StallRig s(20.0, 7200);
    s.r.toManualExecute();
    ASSERT_TRUE(s.r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
    EXPECT_FALSE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_EQ(s.r.lastWhy, "busy");
  }
  {
    StallRig s(20.0, 7200);
    s.r.w().store.values["angle_src"] = 1;
    s.r.toManualExecute();
    EXPECT_FALSE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_EQ(s.r.lastWhy, "no_angle_sensor");
  }
}

// Each move is judged at rest, so the dial stands for the settling time
// before the next one starts.
TEST(StallTest, TheDialRestsForTheSettlingTimeBetweenMoves) {
  StallRig s(100.0, 7200);
  s.r.toManualExecute();
  ASSERT_TRUE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
  int rests = 0;
  int64_t restSince = -1;
  for (int i = 0; i < 400000 && rests < 3; ++i) {
    if (i % 125 == 0) s.r.w().send("{\"t\":\"ping\",\"n\":1}");
    s.r.w().step();
    const int64_t now = s.r.w().clock.nowUs();
    if (!s.r.w().stepper.isRunning()) {
      restSince = restSince < 0 ? now : restSince;
    } else if (restSince >= 0) {
      if (s.r.count("evt", "stall_step") > 0) {  // after the lead-in
        EXPECT_GE(now - restSince, safecracker::kStallSettleUs);
        ++rests;
      }
      restSince = -1;
    }
  }
  EXPECT_EQ(rests, 3);
}

TEST(StallTest, AStopOrAQuietHostEndsItWithoutAResult) {
  {
    StallRig s(180.0, 7200);
    s.r.toManualExecute();
    ASSERT_TRUE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_FALSE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    EXPECT_EQ(s.r.lastWhy, "busy");
    s.r.keepAlive(3000);
    ASSERT_TRUE(s.r.cmd("\"op\":\"stop\""));
    ASSERT_TRUE(s.r.runUntilEvent("stall_test", 3000));
    JsonDocument doc;
    ASSERT_TRUE(s.r.last("evt", "stall_test", doc));
    EXPECT_EQ(doc["end"], "stopped");
    EXPECT_EQ(doc["model"], "unchecked");
    EXPECT_TRUE(doc["max_mrps"].isNull());
    ASSERT_TRUE(s.r.w().runUntil(State::Stopped, 3000));
  }
  {
    StallRig s(180.0, 7200);
    s.r.toManualExecute();
    ASSERT_TRUE(s.r.cmd("\"op\":\"stall_test\",\"dir\":1"));
    ASSERT_TRUE(s.r.runUntilEvent("stall_test", 3000));  // no pings
    JsonDocument doc;
    ASSERT_TRUE(s.r.last("evt", "stall_test", doc));
    EXPECT_EQ(doc["end"], "heartbeat");
    EXPECT_FALSE(s.r.w().stepper.isRunning());
    EXPECT_EQ(s.r.m().state(), State::Execute);
  }
}

// The torque-limited rapid speed uses the share the test fitted.
TEST(StallTest, TheRapidSpeedUsesTheFittedShare) {
  auto rapidLimit = [](int32_t kv) {
    StallRig s(150.0, 7200);
    if (kv > 0) s.r.w().store.values["motor_kv_pm"] = kv;
    s.r.toManualExecute();
    EXPECT_TRUE(s.r.cmd("\"op\":\"stop\""));
    EXPECT_TRUE(s.r.w().runUntil(State::Stopped, 2000));
    EXPECT_TRUE(s.r.cmd("\"op\":\"reset\""));
    EXPECT_TRUE(s.r.w().runUntil(State::Idle, 2000));
    EXPECT_TRUE(s.r.cmd("\"op\":\"unset\",\"k\":\"rapid_mrps\""));
    EXPECT_TRUE(s.r.cmd("\"op\":\"unset\",\"k\":\"accel_mrps2\""));
    EXPECT_TRUE(s.r.cmd("\"op\":\"start\""));
    EXPECT_TRUE(s.r.w().runUntil(State::Execute, 3000));
    EXPECT_TRUE(s.r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":1"));
    EXPECT_TRUE(s.r.runUntilEvent("rapid_limit", 3000));
    JsonDocument doc;
    EXPECT_TRUE(s.r.last("evt", "rapid_limit", doc));
    return doc["mrps"].as<int>();
  };
  const int compiled = rapidLimit(0);
  const int fitted = rapidLimit(600);
  EXPECT_GT(compiled, 0);
  EXPECT_LT(fitted, compiled);
}

}  // namespace
