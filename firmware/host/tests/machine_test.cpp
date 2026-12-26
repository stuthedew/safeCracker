// The whole Core against the simulated lock: state activities, the fault
// logic of every row of the Faults table, moves and one position's readings.
#include <gtest/gtest.h>

#include "helpers.h"

namespace {

using safecracker::Fault;
using safecracker::State;
using test::Rig;

// After a fault: pulses stopped, driver disabled, latch set, state Aborted.
void expectAborted(Rig& r, Fault f) {
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  EXPECT_EQ(r.m().fault(), f) << safecracker::faultCode(r.m().fault());
  EXPECT_FALSE(r.w().stepper.enabled());
  EXPECT_FALSE(r.w().stepper.isRunning());
  EXPECT_TRUE(r.w().stepper.latched());
  EXPECT_EQ(r.w().stepper.enable(),
            safecracker::Status::Latched);  // refused until Clear
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "fault", d));
  EXPECT_STREQ(d["fault"], safecracker::faultCode(f));
}

TEST(PowerUp, GoesToIdleWithTheDriverDisabled) {
  Rig r;
  r.m().begin(safecracker::ResetReason::PowerOn);
  EXPECT_EQ(r.m().state(), State::Stopped);
  EXPECT_FALSE(r.w().stepper.enabled());  // F10
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  EXPECT_FALSE(r.w().stepper.enabled());
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "self_test", d));
  EXPECT_TRUE(d["driver"].as<bool>());
  EXPECT_TRUE(d["encoder"].as<bool>());
  EXPECT_TRUE(d["load_cell"].as<bool>());
}

TEST(PowerUp, WatchdogPanicAndBrownoutStartInAborted) {
  for (safecracker::ResetReason reason :
       {safecracker::ResetReason::Watchdog, safecracker::ResetReason::Panic,
        safecracker::ResetReason::Brownout, safecracker::ResetReason::Other}) {
    Rig r;
    r.m().begin(reason);
    r.w().runMs(500);
    EXPECT_EQ(r.m().state(), State::Aborted);
    EXPECT_EQ(r.m().fault(), Fault::ResetReason);
    EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
    EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
    EXPECT_FALSE(r.w().stepper.latched());
  }
}

TEST(PowerUp, FailedSelfTestIsAFault) {
  Rig r;
  r.w().angle.magnetOk = false;
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.w().runMs(300);
  expectAborted(r, Fault::SelfTest);
  // Clear is refused its way out while the magnet is still missing.
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  r.w().runMs(50);
  EXPECT_EQ(r.m().state(), State::Aborted);
  EXPECT_EQ(r.m().fault(), Fault::Encoder);
  r.w().angle.magnetOk = true;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
}

TEST(Hello, ReportsVersionSensorsStateAndEverySetting) {
  Rig r(sim::LockParams(), false);
  r.toIdle();
  r.w().capture.lines.clear();
  r.w().send(R"({"t":"hello","proto":2})");
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, r.w().capture.lines[0]),
            DeserializationError::Ok);
  EXPECT_EQ(d["t"], "hello");
  EXPECT_EQ(d["proto"], 2);
  EXPECT_EQ(d["fw"], "sim");
  EXPECT_TRUE(
      d["sim"].as<bool>());  // lets the dashboard show "Simulated robot"
  EXPECT_EQ(d["log"], "ram");
  EXPECT_FALSE(d["log_safe"].as<bool>());
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["name"], "Idle");
  EXPECT_EQ(d["sv"], 4);
  EXPECT_EQ(d["mode"], "Production");
  int settings = 0, unset = 0;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) == DeserializationError::Ok &&
        d["t"] == "set") {
      ++settings;
      unset += d["v"].isNull() ? 1 : 0;
    }
  }
  EXPECT_EQ(settings, static_cast<int>(safecracker::kKeyCount));
  EXPECT_GT(unset, 20);  // the unknown inputs are marked as not set
}

TEST(Settings, StartIsRefusedUntilEveryNeededSettingIsSet) {
  Rig r(sim::LockParams(), false);
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "not_set:lc_cnt_per_mnm");
  EXPECT_EQ(r.m().state(), State::Idle);
  EXPECT_FALSE(r.w().stepper.enabled());
}

namespace {
std::string setKey(const char* key, int value) {
  return std::string("\"op\":\"set\",\"k\":\"") + key +
         "\",\"v\":" + std::to_string(value);
}
}  // namespace

// TMC2209 datasheet, CHOPCONF: TOFF 1 "use only with TBL >= 2", and
// "Effective HEND+HSTRT <= 16" (HEND - 3 and HSTRT + 1).
TEST(Settings, ADriverSettingThatBreaksAPairRuleIsRefusedWhenSet) {
  Rig r;
  r.toIdle();
  // From TOFF 3, TBL 0 to TOFF 1, TBL 2: TBL has to change first.
  EXPECT_TRUE(r.cmd(setKey("sc_toff", 3)));
  EXPECT_TRUE(r.cmd(setKey("sc_tbl", 0)));
  EXPECT_FALSE(r.cmd(setKey("sc_toff", 1)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_tbl=0");
  EXPECT_EQ(r.w().store.values["sc_toff"], 3);  // nothing was stored
  EXPECT_TRUE(r.cmd(setKey("sc_tbl", 2)));
  EXPECT_TRUE(r.cmd(setKey("sc_toff", 1)));
  EXPECT_FALSE(r.cmd(setKey("sc_tbl", 1)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_toff=1");
  // The chip's own HSTRT is 5, so HEND may go to 13: (13 - 3) + (5 + 1) = 16.
  EXPECT_TRUE(r.cmd(setKey("sc_hend", 13)));
  EXPECT_FALSE(r.cmd(setKey("sc_hend", 14)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_hstrt=5");
  EXPECT_FALSE(r.cmd(setKey("sc_hstrt", 6)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_hend=13");
  // A value outside its field is still reported as that.
  EXPECT_FALSE(r.cmd(setKey("sc_hstrt", 8)));
  EXPECT_EQ(r.lastWhy, "out_of_range");
}

TEST(Settings, AnUnsetDriverSettingIsCheckedWithTheChipsOwnValue) {
  Rig r;
  r.toIdle();
  r.w().stepper.defaults.tbl = 1;  // OTP bit 7 set: the chip starts with TBL 1
  EXPECT_FALSE(r.cmd(setKey("sc_toff", 1)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_tbl=1");
  EXPECT_TRUE(r.cmd(setKey("sc_tbl", 2)));
  EXPECT_TRUE(r.cmd(setKey("sc_toff", 1)));
  // Unset puts the chip's value back, so it is checked as well.
  EXPECT_FALSE(r.cmd("\"op\":\"unset\",\"k\":\"sc_tbl\""));
  EXPECT_EQ(r.lastWhy, "conflict:sc_toff=1");
  EXPECT_EQ(r.w().store.values["sc_tbl"], 2);
}

TEST(Settings, AChipThatWasNeverReadLeavesItsRulesToStart) {
  Rig r;
  r.toIdle();
  r.w().stepper.defaults.tbl = 1;
  r.w().stepper.defaultsResult = safecracker::Status::Timeout;
  // TBL is unset and the chip's value is not known: accepted now, and the
  // driver checks it at Start (fault driver_settings).
  EXPECT_TRUE(r.cmd(setKey("sc_toff", 1)));
  // Two typed values are checked without the chip.
  EXPECT_FALSE(r.cmd(setKey("sc_tbl", 0)));
  EXPECT_EQ(r.lastWhy, "conflict:sc_toff=1");
}

TEST(Settings, AreStoredAndRefusedInStopped) {
  Rig r;
  r.toIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":45000"));
  EXPECT_EQ(r.w().store.values["torque_lim_unm"], 45000);
  EXPECT_EQ(r.w().flash.depth, 0);  // the flash mutex was released
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"nonsense\",\"v\":1"));
  EXPECT_EQ(r.lastWhy, "unknown_key");
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"chopper\",\"v\":7"));
  EXPECT_EQ(r.lastWhy, "out_of_range");
  // The run current stops at the motor's rated 1,680 mA, below the driver's
  // full scale of 1,795 mA on this board.
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"run_cur_ma\",\"v\":1680"));
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"run_cur_ma\",\"v\":1681"));
  EXPECT_EQ(r.lastWhy, "out_of_range");
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"run_cur_ma\",\"v\":1795"));
  EXPECT_EQ(r.w().store.values["run_cur_ma"], 1680);
  r.w().store.failWrites = true;
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":46000"));
  EXPECT_EQ(r.lastWhy, "store_failed");
  r.w().store.failWrites = false;
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":45000"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
}

// A setting that keeps the robot in Aborted must be changeable there, as
// Grbl takes its settings in Idle and in Alarm.
TEST(Settings, RobotSettingsAlsoChangeInAborted) {
  Rig r;
  r.toIdle();
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  ASSERT_EQ(r.m().state(), State::Aborted);
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":45000"));
  EXPECT_EQ(r.w().store.values["torque_lim_unm"], 45000);
  EXPECT_TRUE(r.cmd("\"op\":\"unset\",\"k\":\"torque_lim_unm\""));
  // The settings of one run are not robot settings.
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"grad\",\"v\":100"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_EQ(r.m().state(), State::Aborted);
}

TEST(Settings, ARobotWithNoDevicesTakesItsSettings) {
  Rig r(sim::LockParams(), false);  // a new board on the bench
  r.w().angle.magnetOk = false;
  r.w().angle.readResult = safecracker::Status::IoError;
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.w().runMs(600);
  ASSERT_EQ(r.m().state(), State::Aborted);  // the self-test failed
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"run_cur_ma\",\"v\":800"));
  EXPECT_EQ(r.w().store.values["run_cur_ma"], 800);
}

TEST(Commands, RefusedWithAReasonInTheWrongState) {
  Rig r;
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"hold\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_FALSE(
      r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));  // only in Stopped
  EXPECT_FALSE(r.cmd("\"op\":\"jog\",\"dir\":1"));    // only in Manual Execute
  EXPECT_FALSE(r.cmd("\"op\":\"clear\""));
  r.w().send("this is not json");
  EXPECT_EQ(r.m().badLines(), 1u);
  // A command that cannot be understood is refused by its id.
  EXPECT_FALSE(r.cmd("\"op\":\"fly\""));
  EXPECT_EQ(r.lastWhy, "bad_command");
  EXPECT_EQ(r.m().badLines(), 2u);
}

TEST(Manual, JogStopsWhenTheButtonIsReleased) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.w().stepper.enabled());
  const double start = r.w().angle.dialDeg;
  for (int i = 0; i < 8; ++i) {  // the dashboard repeats it every 125 ms
    EXPECT_TRUE(r.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":1.0"));
    r.w().runMs(125);
  }
  EXPECT_TRUE(r.w().stepper.isRunning());
  EXPECT_NEAR(r.w().angle.dialDeg - start, 3.6, 0.4);  // 1 number/s for 1 s
  r.keepAlive(300);  // inside the 0.5 s hold-to-run timeout
  EXPECT_TRUE(r.w().stepper.isRunning());
  r.keepAlive(300);  // 0.7 s without a repeat, the host still alive
  EXPECT_FALSE(r.w().stepper.isRunning());
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "released");
  EXPECT_EQ(r.w().flash.depth, 0);
  EXPECT_FALSE(r.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":500"));
  EXPECT_EQ(r.lastWhy, "too_fast");
}

// Speeds: two machine limits in the robot settings, and the speeds of the
// lock profile in the run settings (dial speeds document, "Settings").
struct SpeedRig : Rig {
  using Rig::Rig;
  // Idle in Manual mode, with the settings of a run but no speeds.
  void toManualIdle() {
    toIdle();
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"grad\",\"v\":100"));
    ASSERT_TRUE(cmd("\"op\":\"stop\""));
    ASSERT_TRUE(w().runUntil(State::Stopped, 1000));
    ASSERT_TRUE(cmd("\"op\":\"mode\",\"mode\":\"manual\""));
    ASSERT_TRUE(cmd("\"op\":\"reset\""));
    ASSERT_TRUE(w().runUntil(State::Idle, 2000));
  }
  bool set(const char* key, int value) {
    return cmd(std::string("\"op\":\"set\",\"k\":\"") + key +
               "\",\"v\":" + std::to_string(value));
  }
  // Starts, sets the dial position and commands a move of half a turn.
  void startAndGoto() {
    ASSERT_TRUE(cmd("\"op\":\"start\"")) << lastWhy;
    ASSERT_TRUE(w().runUntil(State::Execute, 3000));
    ASSERT_TRUE(cmd("\"op\":\"dial\",\"n\":0"));
    ASSERT_TRUE(cmd("\"op\":\"goto\",\"to\":50,\"dir\":1"));
    keepAlive(600);  // past the reversal zone, at the speed of the move
  }
};

TEST(Speeds, StartNeedsTheMeasurementFeedRate) {
  SpeedRig r;
  r.toManualIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "not_set:feed_mnps");
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

TEST(Speeds, StartIsRefusedAboveAMachineLimit) {
  SpeedRig r;
  r.toManualIdle();
  ASSERT_TRUE(r.set("max_speed_mrps", 2000));
  ASSERT_TRUE(r.set("max_accel_mrps2", 8000));
  ASSERT_TRUE(r.set("feed_mnps", 200001));  // 2.00001 rev/s on 100 numbers
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "over_limit:feed_mnps");
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  ASSERT_TRUE(r.set("rapid_mrps", 2001));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "over_limit:rapid_mrps");
  ASSERT_TRUE(r.set("rapid_mrps", 2000));  // at the limit is allowed
  ASSERT_TRUE(r.set("accel_mrps2", 8001));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "over_limit:accel_mrps2");
  ASSERT_TRUE(r.set("accel_mrps2", 8000));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  EXPECT_EQ(r.m().state(), State::Starting);
}

TEST(Speeds, ASetRapidSpeedAndAccelerationAreUsed) {
  SpeedRig r;
  r.toManualIdle();
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  ASSERT_TRUE(r.set("rapid_mrps", 1500));
  ASSERT_TRUE(r.set("accel_mrps2", 5000));
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 1.5 * 3200);
  EXPECT_DOUBLE_EQ(r.w().stepper.accelSps2(), 5.0 * 3200);
}

// Rapid speed not set is "Max". Until the run has logged a running torque
// that is 2.4 rev/s, and the acceleration stops the move in a quarter turn.
TEST(Speeds, NotSetMeansMaxAndTheQuarterTurnRule) {
  SpeedRig r;
  r.toManualIdle();
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.4 * 3200);
  EXPECT_DOUBLE_EQ(r.w().stepper.accelSps2(), 11.52 * 3200);
  r.keepAlive(1000);
  EXPECT_EQ(r.m().state(), State::Execute);  // no following error fault
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_STREQ(d["why"], "target");
}

// Torque-limited rapid speed (dial speeds document, "Torque-limited speed"):
// with the rapid speed at "Max", each move at the rapid speed runs at the
// fastest speed where the motor has twice the highest running torque logged
// in the run. The simulated lock's free-running torque stands for that
// running torque.
struct TorqueRig : SpeedRig {
  explicit TorqueRig(const sim::LockParams& p) : SpeedRig(p) {}
  explicit TorqueRig(double dragMnm) : SpeedRig(lockWithDrag(dragMnm)) {}
  static sim::LockParams lockWithDrag(double dragMnm) {
    sim::LockParams p;
    p.dragMnm = dragMnm;
    p.slopeMnmPerDeg = 0.0;  // no contact rise on the way, so one torque
    return p;
  }
  // Idle in Manual mode with the motor's rated current and a torque limit
  // above the lock's running torque.
  void toIdleAtRatedCurrent() {
    toManualIdle();
    ASSERT_TRUE(set("run_cur_ma", 1680));
    ASSERT_TRUE(set("torque_lim_unm", 390000));
    ASSERT_TRUE(set("feed_mnps", 1000));
  }
  int32_t eventValue(const char* code, const char* field) {
    JsonDocument d;
    return last("evt", code, d) ? d[field].as<int32_t>() : -1;
  }
  void gotoNumber(int n) {
    ASSERT_TRUE(
        cmd("\"op\":\"goto\",\"to\":" + std::to_string(n) + ",\"dir\":1"));
    keepAlive(600);
  }
};

// A running torque of 0.114 N.m allows 3.6 rev/s. The first move has no log
// and runs at 2.4 rev/s; it is not sped up on the way. The next move takes
// the new speed, and its acceleration follows by the quarter-turn rule.
TEST(Speeds, MaxFollowsTheHighestRunningTorqueLogged) {
  TorqueRig r(114.0);
  r.toIdleAtRatedCurrent();
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.4 * 3200);
  EXPECT_EQ(r.eventValue("rapid_limit", "mrps"), 3600);
  EXPECT_EQ(r.count("evt", "rapid_slowed"), 0);
  EXPECT_EQ(r.count("evt", "torque_margin"), 0);
  r.keepAlive(1000);
  r.gotoNumber(0);
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 3.6 * 3200);
  EXPECT_DOUBLE_EQ(r.w().stepper.accelSps2(), 25.92 * 3200);
  r.keepAlive(1000);
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.count("evt", "rapid_limit"), 1);
}

// A light lock would allow 6.7 rev/s, so the maximum dial speed decides.
TEST(Speeds, MaxOnALightLockIsTheMaximumDialSpeed) {
  TorqueRig r(20.0);
  r.toIdleAtRatedCurrent();
  ASSERT_TRUE(r.set("max_speed_mrps", 3000));
  r.startAndGoto();
  EXPECT_EQ(r.eventValue("rapid_limit", "mrps"), 3000);
  r.keepAlive(1000);
  r.gotoNumber(0);
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 3.0 * 3200);
}

// A lock heavier than the specification allows: twice its running torque
// of 0.2 N.m needs 1.82 A, more than the run current. The move slows down
// on the way to the speed at which the motor still gets its whole run
// current, the host is told once, and the move still reaches its target
// inside its motion timeout.
TEST(Speeds, AHeavyLockSlowsTheMoveDownAndWarns) {
  TorqueRig r(200.0);
  r.toIdleAtRatedCurrent();
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.1 * 3200);
  EXPECT_EQ(r.eventValue("rapid_limit", "mrps"), 2100);
  EXPECT_EQ(r.eventValue("rapid_slowed", "mrps"), 2100);
  EXPECT_EQ(r.eventValue("torque_margin", "need_ma"), 1817);
  r.keepAlive(1500);
  EXPECT_EQ(r.m().state(), State::Execute);
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_STREQ(d["why"], "target");
  r.gotoNumber(0);
  r.keepAlive(1500);
  EXPECT_EQ(r.count("evt", "torque_margin"), 1);
  EXPECT_EQ(r.count("evt", "rapid_slowed"), 1);
}

// A reading presses on the contact point on purpose, so its torque is not
// running torque. This lock's contact rise is steep: counted, the reading's
// 40 mN.m would lower the rapid speed from 3.6 to 2.7 rev/s. The moves at
// the rapid speed turn the other way and do not meet the contact rise.
TEST(Speeds, AReadingDoesNotCountAsRunningTorque) {
  sim::LockParams p = TorqueRig::lockWithDrag(114.0);
  p.slopeMnmPerDeg = 10.0;
  TorqueRig r(p);
  r.toIdleAtRatedCurrent();
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":15,\"dir\":-1"));
  r.keepAlive(2500);
  ASSERT_EQ(r.eventValue("rapid_limit", "mrps"), 3600);
  ASSERT_TRUE(r.cmd("\"op\":\"read\",\"to\":25,\"dir\":1,\"stop_mNm\":40"));
  r.keepAlive(8000);
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_STREQ(d["why"], "torque_stop");
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":12,\"dir\":-1"));
  r.keepAlive(2000);
  EXPECT_EQ(r.count("evt", "rapid_limit"), 1);
}

// A rapid speed set in the lock profile is used as it is.
TEST(Speeds, ASetRapidSpeedIsNotTorqueLimited) {
  TorqueRig r(200.0);
  r.toIdleAtRatedCurrent();
  ASSERT_TRUE(r.set("rapid_mrps", 2400));
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.4 * 3200);
  EXPECT_EQ(r.count("evt", "rapid_limit"), 0);
  EXPECT_EQ(r.count("evt", "torque_margin"), 0);
}

// The log belongs to the run: the next run starts again at 2.4 rev/s.
TEST(Speeds, ANewRunForgetsTheRunningTorque) {
  TorqueRig r(114.0);
  r.toIdleAtRatedCurrent();
  r.startAndGoto();
  r.keepAlive(1000);
  ASSERT_EQ(r.eventValue("rapid_limit", "mrps"), 3600);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.4 * 3200);
  EXPECT_EQ(r.count("evt", "rapid_limit"), 2);
}

TEST(Speeds, MaxIsNeverAboveTheMachineLimits) {
  SpeedRig r;
  r.toManualIdle();
  ASSERT_TRUE(r.set("max_speed_mrps", 2000));
  ASSERT_TRUE(r.set("max_accel_mrps2", 6000));
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  r.startAndGoto();
  EXPECT_DOUBLE_EQ(r.w().stepper.speedSps(), 2.0 * 3200);
  EXPECT_DOUBLE_EQ(r.w().stepper.accelSps2(), 6.0 * 3200);  // rule: 8 rev/s2
}

TEST(Speeds, AManualMoveAboveTheMaximumDialSpeedIsRefused) {
  SpeedRig r;
  r.toManualIdle();
  ASSERT_TRUE(r.set("max_speed_mrps", 1000));
  ASSERT_TRUE(r.set("feed_mnps", 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_TRUE(r.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":100"));  // 1 rev/s
  r.keepAlive(1500);  // the jog ends when it is not repeated
  ASSERT_FALSE(r.w().stepper.isRunning());
  EXPECT_FALSE(r.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":101"));
  EXPECT_EQ(r.lastWhy, "too_fast");
}

// Hold-to-run means the motion lasts "as long as it is pressed" (design,
// Glossary). The 0.5 s timeout is for a host that goes quiet; a host that
// sees the release says so, as Grbl's Jog Cancel and LinuxCNC's JOG_STOP do.
TEST(Manual, JogStopEndsAJogAtOnce) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"jog_stop\""));  // no jog under way: accepted
  for (int i = 0; i < 4; ++i) {
    EXPECT_TRUE(r.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":1.0"));
    r.w().runMs(125);
  }
  ASSERT_TRUE(r.w().stepper.isRunning());
  EXPECT_TRUE(r.cmd("\"op\":\"jog_stop\""));
  r.keepAlive(100);  // far inside the 0.5 s hold-to-run timeout
  EXPECT_FALSE(r.w().stepper.isRunning());
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "released");
  // A goto is not a jog: jog_stop leaves it alone.
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  r.keepAlive(100);
  EXPECT_TRUE(r.cmd("\"op\":\"jog_stop\""));
  r.keepAlive(100);
  EXPECT_TRUE(r.w().stepper.isRunning());
}

TEST(Manual, JogStopIsRefusedOutsideManualExecute) {
  Rig r;
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"jog_stop\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
}

// A host that connects after the dial position was set learns it from the
// answer to hello, as a Grbl host learns the work coordinate offset from
// the status report.
TEST(Manual, DialZeroIsReportedAfterHelloAndAfterEachDialCommand) {
  Rig r;
  r.toIdle();
  r.w().send(R"({"t":"hello","proto":2})");
  r.w().runMs(5);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_TRUE(d["am"].isNull());
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(safecracker::State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(safecracker::State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(safecracker::State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":25,\"dir\":1,\"turns\":0"));
  r.keepAlive(3000);
  ASSERT_FALSE(r.w().stepper.isRunning());
  const int before = r.count("evt", "dial_zero");
  EXPECT_TRUE(r.cmd("\"op\":\"dial\",\"n\":10"));
  EXPECT_EQ(r.count("evt", "dial_zero"), before + 1);
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  // The dial shows 10 of 100 at the present angle: zero is 36 degrees back.
  const double zero = (d["am"].as<double>() / 1000.0);
  JsonDocument sample;
  ASSERT_TRUE(r.last("d", nullptr, sample));
  EXPECT_NEAR((sample["am"].as<double>() / 1000.0) - zero, 36.0, 0.1);
  EXPECT_FALSE(r.cmd("\"op\":\"dial\",\"n\":100"));  // refused: no event
  EXPECT_EQ(r.count("evt", "dial_zero"), before + 1);
  r.w().send(R"({"t":"hello","proto":2})");
  r.w().runMs(5);
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_NEAR((d["am"].as<double>() / 1000.0), zero, 0.0005);
}

TEST(Manual, HostHeartbeatTimeoutStopsHostCommandedMotion) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":3"));
  r.w().runMs(400);
  EXPECT_TRUE(r.w().stepper.isRunning());
  r.w().runMs(1000);  // more than 0.5 s without a message, then the stop
  EXPECT_FALSE(r.w().stepper.isRunning());
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "heartbeat");
  EXPECT_EQ(r.m().state(), State::Execute);  // not a fault
}

TEST(Manual, GoToNumberAndDialPosition) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":25,\"dir\":1,\"turns\":1"));
  r.keepAlive(4000);
  EXPECT_FALSE(r.w().stepper.isRunning());
  EXPECT_NEAR(r.w().angle.dialDeg, 360.0 + 90.0, 0.2);
  EXPECT_NEAR(r.m().dialMnum(), 25000, 60);
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":90,\"dir\":-1"));
  r.keepAlive(3000);
  EXPECT_NEAR(r.w().angle.dialDeg, 360.0 - 36.0, 0.2);
  EXPECT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));  // Set zero
  EXPECT_NEAR(r.m().dialMnum(), 0, 30);
  EXPECT_FALSE(r.cmd("\"op\":\"goto\",\"to\":100"));
  EXPECT_EQ(r.lastWhy, "out_of_range");
}

// With the wheel-pack model the simulated lock answers as a wheel pack: four
// turns one way pick up all three wheels, and the load cell then shows the
// dial's drag plus theirs (30 + 3 x 40 mN.m, lock_model.h). The drive holds
// that torque at rest, away from the contact region.
TEST(Manual, TheWheelPackModelGivesTheTorque) {
  sim::LockParams p;
  p.wheelPack = sim::LockModelParams();
  Rig r(p);
  r.toManualExecute();
  ASSERT_TRUE(r.w().wheelPack.has_value());
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":4"));
  r.keepAlive(500);
  EXPECT_TRUE(r.w().stepper.isRunning());
  for (int i = 0; i < 100 && r.w().stepper.isRunning(); ++i) {
    r.keepAlive(125);
  }
  EXPECT_FALSE(r.w().stepper.isRunning());
  EXPECT_EQ(r.m().state(), State::Execute);  // the torque limit did not trip
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "target");
  EXPECT_EQ(r.w().wheelPack->carriedWheels(), 3);
  EXPECT_NEAR(r.w().wheelPack->dialNum(), 50.0, 0.1);
  const double mnm = (r.w().loadCell.value - p.tareCounts) / p.countsPerMnm;
  EXPECT_NEAR(mnm, 150.0, 1.0);
}

TEST(Manual, ReadingFindsTheContactPoint) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":15"));
  r.keepAlive(1500);
  EXPECT_TRUE(r.cmd("\"op\":\"read\",\"to\":22,\"dir\":1,\"stop_mNm\":2.0"));
  r.keepAlive(9000);
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "torque_stop");
  EXPECT_EQ(d["fit"], "ok");
  // The design asks for a contact point within 0.45 degree (0.125 number).
  EXPECT_NEAR(d["cp"].as<double>(), 20.0, 0.125);
}

// A reading ends on the rise above its own baseline, so the same stop setting
// works whatever the free-running drag of the lock is.
TEST(Manual, ReadingStopDoesNotDependOnDrag) {
  for (const double drag : {2.0, 20.0, 45.0}) {
    sim::LockParams p;
    p.dragMnm = drag;
    Rig r(p);
    r.toManualExecute();
    EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":15"));
    r.keepAlive(1500);
    EXPECT_TRUE(r.cmd("\"op\":\"read\",\"to\":25,\"dir\":1,\"stop_mNm\":2.0"));
    r.keepAlive(9000);
    JsonDocument d;
    ASSERT_TRUE(r.last("done", nullptr, d)) << drag;
    EXPECT_EQ(d["why"], "torque_stop") << drag;
    EXPECT_EQ(d["fit"], "ok") << drag;
    EXPECT_NEAR(d["cp"].as<double>(), 20.0, 0.125) << drag;
  }
}

// With no contact point inside the travel, the reading ends at its target and
// the fit reports that it found none.
TEST(Manual, ReadingWithoutAContactPointEndsAtItsTarget) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":12"));
  r.keepAlive(1500);
  EXPECT_TRUE(r.cmd("\"op\":\"read\",\"to\":18,\"dir\":1,\"stop_mNm\":2.0"));
  r.keepAlive(9000);
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_EQ(d["why"], "target");
  EXPECT_EQ(d["fit"], "no_contact");
}

TEST(Faults, TorqueLimitActsWithinOneSample) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;  // 200 mN.m per degree past it; the limit is 60 mN.m
  Rig r(p);
  r.toManualExecute();
  // A turn at the measurement feed rate that meets the hard stop.
  EXPECT_TRUE(r.cmd("\"op\":\"read\",\"to\":40,\"dir\":1,\"stop_mNm\":1000"));
  for (int i = 0; i < 60000 && r.m().state() == State::Execute; ++i) {
    if (i % 250 == 0) r.w().send("{\"t\":\"ping\",\"n\":1}");
    r.w().step();
  }
  expectAborted(r, Fault::TorqueLimit);
  // (60 - 20 drag) / 200 = 0.2 degree to the limit, plus at most one sample
  // period of travel (0.045 degree) and the pairing delay.
  EXPECT_LT(r.w().angle.dialDeg, 100.0 + 0.2 + 0.045 + 0.01);
  EXPECT_EQ(r.w().flash.depth, 0);
}

TEST(Faults, TorqueLimitIsTwoSided) {
  Rig r;
  r.toManualExecute();
  // A load on the other side of the reference tare value.
  r.w().lock.tareCounts -= 61 * 17000;
  r.w().runMs(30);
  expectAborted(r, Fault::TorqueLimit);
}

TEST(Faults, FollowingErrorWhenTheMotorStalls) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;
  p.stallMnm = 40.0;  // the motor stalls before the torque limit of 60 mN.m
  Rig r(p);
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":1"));
  r.keepAlive(3000);
  expectAborted(r, Fault::FollowingError);
  EXPECT_LT(r.w().angle.dialDeg, 100.5);
}

// After a stall or a hard stop the dial holder may have slipped, which the
// angle sensor on the motor cannot see. The
// dial position is gone until Set zero, and the fault record says why.
namespace {
void expectPositionLost(Rig& r, const char* why) {
  EXPECT_FALSE(r.m().dialPositionKnown());
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_TRUE(d["am"].isNull());
  EXPECT_EQ(d["why"], why);
  // The fault record goes first, then the dial position it cleared.
  int fault = -1, zero = -1;
  for (size_t i = 0; i < r.w().capture.lines.size(); ++i) {
    const std::string& line = r.w().capture.lines[i];
    if (line.find("\"code\":\"fault\"") != std::string::npos) {
      fault = static_cast<int>(i);
    }
    if (line.find("\"code\":\"dial_zero\"") != std::string::npos) {
      zero = static_cast<int>(i);
    }
  }
  EXPECT_LT(fault, zero);
  // A host that connects now learns it too.
  r.w().send(R"({"t":"hello","proto":2})");
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_TRUE(d["am"].isNull());
  EXPECT_EQ(d["why"], why);
}

// Clear, then a Manual session: every command that dials a number is
// refused until Set zero, and works after it.
void expectSetZeroNeeded(Rig& r) {
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_FALSE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":-1"));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");
  EXPECT_FALSE(r.cmd("\"op\":\"read\",\"to\":40,\"dir\":-1"));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");
  EXPECT_FALSE(r.cmd("\"op\":\"try\",\"n\":[10,20,30]"));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  EXPECT_TRUE(r.m().dialPositionKnown());
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_FALSE(d["am"].isNull());
  EXPECT_TRUE(d["why"].isNull());
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":-1")) << r.lastWhy;
  // A host that connects now is told the same: the position is set, and
  // the cause of the loss has gone with it.
  r.w().capture.lines.clear();
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(r.last("evt", "dial_zero", d));
  EXPECT_FALSE(d["am"].isNull());
  EXPECT_TRUE(d["why"].isNull());
}
}  // namespace

TEST(DialPosition, AStallClearsItUntilSetZero) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;
  p.stallMnm = 40.0;  // the motor stalls before the torque limit of 60 mN.m
  Rig r(p);
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":40,\"dir\":1"));
  r.keepAlive(3000);
  expectAborted(r, Fault::FollowingError);
  expectPositionLost(r, "following_error");
  expectSetZeroNeeded(r);
}

TEST(DialPosition, AHardStopAtTheTorqueLimitClearsIt) {
  sim::LockParams p;
  p.hardStopDeg = 100.0;
  Rig r(p);
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"read\",\"to\":40,\"dir\":1,\"stop_mNm\":1000"));
  for (int i = 0; i < 60000 && r.m().state() == State::Execute; ++i) {
    if (i % 250 == 0) r.w().send("{\"t\":\"ping\",\"n\":1}");
    r.w().step();
  }
  expectAborted(r, Fault::TorqueLimit);
  expectPositionLost(r, "torque_limit");
  expectSetZeroNeeded(r);
}

// Faults that cannot load the dial holder past the motor's own torque keep
// the dial position: the driver is switched off and the dial coasts with
// the rotor.
TEST(DialPosition, OtherFaultsKeepIt) {
  for (const Fault f : {Fault::MotionTimeout, Fault::Encoder,
                        Fault::LoadCellData, Fault::Driver}) {
    Rig r;
    r.toManualExecute();
    r.w().capture.lines.clear();
    r.m().faultRaised(f);
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
    EXPECT_TRUE(r.m().dialPositionKnown()) << safecracker::faultCode(f);
    EXPECT_EQ(r.count("evt", "dial_zero"), 0) << safecracker::faultCode(f);
  }
}

// A torque limit that trips while the robot is already Aborting or Aborted,
// after another fault, still clears it.
TEST(DialPosition, ALaterFaultOfTheSameAbortClearsIt) {
  Rig r;
  r.toManualExecute();
  r.m().faultRaised(Fault::MotionTimeout);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  ASSERT_TRUE(r.m().dialPositionKnown());
  r.m().faultRaised(Fault::TorqueLimit);
  r.w().runMs(20);
  EXPECT_EQ(r.m().fault(), Fault::MotionTimeout);  // the first stays
  expectPositionLost(r, "torque_limit");
}

// The following error limit's speed ramp (procedures.md, "Requirements
// outside the procedure"): LinuxCNC's MIN_FERROR and FERROR, drawn from the
// limit at rest to the limit at the maximum dial speed.
TEST(Faults, TheFollowingErrorLimitRisesWithSpeed) {
  safecracker::SamplerLimits lim{};
  lim.ferrLimitMdeg = 8200;
  lim.maxSpeedMHz = 12800000;  // 4 rev/s at 3,200 steps a turn
  EXPECT_EQ(safecracker::ferrLimitAt(lim, 0), 8200);  // no ramp set
  lim.ferrMinMdeg = 3600;
  EXPECT_EQ(safecracker::ferrLimitAt(lim, 0), 3600);
  EXPECT_EQ(safecracker::ferrLimitAt(lim, 3200000), 4750);   // 1 rev/s
  EXPECT_EQ(safecracker::ferrLimitAt(lim, -6400000), 5900);  // either way
  EXPECT_EQ(safecracker::ferrLimitAt(lim, 12800000), 8200);
  EXPECT_EQ(safecracker::ferrLimitAt(lim, 20000000), 8200);  // capped
}

// One skipped step cycle is 7.2 degrees, but at rest the encoder's
// nonlinearity and the drive's play can take 2.2 of it. A dial that slips
// 5 degrees at rest passes a flat limit of 7.2 and trips the ramp's 3.6.
TEST(Faults, ASlipAtRestPassesAFlatLimitAndTripsTheRamp) {
  for (const bool ramp : {false, true}) {
    Rig r;
    r.w().store.values["ferr_lim_mdeg"] = 7200;
    if (ramp) {
      r.w().store.values["ferr_min_mdeg"] = 3600;
    }
    r.toManualExecute();
    r.w().runMs(20);
    r.w().dialOffsetDeg -= 5.0;
    r.keepAlive(50);
    if (ramp) {
      expectAborted(r, Fault::FollowingError);
    } else {
      EXPECT_EQ(r.m().state(), State::Execute);
    }
  }
}

TEST(Faults, AMoveAtTheRapidSpeedRunsWithinTheRamp) {
  Rig r;
  r.w().store.values["ferr_lim_mdeg"] = 8200;
  r.w().store.values["ferr_min_mdeg"] = 3600;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1"));
  r.keepAlive(3000);
  EXPECT_EQ(r.m().state(), State::Execute);
}

TEST(Faults, ARampThatFallsWithSpeedRefusesStart) {
  Rig r;
  r.w().store.values["ferr_lim_mdeg"] = 3400;
  r.w().store.values["ferr_min_mdeg"] = 3600;
  r.toIdle();
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "over_limit:ferr_min_mdeg");
}

TEST(Faults, LoadCellDataRepeatedBadSamples) {
  Rig r;
  r.toManualExecute();
  r.w().loadCell.readResult = safecracker::Status::Invalid;
  r.w().runMs(100);
  expectAborted(r, Fault::LoadCellData);
}

TEST(Faults, LoadCellSilentIsCaughtByTheEncoderTask) {
  Rig r;
  r.toManualExecute();
  r.w().loadCellRuns = false;
  r.w().runMs(100);  // lc_age_ms is 50
  expectAborted(r, Fault::LoadCellData);
}

TEST(Faults, EncoderReadErrorAndStuckEncoderTask) {
  {
    Rig r;
    r.toManualExecute();
    r.w().angle.readResult = safecracker::Status::Timeout;
    r.w().runMs(5);
    expectAborted(r, Fault::Encoder);
  }
  {
    Rig r;
    r.toManualExecute();
    r.w().encoderRuns = false;  // caught by the Load cell task
    r.w().runMs(40);
    expectAborted(r, Fault::Encoder);
  }
}

// The fault record names the angle sensor's cause, taken when the fault is
// raised, and keeps it in the copy sent after the next hello. A Clear that
// works ends it.
TEST(Faults, EncoderFaultRecordCarriesTheSensorsCause) {
  Rig r;
  r.toManualExecute();
  r.w().angle.readResult = safecracker::Status::IoError;
  r.w().angle.problemCode = "no_answer";
  r.w().runMs(5);
  expectAborted(r, Fault::Encoder);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "fault", d));
  EXPECT_STREQ(d["why"] | "", "no_answer");
  r.w().angle.problemCode = "no_magnet";  // a later read says something else
  r.w().send(R"({"t":"hello","proto":2})");
  r.w().runMs(2);
  ASSERT_TRUE(r.last("evt", "fault", d));
  EXPECT_STREQ(d["why"] | "", "no_answer");
  r.w().angle.readResult = safecracker::Status::Ok;
  r.w().angle.problemCode = nullptr;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
  r.w().stepper.pressStopButton();
  r.w().runMs(50);
  expectAborted(r, Fault::StopButton);
  ASSERT_TRUE(r.last("evt", "fault", d));
  EXPECT_STREQ(d["why"] | "", "supply_off");  // the button's own cause
}

// Each fault record names one cause where the robot can tell which.
std::string faultWhy(Rig& r) {
  JsonDocument d;
  if (!r.last("evt", "fault", d)) return "(no fault record)";
  return d["why"].isNull() ? "(none)" : std::string(d["why"] | "");
}

TEST(Faults, EachRecordNamesItsCause) {
  {
    Rig r;  // DOUT not high after pulse 25, sample after sample
    r.toManualExecute();
    r.w().loadCell.readResult = safecracker::Status::Invalid;
    r.w().runMs(100);
    expectAborted(r, Fault::LoadCellData);
    EXPECT_EQ(faultWhy(r), "dout_low");
  }
  {
    Rig r;  // HX711 datasheet p. 4: saturated at 7FFFFFh
    r.toManualExecute();
    r.w().loadCell.stuck = true;
    r.w().loadCell.stuckValue = 0x7FFFFF;
    r.w().loadCell.readResult = safecracker::Status::Invalid;
    r.w().runMs(100);
    expectAborted(r, Fault::LoadCellData);
    EXPECT_EQ(faultWhy(r), "saturated");
  }
  {
    Rig r;  // and at 800000h
    r.toManualExecute();
    r.w().loadCell.stuck = true;
    r.w().loadCell.stuckValue = -0x800000;
    r.w().loadCell.readResult = safecracker::Status::Invalid;
    r.w().runMs(100);
    expectAborted(r, Fault::LoadCellData);
    EXPECT_EQ(faultWhy(r), "saturated");
  }
  {
    Rig r;  // the next sample overtook every read (Hx711Reader: Timeout)
    r.toManualExecute();
    r.w().loadCell.readResult = safecracker::Status::Timeout;
    r.w().runMs(100);
    expectAborted(r, Fault::LoadCellData);
    EXPECT_EQ(faultWhy(r), "overrun");
  }
  {
    Rig r;
    r.toManualExecute();
    r.w().loadCellRuns = false;
    r.w().runMs(100);
    expectAborted(r, Fault::LoadCellData);
    EXPECT_EQ(faultWhy(r), "stale");
  }
  {
    Rig r;
    r.toManualExecute();
    r.w().encoderRuns = false;
    r.w().runMs(40);
    expectAborted(r, Fault::Encoder);
    EXPECT_EQ(faultWhy(r), "stale");
  }
  {
    Rig r;  // the angle sensor's own cause of a failed read
    r.toManualExecute();
    r.w().angle.readResult = safecracker::Status::Timeout;
    r.w().angle.problemCode = "bus_stuck";
    r.w().runMs(10);
    expectAborted(r, Fault::Encoder);
    EXPECT_EQ(faultWhy(r), "bus_stuck");
  }
  // One cause per DRV_STATUS short flag: the coil is named.
  const struct {
    bool safecracker::DriverStatus::*flag;
    const char* why;
  } shorts[] = {
      {&safecracker::DriverStatus::shortToGroundA, "short_to_ground_a"},
      {&safecracker::DriverStatus::shortToGroundB, "short_to_ground_b"},
      {&safecracker::DriverStatus::lowSideShortA, "low_side_short_a"},
      {&safecracker::DriverStatus::lowSideShortB, "low_side_short_b"},
      {&safecracker::DriverStatus::chargePumpUv, "charge_pump_undervoltage"},
  };
  for (const auto& c : shorts) {
    Rig r;
    r.toManualExecute();
    r.w().stepper.status.*c.flag = true;
    r.w().runMs(1100);
    expectAborted(r, Fault::Driver);
    EXPECT_EQ(faultWhy(r), c.why);
  }
  {
    Rig r;  // a silent driver that names nothing
    r.toManualExecute();
    r.w().stepper.statusResult = safecracker::Status::Timeout;
    r.w().runMs(1100);
    expectAborted(r, Fault::DriverComm);
    EXPECT_EQ(faultWhy(r), "no_answer");
  }
  for (const char* problem : {"no_echo", "bad_reply", "wrong_chip"}) {
    Rig r;  // the driver's own cause
    r.toManualExecute();
    r.w().stepper.statusResult = safecracker::Status::IoError;
    r.w().stepper.commProblemCode = problem;
    r.w().runMs(1100);
    expectAborted(r, Fault::DriverComm);
    EXPECT_EQ(faultWhy(r), problem);
  }
  {
    Rig r;
    r.toIdle();
    EXPECT_TRUE(r.cmd("\"op\":\"abort\""));
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
    EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
    ASSERT_TRUE(r.w().runUntil(State::Stopped, 200));
    r.w().angle.magnetOk = false;
    r.w().angle.problemCode = "no_magnet";
    r.w().loadCell.selfTestResult = safecracker::Status::Timeout;
    EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 1000));  // after the 250 ms
    expectAborted(r, Fault::SelfTest);
    EXPECT_EQ(faultWhy(r), "encoder:no_magnet,load_cell:no_samples");
  }
  {
    Rig r;  // each part with its own cause, the driver's first
    r.toIdle();
    EXPECT_TRUE(r.cmd("\"op\":\"abort\""));
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
    EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
    ASSERT_TRUE(r.w().runUntil(State::Stopped, 200));
    r.w().stepper.statusResult = safecracker::Status::IoError;
    r.w().stepper.commProblemCode = "bad_reply";
    r.w().loadCell.selfTestResult = safecracker::Status::Invalid;
    EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 1000));
    expectAborted(r, Fault::SelfTest);
    EXPECT_EQ(faultWhy(r), "driver:bad_reply,load_cell:bad_samples");
  }
}

// A restart the chip names more finely than ResetReason carries that name.
TEST(Faults, AResetFaultCarriesTheChipsOwnReason) {
  Rig r;
  r.m().begin(safecracker::ResetReason::Watchdog, nullptr, "task_watchdog");
  r.w().send(R"({"t":"hello","proto":2})");
  r.w().runMs(5);
  expectAborted(r, Fault::ResetReason);
  EXPECT_EQ(faultWhy(r), "task_watchdog");
}

TEST(Sampling, TheEncodersOwnReadingIsKeptFromTheLastGoodRead) {
  Rig r;
  r.toIdle();
  // A quarter turn by hand, with the driver disabled.
  r.w().dialOffsetDeg = 90.0;
  r.w().runMs(2);
  EXPECT_EQ(r.w().sampler.encCounts(), sim::kEncoderCounts / 4);
  // A failed read leaves the last good reading in place.
  r.w().angle.readResult = safecracker::Status::Timeout;
  r.w().dialOffsetDeg = 180.0;
  r.w().runMs(2);
  EXPECT_EQ(r.w().sampler.encCounts(), sim::kEncoderCounts / 4);
}

TEST(Faults, DriverFlagsAndCommunication) {
  {
    Rig r;
    r.toManualExecute();
    r.w().stepper.status.shortToGroundA = true;
    r.w().runMs(1100);  // polled every 1 s
    expectAborted(r, Fault::Driver);
  }
  {
    Rig r;
    r.toManualExecute();
    r.w().stepper.statusResult = safecracker::Status::Timeout;
    r.w().runMs(1100);
    expectAborted(r, Fault::DriverComm);
  }
  {
    Rig r;  // checked before every move as well
    r.toManualExecute();
    r.w().stepper.status.overtemp = true;
    EXPECT_FALSE(r.cmd("\"op\":\"jog\",\"dir\":1"));
    expectAborted(r, Fault::Driver);
  }
  {
    Rig r;  // the overtemperature prewarning is a warning only
    r.toManualExecute();
    r.w().stepper.status.overtempWarning = true;
    r.w().runMs(1100);
    EXPECT_EQ(r.m().state(), State::Execute);
    JsonDocument d;
    EXPECT_TRUE(r.last("evt", "otpw", d));
  }
}

// A driver that refuses its settings has written no register. That is
// neither a pressed Stop button nor a broken wire, and it stays until a
// setting changes.
TEST(Faults, ADriverThatRefusesItsSettingsIsItsOwnFault) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.w().stepper.configureResult = safecracker::Status::Invalid;
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  expectAborted(r, Fault::DriverSettings);
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  r.w().runMs(50);
  expectAborted(r, Fault::DriverSettings);  // the settings are unchanged
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"sc_hend\",\"v\":3"));
  r.w().stepper.configureResult = safecracker::Status::Ok;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
}

// The step pulse generator is not the driver's UART: a generator that did
// not start, or that refuses a move or a speed, has its own fault.
TEST(Faults, AStepGeneratorThatDidNotStartIsItsOwnFault) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.w().stepper.enableResult = safecracker::Status::IoError;
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  expectAborted(r, Fault::StepGenerator);
}

// The sketch raises the fault itself when the generator did not start, so
// that the robot shows it at start-up and not at the first Start.
TEST(Faults, AStepGeneratorFaultRaisedBeforeTheFirstPassShowsAtStartUp) {
  Rig r;
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.m().faultRaised(Fault::StepGenerator);
  expectAborted(r, Fault::StepGenerator);
  JsonDocument d;
  EXPECT_FALSE(r.last("evt", "self_test", d));  // it never reached Resetting
  // Clear and Reset pass, because the sensors and the driver's UART are
  // sound. Start then meets the driver's own refusal.
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
}

TEST(Faults, AStepGeneratorThatRefusesAMoveOrASpeed) {
  {
    Rig r;  // the first move of the procedure
    r.toProductionIdle();
    r.w().stepper.moveResult = safecracker::Status::IoError;
    EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
    ASSERT_TRUE(r.w().runUntil(State::Aborted, 5000));  // after the tare
    expectAborted(r, Fault::StepGenerator);
  }
  {
    Rig r;  // the speed of the move, at the end of the reversal zone
    r.toManualExecute();
    ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1"));
    r.w().stepper.speedResult = safecracker::Status::IoError;
    r.keepAlive(600);
    expectAborted(r, Fault::StepGenerator);
  }
}

TEST(Faults, DriverResetIsRewrittenInClearing) {
  Rig r;
  r.toManualExecute();
  r.w().stepper.status.reset = true;  // GSTAT reset: registers at reset values
  r.w().runMs(1100);
  expectAborted(r, Fault::Driver);
  const int before = r.w().stepper.configureCount;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_EQ(r.w().stepper.configureCount, before + 1);
  EXPECT_EQ(r.w().stepper.lastConfig.runCurrentMa, 900);
  EXPECT_FALSE(r.w().stepper.latched());
  EXPECT_FALSE(r.w().stepper.enabled());
}

// The hardware Stop button opens the enable line and the motor supply. While
// it is pressed the driver does not answer, and after the release its
// registers are back at their reset values.
TEST(StopButton, LatchesUntilReleasedAndCleared) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"jog\",\"dir\":1"));
  r.keepAlive(300);
  ASSERT_TRUE(r.w().stepper.isRunning());
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  expectAborted(r, Fault::StopButton);
  JsonDocument d;
  ASSERT_TRUE(r.last("done", nullptr, d));
  EXPECT_STREQ(d["why"], "fault");
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  r.w().runMs(50);
  expectAborted(r, Fault::StopButton);  // still pressed
  r.w().stepper.releaseStopButton();
  ASSERT_TRUE(r.w().stepper.status.reset);  // the driver lost its supply
  const int before = r.w().stepper.configureCount;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_EQ(r.w().stepper.configureCount, before + 1);  // registers rewritten
  EXPECT_FALSE(r.w().stepper.status.reset);
  EXPECT_FALSE(r.w().stepper.latched());
  EXPECT_FALSE(r.w().stepper.enabled());
}

TEST(StopButton, PressedInStoppedAbortsOnTheNextPass) {
  Rig r;
  r.toIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  expectAborted(r, Fault::StopButton);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "fault", d));
  EXPECT_STREQ(d["state"], "Stopped");      // where the robot was
  EXPECT_FALSE(r.cmd("\"op\":\"reset\""));  // Clear comes first
}

TEST(StopButton, PressedInIdleAbortsOnTheNextPass) {
  Rig r;
  r.toIdle();
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  expectAborted(r, Fault::StopButton);
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
}

TEST(StopButton, HeldDownIsReportedOnce) {
  Rig r;
  r.toIdle();
  r.w().stepper.pressStopButton();
  r.w().runMs(2000);
  expectAborted(r, Fault::StopButton);
  EXPECT_EQ(r.count("evt", "fault"), 1);
}

TEST(StopButton, PressedAfterAnotherFaultIsNamedAtClear) {
  Rig r;
  r.toManualExecute();
  r.w().angle.magnetOk = false;
  r.w().angle.readResult = safecracker::Status::IoError;
  r.w().runMs(100);
  expectAborted(r, Fault::Encoder);
  r.w().stepper.pressStopButton();
  r.w().angle.magnetOk = true;
  r.w().angle.readResult = safecracker::Status::Ok;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  r.w().runMs(50);
  expectAborted(r, Fault::StopButton);
  r.w().stepper.releaseStopButton();
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
}

TEST(StopButton, CanBeClearedOnARobotWithNoSettings) {
  Rig r(sim::LockParams(), false);  // a new robot: no robot settings
  r.w().stepper.pressStopButton();
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.w().runMs(400);
  expectAborted(r, Fault::StopButton);
  r.w().stepper.releaseStopButton();
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  // The reset flag alone does not keep the fault: Starting writes the whole
  // configuration before it enables the driver.
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
  r.w().runMs(1000);
  EXPECT_EQ(r.m().state(), State::Stopped);  // Reset is now the operator's
}

TEST(StopButton, ASilentDriverWithTheButtonReleasedIsACommunicationFault) {
  Rig r;
  r.toManualExecute();
  r.w().stepper.statusResult = safecracker::Status::Timeout;
  r.w().runMs(1100);
  expectAborted(r, Fault::DriverComm);
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  r.w().runMs(50);
  expectAborted(r, Fault::DriverComm);  // still silent
  r.w().stepper.statusResult = safecracker::Status::Ok;
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
}

TEST(Faults, MotionTimeout) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1"));
  r.keepAlive(200);
  // The step generator keeps running past the end of the move.
  for (int i = 0; i < 12 && r.m().state() == State::Execute; ++i) {
    EXPECT_EQ(r.w().stepper.runForward(), safecracker::Status::Ok);
    r.keepAlive(500);
  }
  expectAborted(r, Fault::MotionTimeout);
}

TEST(Faults, SampleLogWriteFailure) {
  Rig r;
  r.toManualExecute();
  r.w().log.fail = true;
  r.keepAlive(100);
  expectAborted(r, Fault::SampleLog);
  EXPECT_EQ(faultWhy(r), "write_check");  // read back differs
}

// The ring stops when it is full of unsaved records. Until run storage
// copies them to flash, the Machine releases them, so that a robot left
// enabled for longer than the ring keeps logging.
TEST(Faults, TheRingKeepsTakingSamplesPastItsLength) {
  Rig r;
  r.toManualExecute();
  const uint32_t capacity = r.w().log.capacity();
  r.w().runMs((capacity + 800) * 1000LL / 80);  // 80 samples per second
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.m().fault(), Fault::None);
  EXPECT_LT(r.w().log.unsavedCount(), capacity / 2 + 2);
  // The newest sample is in the ring, and so is one from half a ring ago.
  const uint32_t newest = r.w().log.nextSeq() - 1;
  safecracker::Sample s{};
  EXPECT_EQ(r.w().log.read(newest, s), safecracker::Status::Ok);
  EXPECT_EQ(r.w().log.read(newest - capacity / 2, s), safecracker::Status::Ok);
}

TEST(Faults, SavedMarkWriteFailure) {
  Rig r;
  r.toManualExecute();
  r.w().log.failMark = true;
  // The session is stored, so the mark first moves at the save the 75% rule
  // asks for. That save fails with the mark, the session is no longer
  // stored, and the release of the ring meets the same failed write.
  r.w().runMs((r.w().log.capacity() * 3 / 4 + 160) * 1000LL / 80);
  expectAborted(r, Fault::SampleLog);
  EXPECT_EQ(faultWhy(r), "write_check");
}

TEST(Faults, TareFarFromTheReferenceTareValue) {
  Rig r;
  r.toIdle();
  r.runSettings();
  r.w().lock.tareCounts += 55 * 17000;  // 55 mN.m off; the tolerance is 50
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  r.w().runMs(1500);
  expectAborted(r, Fault::Tare);
}

TEST(Faults, LoadCellNoiseIsReportedAtEveryStart) {
  Rig r;
  r.toManualExecute();
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "lc_noise", d));
  // The simulated load cell's noise is 0.02 mN.m.
  EXPECT_NEAR(d["unm"].as<int>(), 20, 6);
  EXPECT_EQ(d["lim_unm"].as<int>(), 110);
}

TEST(Faults, LoadCellNoiseOverItsLimitRefusesTheStart) {
  sim::LockParams p;
  p.noiseMnm = 0.2;  // the limit is 0.11 mN.m, refused above 0.128
  Rig r(p);
  r.toIdle();
  r.runSettings();
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  r.w().runMs(1500);
  expectAborted(r, Fault::LcNoise);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "lc_noise", d));
  EXPECT_GT(d["unm"].as<int>(), 128);
  // A higher limit lets the same load cell start.
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_noise_lim\",\"v\":250"));
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
}

TEST(Faults, AbortCommandAndSecondStop) {
  Rig r;
  r.toManualExecute();
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":5"));
  r.w().runMs(600);
  // Stop: controlled stop, then driver disabled. A second Stop disables at
  // once.
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  r.w().runMs(2);
  EXPECT_EQ(r.m().state(), State::Stopping);
  EXPECT_TRUE(r.w().stepper.isRunning());
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  EXPECT_FALSE(r.w().stepper.enabled());
  EXPECT_FALSE(r.w().stepper.isRunning());
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 100));
  EXPECT_TRUE(r.cmd("\"op\":\"abort\""));
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 100));
  EXPECT_TRUE(r.w().stepper.latched());
  EXPECT_FALSE(r.cmd("\"op\":\"reset\""));  // only Clear leaves Aborted
  EXPECT_TRUE(r.cmd("\"op\":\"clear\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 100));
}

// After a restart the ring on the FRAM chip still holds samples, and it
// refuses a sequence number that goes back.
TEST(Sampling, SequenceNumbersGoOnFromTheRingAfterARestart) {
  Rig r;
  for (uint32_t seq = 0; seq < 100; ++seq) {
    ASSERT_EQ(r.w().log.append({seq, 1000 + seq, 0, 0, 123456, 0}),
              safecracker::Status::Ok);
  }
  r.toManualExecute();  // the driver is enabled: a refused sample is a fault
  r.w().runMs(500);
  EXPECT_EQ(r.m().state(), State::Execute);
  JsonDocument d;
  int64_t first = -1;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) == DeserializationError::Ok && d["t"] == "d") {
      first = d["s"].as<int64_t>();
      break;
    }
  }
  EXPECT_EQ(first, 100);
  safecracker::Sample s{};
  EXPECT_EQ(r.w().log.read(99, s), safecracker::Status::Ok);  // the old one
  EXPECT_EQ(r.w().log.read(100, s), safecracker::Status::Ok);
}

// What the sample lines of the capture say, taken together.
struct SampleLines {
  int n = 0;
  int notStored = 0;  // lines with the flag "not stored on the robot"
  int64_t first = -1;
  int64_t last = -1;
};

// Reads the capture's sample lines, checks that no number is missing, and
// empties the capture.
static SampleLines sampleLines(Rig& r) {
  SampleLines out;
  JsonDocument d;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok || d["t"] != "d")
      continue;
    const int64_t seq = d["s"].as<int64_t>();
    if (out.n > 0) {
      EXPECT_EQ(seq, out.last + 1);  // no sample lost
    } else {
      out.first = seq;
    }
    out.last = seq;
    ++out.n;
    if ((d["f"].as<unsigned>() & safecracker::kFlagNotStored) != 0) {
      ++out.notStored;
    }
  }
  r.w().capture.lines.clear();
  return out;
}

// In a state that waits for a command every sample is still numbered, sent
// and kept for a resend. It is not stored: nothing uses it there.
TEST(Sampling, EverySampleIsNumberedSentAndResendable) {
  Rig r;
  r.toIdle();
  r.w().runMs(200);  // the samples of the reset have got their angles
  r.w().capture.lines.clear();
  const uint32_t stored = r.w().log.nextSeq();
  r.w().runMs(1000);
  const SampleLines got = sampleLines(r);
  EXPECT_EQ(got.n, 80);  // F3: 80 samples per second
  EXPECT_EQ(got.notStored, got.n);
  EXPECT_EQ(r.w().log.nextSeq(), stored);
  safecracker::Sample s{};
  EXPECT_NE(r.w().log.read(static_cast<uint32_t>(got.last), s),
            safecracker::Status::Ok);
  r.w().send("{\"t\":\"resend\",\"from\":" + std::to_string(got.last - 9) +
             "}");
  EXPECT_EQ(r.w().capture.lines.size(), 10u);
}

// Samples are stored where something uses them: from Start to the end of a
// stop, and not while the robot waits in Held or Stopped. The numbers go
// on through both, so the stored numbers jump where samples were left out.
TEST(Sampling, SamplesAreStoredWhereSomethingUsesThem) {
  Rig r;
  r.toProductionIdle();
  r.w().runMs(200);
  r.w().capture.lines.clear();
  ASSERT_TRUE(r.cmd("\"op\":\"start\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(9000);  // in the middle of a reading
  SampleLines got = sampleLines(r);
  EXPECT_GT(got.n, 9 * 80);
  EXPECT_EQ(got.notStored, 0);
  safecracker::Sample s{};
  EXPECT_EQ(r.w().log.read(static_cast<uint32_t>(got.last), s),
            safecracker::Status::Ok);

  ASSERT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 500));
  r.w().runMs(200);  // the samples taken while the dial slowed are stored
  sampleLines(r);
  const uint32_t storedAtHold = r.w().log.nextSeq();
  r.keepAlive(60000);
  got = sampleLines(r);
  EXPECT_EQ(got.n, 60 * 80);
  EXPECT_EQ(got.notStored, got.n);
  EXPECT_EQ(r.w().log.nextSeq(), storedAtHold);
  EXPECT_EQ(r.m().fault(), Fault::None);  // the checks went on meanwhile

  ASSERT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 2000));
  r.w().runMs(1000);
  got = sampleLines(r);
  EXPECT_EQ(got.notStored, 0);
  ASSERT_EQ(r.w().log.read(static_cast<uint32_t>(got.first), s),
            safecracker::Status::Ok);
  // The first stored sample after the hold: the one before it in the ring
  // is from before the hold.
  EXPECT_NE(r.w().log.read(static_cast<uint32_t>(got.first) - 1, s),
            safecracker::Status::Ok);
  EXPECT_GT(static_cast<uint32_t>(got.first), storedAtHold + 60u * 80u - 1u);

  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  r.w().runMs(200);
  sampleLines(r);
  const uint32_t storedAtStop = r.w().log.nextSeq();
  r.w().runMs(5000);
  got = sampleLines(r);
  EXPECT_EQ(got.notStored, got.n);
  EXPECT_EQ(r.w().log.nextSeq(), storedAtStop);
}

// A sample that never gets its angle is put away when the next one comes.
// It follows the same rule.
TEST(Sampling, ASampleWithoutAnAngleIsNotStoredWhileWaitingEither) {
  Rig r;
  r.toIdle();
  r.w().runMs(200);
  const uint32_t stored = r.w().log.nextSeq();
  const uint32_t left = r.w().sampler.notStored();
  r.w().encoderRuns = false;  // the driver is disabled: no fault
  r.w().runMs(1000);
  EXPECT_EQ(r.m().state(), State::Idle);
  EXPECT_EQ(r.w().log.nextSeq(), stored);
  EXPECT_GE(r.w().sampler.notStored() - left, 78u);
}

// Counts the sample lines in the capture and checks that their sequence
// numbers follow on from `next`.
static int countSamplesFrom(Rig& r, int64_t& next) {
  int n = 0;
  JsonDocument d;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok || d["t"] != "d") {
      continue;
    }
    EXPECT_EQ(d["s"].as<int64_t>(), next);
    ++next;
    ++n;
  }
  r.w().capture.lines.clear();
  return n;
}

TEST(Sampling, AResendGoesOutInPortionsTheLinkHasRoomFor) {
  Rig r;
  r.toIdle();
  r.w().runMs(8000);
  r.w().loadCellRuns = false;  // no live samples between the portions
  JsonDocument newest;
  ASSERT_TRUE(r.last("d", nullptr, newest));
  const int64_t last = newest["s"].as<int64_t>();
  ASSERT_GE(last, 600);
  r.w().capture.lines.clear();
  // The queue as it is on the robot: empty, one byte less than its storage.
  const size_t queue = safecracker::kOutboundQueueBytes - 1;
  r.w().capture.roomBytes = queue;
  int64_t next = last - 599;
  r.w().send("{\"t\":\"resend\",\"from\":" + std::to_string(next) + "}");
  // The first portion follows the request and leaves the reserve free.
  int sent = countSamplesFrom(r, next);
  EXPECT_GT(sent, 10);
  EXPECT_LT(sent, 600);
  EXPECT_GE(r.w().capture.roomBytes, safecracker::kAnswerReserveBytes);
  // A full link gets nothing more.
  r.w().runMs(1);
  EXPECT_EQ(countSamplesFrom(r, next), 0);
  // The sending task empties the queue once a millisecond. Every sample
  // arrives once and in order.
  int passes = 0;
  for (; sent < 600 && passes < 100; ++passes) {
    r.w().capture.roomBytes = queue;
    r.w().runMs(1);
    sent += countSamplesFrom(r, next);
    EXPECT_GE(r.w().capture.roomBytes, safecracker::kAnswerReserveBytes);
  }
  EXPECT_EQ(sent, 600);
  EXPECT_GT(passes, 2);
  EXPECT_EQ(next, last + 1);
}

TEST(Sampling, AHelloEndsAResendInCourse) {
  Rig r;
  r.toIdle();
  r.w().runMs(4000);
  r.w().loadCellRuns = false;
  r.w().capture.roomBytes = safecracker::kOutboundQueueBytes - 1;
  r.w().send("{\"t\":\"resend\",\"from\":0}");
  r.w().capture.roomBytes = SIZE_MAX;
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  r.w().capture.lines.clear();
  r.w().runMs(5);
  int64_t next = 0;
  EXPECT_EQ(countSamplesFrom(r, next), 0);
}

TEST(Sampling, SamplesAfterAReversalAreMarkedNotForFitting) {
  Rig r;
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
    if (isnan(first)) first = (d["am"].as<double>() / 1000.0);
    if ((d["f"].as<int>() & safecracker::kFlagNotForFit) != 0)
      lastMarked = (d["am"].as<double>() / 1000.0);
  }
  // Marked until the encoder has moved 1 degree, and not much longer.
  EXPECT_NEAR(first - lastMarked, 1.0, 0.2);
}

TEST(Production, OnePositionGivesBothContactPoints) {
  Rig r;
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("position", 120000));  // no host needed (F8)
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_NEAR(d["left"].as<double>(), 10.0, 0.125);
  EXPECT_NEAR(d["right"].as<double>(), 20.0, 0.125);
  // Every single reading, not only the median, is within the requirement.
  // Each contact point has a locating reading from the middle of the
  // region, then 3 readings that start 6 degrees before it: the reversal
  // zone of 1 degree and a free-running line of 5 (setting rd_bo_mdeg).
  std::map<uint32_t, double> angle;  // dial angle by sample number
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) == DeserializationError::Ok && d["t"] == "d") {
      angle[d["s"].as<uint32_t>()] = (d["am"].as<double>() / 1000.0);
    }
  }
  int readings = 0, locating = 0;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok ||
        d["code"] != "reading")
      continue;
    const bool left = d["side"] == "left";
    EXPECT_EQ(d["fit"], "ok");
    EXPECT_NEAR(d["cp"].as<double>(), left ? 10.0 : 20.0, 0.125) << line;
    EXPECT_EQ(d["bo"], 5) << line;
    ASSERT_EQ(angle.count(d["s0"].as<uint32_t>()), 1u) << line;
    // The dial is at 0 at angle 0, with 3.6 degrees a number. The Reset
    // before the region was whole turns.
    const double from = fmod(angle[d["s0"].as<uint32_t>()] / 3.6, 100.0);
    if (d["loc"] | false) {
      EXPECT_NEAR(from, 15.0, 0.05) << line;
      ++locating;
    } else {
      EXPECT_NEAR(from, left ? 10.0 + 6.0 / 3.6 : 20.0 - 6.0 / 3.6, 0.15)
          << line;
    }
    ++readings;
  }
  EXPECT_EQ(locating, 2);
  EXPECT_EQ(readings, 8);  // 2 contact points: 1 locating reading, 3 kept
  // Each reading's dial went on half a degree past the stop rise, which is
  // 11 samples at 1 number/s, and its fit line holds what the false-contact
  // checks measured. No reading was rejected.
  int fits = 0;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok ||
        d["code"] != "fit")
      continue;
    const uint32_t trig = d["trig"].as<uint32_t>();
    ASSERT_EQ(angle.count(trig), 1u) << line;
    EXPECT_NEAR(fabs(angle[d["s"].as<uint32_t>()] - angle[trig]), 0.5, 0.1)
        << line;
    EXPECT_NEAR(fabs(d["mr"].as<double>()), 0.55 * 17000, 0.55 * 17000 * 0.1)
        << line;
    EXPECT_NEAR(d["xm"].as<double>() / 1000.0, angle[trig], 4.0) << line;
    EXPECT_LE(d["lc"].as<double>(), 2.0) << line;
    EXPECT_GT(d["nz"].as<int>(), 0) << line;
    ++fits;
  }
  EXPECT_EQ(fits, 8);
  EXPECT_EQ(r.w().flash.depth, 0);
  EXPECT_GT(r.w().flash.locks, 10);  // the flash mutex was held for every move
  // The run goes on to the wheel count. End run: Stop, then Reset.
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  EXPECT_FALSE(r.w().stepper.enabled());
  EXPECT_TRUE(r.cmd("\"op\":\"reset\""));
  EXPECT_TRUE(r.w().runUntil(State::Idle, 2000));
}

// A reading that finds no contact point is not repeated: the robot holds and
// asks at once, as a CNC controller reports a probing move that met nothing.
TEST(Production, AReadingWithoutAContactPointHoldsAtOnce) {
  sim::LockParams p;
  p.leftContactDeg = 180.0;   // dial numbers 50 and 60: outside the contact
  p.rightContactDeg = 216.0;  // region of the run settings, 8 to 22
  Rig r(p);
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Held, 60000));
  EXPECT_TRUE(r.w().stepper.enabled());
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "reading_rejected", d));
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["name"], "Held");
  EXPECT_EQ(d["why"], "reading_rejected");  // the cause of the robot's hold
  int readings = 0;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) != DeserializationError::Ok ||
        d["code"] != "reading")
      continue;
    EXPECT_EQ(d["fit"], "no_contact") << line;
    ++readings;
  }
  EXPECT_EQ(readings, 1);
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  EXPECT_TRUE(r.w().runUntil(State::Stopped, 2000));
}

TEST(Production, StartNeedsTheDialPosition) {
  Rig r;
  r.toIdle();
  r.runSettings();
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "dial_position_not_set");
}

TEST(Production, HoldKeepsTheDriverEnabledAndUnholdResumes) {
  Rig r;
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  // The run parks the wheels first (about 6.5 s), then takes the readings.
  r.w().runMs(9000);  // in the middle of a reading
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 500));
  EXPECT_TRUE(r.w().stepper.enabled());  // stop category 2
  EXPECT_FALSE(r.w().stepper.isRunning());
  EXPECT_EQ(r.w().flash.depth, 0);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["name"], "Held");
  EXPECT_EQ(d["why"], "command");  // the host asked for this hold
  r.w().runMs(5000);
  EXPECT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 2000));
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_TRUE(d["why"].isNull()) << "only Holding and Held carry a cause";
  ASSERT_TRUE(r.runUntilEvent("position", 120000));
  ASSERT_TRUE(r.last("evt", "position", d));
  EXPECT_NEAR(d["right"].as<double>(), 20.0, 0.125);
}

TEST(Production, DialMovedWhileHeldIsAFaultOnUnhold) {
  Rig r;
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 500));
  // Held: the following error check is live, so a moved dial is caught there.
  r.w().dialOffsetDeg += 5.0;
  r.w().runMs(10);
  expectAborted(r, Fault::FollowingError);
}

TEST(Production, StopDuringARunDisablesTheDriver) {
  Rig r;
  r.toProductionIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"start\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(9000);  // past the Reset, in the middle of a reading
  EXPECT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 500));
  EXPECT_FALSE(r.w().stepper.enabled());  // stop category 1
  EXPECT_FALSE(r.w().stepper.latched());
  EXPECT_EQ(r.w().flash.depth, 0);
}

// The checks on a new board read the driver's registers through the host
// (docs/firmware/motor-driver.md, "On-target checks").
TEST(DriverRegister, IsReadInEveryStateAndAnsweredWithAnEvent) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"driver_reg\",\"reg\":6"));
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "driver_reg", doc));
  EXPECT_EQ(doc["reg"], 6);
  EXPECT_EQ(doc["v"].as<uint32_t>() >> 24, 0x21u);  // IOIN: the chip's version
  // While the dial turns: DRV_STATUS without the standstill bit.
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  r.w().runMs(200);
  ASSERT_TRUE(r.w().stepper.isRunning());
  ASSERT_TRUE(r.cmd("\"op\":\"driver_reg\",\"reg\":111"));
  ASSERT_TRUE(r.last("evt", "driver_reg", doc));
  EXPECT_EQ(doc["reg"], 111);
  EXPECT_EQ(doc["v"].as<uint32_t>() >> 31, 0u);
  EXPECT_EQ(r.count("evt", "driver_reg"), 2);
}

TEST(DriverRegister, AWriteOnlyRegisterAndASilentDriverAreRefused) {
  Rig r;
  r.toIdle();
  EXPECT_TRUE(r.cmd("\"op\":\"driver_reg\",\"reg\":1"));    // GSTAT, in Idle
  EXPECT_FALSE(r.cmd("\"op\":\"driver_reg\",\"reg\":16"));  // IHOLD_IRUN
  EXPECT_EQ(r.lastWhy, "not_readable");
  // The Stop button opens the driver's supply: the driver does not answer.
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  EXPECT_EQ(r.m().state(), safecracker::State::Aborted);
  EXPECT_FALSE(r.cmd("\"op\":\"driver_reg\",\"reg\":6"));
  EXPECT_EQ(r.lastWhy, "no_answer");
  EXPECT_EQ(r.count("evt", "driver_reg"), 1);
}

// Runs until the move under way has ended.
bool moveEnds(Rig& r) {
  for (int i = 0; i < 20000 && r.w().stepper.isRunning(); ++i) {
    r.w().runMs(1);
  }
  r.w().runMs(50);  // the `done` line
  return !r.w().stepper.isRunning();
}

// The check of the driver's DIAG wire on a new board
// (docs/firmware/motor-driver.md, on-target check 10).
TEST(DiagWire, TheTestMakesTheWireGoHighWhileTheDialTurns) {
  Rig r;
  r.toManualExecute();
  JsonDocument doc;
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_FALSE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["high"].as<bool>());
  EXPECT_FALSE(doc["seen"].as<bool>());
  // Without the test a move leaves the wire low.
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  r.w().runMs(200);
  ASSERT_TRUE(r.w().stepper.isRunning());
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_FALSE(doc["high"].as<bool>());
  // The switch waits for the move to end.
  EXPECT_FALSE(r.cmd("\"op\":\"diag_test\",\"on\":true"));
  EXPECT_EQ(r.lastWhy, "busy");
  ASSERT_TRUE(moveEnds(r));

  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true")) << r.lastWhy;
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["high"].as<bool>());  // the motor stands still
  EXPECT_FALSE(doc["seen"].as<bool>());
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":0,\"dir\":-1,\"turns\":0"));
  r.w().runMs(200);
  ASSERT_TRUE(r.w().stepper.isRunning());
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["high"].as<bool>());
  EXPECT_TRUE(doc["seen"].as<bool>());
  // After the move the wire is low again, and the robot remembers that it
  // was high: the host need not ask at the right moment.
  ASSERT_TRUE(moveEnds(r));
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["high"].as<bool>());
  EXPECT_TRUE(doc["seen"].as<bool>());

  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":false"));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_FALSE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["seen"].as<bool>());
}

// The robot watches the wire on every pass while the test is on, so a high
// level that came and went between two asks is still reported.
TEST(DiagWire, AHighLevelBetweenTwoAsksIsSeen) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true")) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  ASSERT_TRUE(moveEnds(r));
  JsonDocument doc;
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["high"].as<bool>());
  EXPECT_TRUE(doc["seen"].as<bool>());
}

// The answer agrees with itself: a level that rose since the robot's last
// pass is reported as high now and as seen.
TEST(DiagWire, ALevelThatHasJustRisenIsHighAndSeen) {
  Rig r;
  r.w().stepper.diagWired = false;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true")) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  r.w().runMs(200);
  ASSERT_TRUE(r.w().stepper.isRunning());
  r.w().stepper.diagWired = true;
  JsonDocument doc;
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["high"].as<bool>());
  EXPECT_TRUE(doc["seen"].as<bool>());
}

// A board whose pin A2 is not on the driver's DIAG output: the answer the
// check exists to give.
TEST(DiagWire, AWireThatIsNotConnectedNeverGoesHigh) {
  Rig r;
  r.w().stepper.diagWired = false;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true"));
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  ASSERT_TRUE(moveEnds(r));
  JsonDocument doc;
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_TRUE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["seen"].as<bool>());
}

// The configuration written before every enable switches the test off, so
// it never reaches a run.
TEST(DiagWire, TheNextStartSwitchesTheTestOff) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":true"));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":50,\"dir\":1,\"turns\":0"));
  r.w().runMs(200);
  ASSERT_TRUE(r.w().stepper.isRunning());
  EXPECT_FALSE(r.w().stepper.diagHigh());
  JsonDocument doc;
  ASSERT_TRUE(r.cmd("\"op\":\"diag\""));
  ASSERT_TRUE(r.last("evt", "diag", doc));
  EXPECT_FALSE(doc["test"].as<bool>());
  EXPECT_FALSE(doc["high"].as<bool>());
  EXPECT_FALSE(doc["seen"].as<bool>());
}

TEST(DiagWire, TheSwitchIsRefusedOutsideManualExecuteAndWithSpreadCycle) {
  Rig r;
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"diag_test\",\"on\":true"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_TRUE(r.cmd("\"op\":\"diag\""));  // the read is taken in every state
  // StallGuard works in StealthChop only.
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"chopper\",\"v\":1")) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_FALSE(r.cmd("\"op\":\"diag_test\",\"on\":true"));
  EXPECT_EQ(r.lastWhy, "spreadcycle");
  EXPECT_TRUE(r.cmd("\"op\":\"diag_test\",\"on\":false"));
  // The Stop button opens the driver's supply: the driver does not answer.
  Rig s;
  s.toManualExecute();
  s.w().stepper.pressStopButton();
  EXPECT_FALSE(s.cmd("\"op\":\"diag_test\",\"on\":true"));
  EXPECT_EQ(s.lastWhy, "no_answer");
}

}  // namespace
