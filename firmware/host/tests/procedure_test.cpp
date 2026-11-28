// The procedure's sequencer, tested with scripted readings and on the
// simulated wheel pack: no motor and no clock (procedure.h).
#include "safecracker/procedure.h"

#include <ArduinoJson.h>
#include <gtest/gtest.h>
#include <math.h>

#include <string>

#include "lock_model.h"
#include "sim.h"

namespace {

using safecracker::Key;
using safecracker::ProcStep;

constexpr int32_t kFull = 100000;  // a dial with 100 graduations
constexpr int32_t kTare = 123456;
constexpr int32_t kCountsPerMnm = 17000;

// A dial with 100 graduations whose zero is at angle 0: 3.6 degrees a number.
class Dial : public safecracker::DialUnits {
 public:
  int32_t mdegToMnum(int32_t mdeg) const override {
    const int64_t inTurn = ((mdeg % 360000) + 360000) % 360000;
    return static_cast<int32_t>(inTurn * 100 / 360);
  }
};

// A torque limit of 300 mN.m. With a load of 30 mN.m in the first degree of
// a Final turn's watched travel the room is 270 mN.m, and the stop rise of a
// run that sets none is half of it, 135 mN.m.
class Torque : public safecracker::TorqueLevels {
 public:
  int32_t torqueLimitCounts() const override { return limit; }
  int32_t unmToCounts(int64_t unm) const override {
    return static_cast<int32_t>(unm * kCountsPerMnm / 1000);
  }
  int32_t countsToUnm(int64_t counts) const override {
    return static_cast<int32_t>(counts * 1000 / kCountsPerMnm);
  }
  int32_t limit = 300 * kCountsPerMnm;
};

struct ProcRig {
  ProcRig() {
    set(Key::Graduations, 100);
    set(Key::CrMidMnum, 15000);
    set(Key::CrSpanMnum, 10000);
    set(Key::ReadingsPerPoint, 3);
    set(Key::FeedMnps, 750);
    set(Key::LcRefTare, kTare);
    // S&G's largest figure. A run that sets none watches a whole turn.
    set(Key::FinalPastMnum, 26000);
  }
  void set(Key k, int32_t v) {
    EXPECT_EQ(settings.set(k, v), safecracker::Status::Ok);
  }
  void trial(int32_t a, int32_t b, int32_t c) {
    const int32_t n[3] = {a, b, c};
    EXPECT_TRUE(proc.addTrial(n, 3));
  }
  // Carries out the GoToNumber step that is due and returns it.
  ProcStep move() {
    const ProcStep st = proc.step();
    EXPECT_EQ(st.kind, ProcStep::Kind::GoToNumber);
    proc.moveDone();
    return st;
  }
  // Starts a run with no trial combinations and carries out the Reset that
  // phase 2 begins with.
  void startParked() {
    proc.start();
    (void)move();
  }
  // Carries out the GoToNumber step that every reading starts with.
  void toMiddle() { EXPECT_EQ(move().mnum, 15000); }
  // One reading with a contact point at `mdeg`.
  void good(int32_t mdeg) {
    toMiddle();
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Reading);
    proc.readingDone({true, true, "ok", mdeg, ++seq});
  }
  void rejected(bool contact) {
    toMiddle();
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Reading);
    proc.readingDone(
        {contact, false, contact ? "no_breakpoint" : "no_contact", 0, ++seq});
  }
  // The watched part of a Final turn: with `stopMdeg` below 0 the dial meets
  // no hard stop, otherwise the load has risen by the stop rise at that
  // angle. The first degree of travel, at 30 mN.m, gives the baseline.
  void watch(int32_t stopMdeg) {
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Watch);
    const int32_t from = stopMdeg < 0 ? 5000 : stopMdeg + 5000;
    safecracker::Sample s{};
    s.raw = kTare - 30 * kCountsPerMnm;
    s.angleMdeg = from;
    EXPECT_FALSE(proc.watchSample(s));
    s.angleMdeg = from - 1000;
    EXPECT_FALSE(proc.watchSample(s));
    s.raw = kTare - 164 * kCountsPerMnm;  // a rise of 134 mN.m
    s.angleMdeg = from - 2000;
    EXPECT_FALSE(proc.watchSample(s));
    if (stopMdeg >= 0) {
      s.raw = kTare - 165 * kCountsPerMnm;
      s.angleMdeg = stopMdeg;
      EXPECT_TRUE(proc.watchSample(s));
    }
    proc.watchDone(++seq);
  }
  // The six turns of the wheel count with the mean running torque of each
  // turn in mN.m: the wheels are parked at 65, opposite the middle of the
  // region at 15, and the dial turns toward higher numbers with one sample
  // in each hundredth of a turn.
  void countTurns(const int* mnm) {
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Watch);
    safecracker::Sample s{};
    for (int i = 0; i < 100 * safecracker::kCountTurns; ++i) {
      s.seq = ++seq;
      s.angleMdeg = 65 * 3600 + i * 3600 + 1800;
      s.raw = kTare + mnm[i / 100] * kCountsPerMnm;
      EXPECT_FALSE(proc.watchSample(s));
    }
    proc.watchDone(++seq);
  }
  // The wheel count of a three-wheel lock: the park, then the six turns.
  void countThree() {
    const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 150, 150};
    (void)move();
    countTurns(mnm);
  }
  bool sent(const std::string& text) const {
    for (const std::string& line : link.lines) {
      if (line.find(text) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  sim::CaptureLink link;
  safecracker::Reporter out{link};
  safecracker::Settings settings;
  Dial dial;
  Torque torque;
  safecracker::Procedure proc{settings, out, dial, torque};
  uint32_t seq = 0;
};

// ---------------------------------------------------------- contact region

TEST(Procedure, TheContactRegionStartsWithAResetOppositeTheRegion) {
  // Against the opening direction, four full turns, to the number half a
  // turn from the middle of the region (Blaze p. 28). The turn into the
  // region then goes the opening way and moves no wheel.
  ProcRig r;
  r.proc.start();
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 65000);
  EXPECT_EQ(st.dir, 1);
  EXPECT_EQ(st.turns, 4);
  st = r.move();
  EXPECT_EQ(st.mnum, 15000);
  EXPECT_EQ(st.dir, -1);
  EXPECT_EQ(st.turns, 0);
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Reading);
}

TEST(Procedure, EachReadingStartsFromTheMiddleAndTurnsTowardItsSide) {
  ProcRig r;
  r.startParked();
  r.toMiddle();
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Reading);
  EXPECT_EQ(st.side, 0);
  EXPECT_EQ(st.travelMnum, -10000);  // left: toward lower numbers
  r.proc.readingDone({true, true, "ok", 36000, 1});
  // The next reading starts from the middle again, by the shorter way.
  st = r.proc.step();
  EXPECT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.dir, 0);
  r.good(36100);
  r.good(36200);
  r.toMiddle();
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Reading);
  EXPECT_EQ(st.side, 1);
  EXPECT_EQ(st.travelMnum, 10000);
}

TEST(Procedure, APositionReportsTheMedianOfEachSideAndCompletes) {
  ProcRig r;
  r.startParked();
  r.good(36000);  // dial number 10
  r.good(39600);  // 11, an outlier the median leaves out
  r.good(36360);  // 10.1
  r.good(72000);  // 20
  r.good(72360);  // 20.1
  r.good(71640);  // 19.9
  EXPECT_TRUE(r.sent(R"("code":"position")"));
  r.countThree();
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
  EXPECT_TRUE(r.sent(R"("pos":15,"left":10.1,"right":20)"));
  EXPECT_FALSE(r.proc.opened());
}

TEST(Procedure, ARejectedFitIsRepeatedThreeTimesBeforeTheHold) {
  ProcRig r;
  r.startParked();
  for (int i = 0; i < safecracker::kMaxRepeats; ++i) {
    r.rejected(true);
    EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber) << i;
  }
  r.rejected(true);
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  EXPECT_TRUE(r.sent(R"("code":"reading_rejected")"));
}

TEST(Procedure, AReadingWithNoContactPointHoldsAtOnce) {
  ProcRig r;
  r.startParked();
  r.rejected(false);
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
}

TEST(Procedure, AfterAHoldTheSameReadingIsTakenAgain) {
  ProcRig r;
  r.startParked();
  r.good(36000);
  r.rejected(false);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  r.proc.resume();
  r.toMiddle();
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Reading);
  EXPECT_EQ(st.side, 0);
  r.proc.readingDone({true, true, "ok", 36100, 9});
  EXPECT_TRUE(r.sent(R"("side":"left","i":1,"fit":"ok")"));
}

TEST(Procedure, AHoldDuringAReadingGoesBackToTheMiddleFirst) {
  ProcRig r;
  r.startParked();
  r.toMiddle();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Reading);
  r.proc.resume();  // the host held the run during the reading
  const ProcStep st = r.proc.step();
  EXPECT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 15000);
  EXPECT_EQ(st.turns, 0);  // the wheels are still parked: no new Reset
}

TEST(Procedure, AHoldBeforeTheRegionIsReachedParksTheWheelsAgain) {
  ProcRig r;
  r.startParked();
  r.proc.resume();  // held during the turn into the region
  const ProcStep st = r.proc.step();
  EXPECT_EQ(st.mnum, 65000);
  EXPECT_EQ(st.turns, 4);
}

// ------------------------------------------------------ trial combinations

TEST(Procedure, ATrialCombinationIsDialedThenWatchedThroughTheWatchZone) {
  // S&G's example 45-23-78: left four times, right three, left two, then
  // right to the stop. Left raises the numbers (S&G guide p. 13).
  ProcRig r;
  r.trial(45000, 23000, 78000);
  r.proc.start();
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 45000);
  EXPECT_EQ(st.dir, 1);
  EXPECT_EQ(st.turns, 4);
  st = r.move();
  EXPECT_EQ(st.mnum, 23000);
  EXPECT_EQ(st.dir, -1);
  EXPECT_EQ(st.turns, 2);
  st = r.move();
  EXPECT_EQ(st.mnum, 78000);
  EXPECT_EQ(st.dir, 1);
  EXPECT_EQ(st.turns, 1);
  // The contact region of the run settings is 5 to 25. The fast part ends 1
  // number before it, at 26.
  st = r.move();
  EXPECT_EQ(st.mnum, 26000);
  EXPECT_EQ(st.dir, -1);
  EXPECT_EQ(st.turns, 0);
  // Watched at the measurement feed rate: that 1 number, the 20 of the
  // region and 25 past it. The zone is 26 past, to 79; the watch ends at
  // 80, 2 numbers before the last number.
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -46000);
  EXPECT_EQ(st.speedMnps, 750);
}

TEST(Procedure, AFinalTurnWithoutAHardStopGoesOnToTheNextCombination) {
  ProcRig r;
  r.trial(45000, 23000, 78000);
  r.trial(10000, 20000, 30000);
  r.proc.start();
  for (int i = 0; i < 4; ++i) (void)r.move();
  r.watch(-1);
  EXPECT_TRUE(
      r.sent(R"("code":"trial","s":1,"ph":1,"n":[45,23,78],"opened":false})"));
  EXPECT_EQ(r.move().mnum, 10000);  // the Reset of the second combination
  for (int i = 0; i < 3; ++i) (void)r.move();
  r.watch(-1);
  // The list is finished: phase 2 starts with its Reset.
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 65000);
  EXPECT_EQ(st.turns, 4);
  EXPECT_FALSE(r.proc.opened());
}

TEST(Procedure, AHardStopOnAFinalTurnMeansOpenedAndEndsTheRun) {
  ProcRig r;
  r.trial(45000, 23000, 78000);
  r.trial(10000, 20000, 30000);
  r.proc.start();
  for (int i = 0; i < 4; ++i) (void)r.move();
  r.watch(331200);  // dial number 92
  EXPECT_TRUE(r.proc.opened());
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
  EXPECT_TRUE(r.sent(R"("n":[45,23,78],"opened":true,"stop":92})"));
}

TEST(Procedure, ALastNumberInsideTheContactRegionIsWatchedFromThere) {
  ProcRig r;
  r.trial(45000, 23000, 10000);
  r.proc.start();
  for (int i = 0; i < 3; ++i) (void)r.move();
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);  // no fast part
  EXPECT_EQ(st.travelMnum, -31000);           // from 10 down to 79
  r.watch(-1);
  EXPECT_TRUE(r.sent(R"("n":[45,23,10],"opened":false})"));
}

TEST(Procedure, ALastNumberPastTheContactRegionGoesRoundToTheRegion) {
  // 90 lies in the watch zone, 26 down to 79, past the contact region. The
  // lock cannot open before the dial reaches the region: the dial goes
  // round to 26 at the rapid speed, and the zone is watched down to 92, 2
  // numbers before the last wheel would be picked up.
  ProcRig r;
  r.trial(45000, 23000, 90000);
  r.proc.start();
  for (int i = 0; i < 3; ++i) (void)r.move();
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 26000);
  EXPECT_EQ(st.dir, -1);
  EXPECT_EQ(st.turns, 0);
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -34000);
  r.watch(342000);
  EXPECT_TRUE(r.sent(R"("n":[45,23,90],"opened":true,"stop":95})"));
}

TEST(Procedure, AKnownOpeningStopPositionShortensTheWatchZone) {
  // The lock profile holds a stop at 98: the zone ends 1 number past it.
  ProcRig r;
  r.set(Key::OpenStopMnum, 98000);
  r.set(Key::FinalMnps, 500);
  r.trial(45000, 23000, 78000);
  r.proc.start();
  for (int i = 0; i < 4; ++i) (void)r.move();
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -29000);  // 26 down to 97
  EXPECT_EQ(st.speedMnps, 500);      // the profile's watch speed
}

TEST(Procedure, WithNoWatchZoneSettingTheTurnIsWatchedRoundToTheLastNumber) {
  // No opening stop position and no fin_past_mnum: the stop can be anywhere
  // in the turn. The watch goes from 26 round to 80, 2 numbers before the
  // last number, 78.
  ProcRig r;
  r.settings.unset(Key::FinalPastMnum);
  r.trial(45000, 23000, 78000);
  r.proc.start();
  for (int i = 0; i < 3; ++i) (void)r.move();
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 26000);
  EXPECT_EQ(st.dir, -1);
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -46000);
  r.watch(-1);
  EXPECT_TRUE(r.sent(R"("n":[45,23,78],"opened":false})"));
}

TEST(Procedure, AFinalTurnIsAlwaysShorterThanOneTurn) {
  // A zone setting of five turns: the watch still ends at 80.
  ProcRig r;
  r.set(Key::FinalPastMnum, 500000);
  r.trial(45000, 23000, 78000);
  r.proc.start();
  for (int i = 0; i < 3; ++i) (void)r.move();
  (void)r.move();
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -46000);
}

TEST(Procedure, ASetStopRiseEndsTheFinalTurn) {
  // fin_stop_unm 20 mN.m: a load 20 mN.m from the baseline of 30 ends it.
  ProcRig r;
  r.set(Key::FinalStopUnm, 20000);
  r.trial(45000, 23000, 78000);
  r.proc.start();
  for (int i = 0; i < 4; ++i) (void)r.move();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Watch);
  safecracker::Sample s{};
  s.raw = kTare - 30 * kCountsPerMnm;
  s.angleMdeg = 90000;
  EXPECT_FALSE(r.proc.watchSample(s));
  s.angleMdeg = 89000;
  EXPECT_FALSE(r.proc.watchSample(s));
  s.raw = kTare - 49 * kCountsPerMnm;
  s.angleMdeg = 36000;
  EXPECT_FALSE(r.proc.watchSample(s));
  s.raw = kTare - 50 * kCountsPerMnm;
  EXPECT_TRUE(r.proc.watchSample(s));
  r.proc.watchDone(++r.seq);
  EXPECT_TRUE(r.sent(R"("n":[45,23,78],"opened":true,"stop":10})"));
}

TEST(Procedure, ALockThatOpensTowardHigherNumbersMirrorsTheSequence) {
  ProcRig r;
  r.set(Key::OpenUp, 1);
  r.trial(45000, 23000, 78000);
  r.proc.start();
  EXPECT_EQ(r.move().dir, -1);
  EXPECT_EQ(r.move().dir, 1);
  EXPECT_EQ(r.move().dir, -1);
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 4000);  // 1 number before the region's low side
  EXPECT_EQ(st.dir, 1);
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, 47000);
}

TEST(Procedure, AHoldDuringATrialDialsTheCombinationAgain) {
  ProcRig r;
  r.trial(45000, 23000, 78000);
  r.proc.start();
  (void)r.move();
  (void)r.move();
  r.proc.resume();
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 45000);
  EXPECT_EQ(st.turns, 4);
}

TEST(Procedure, StartIsRefusedForATrialThatDoesNotFitTheLock) {
  ProcRig r;
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
  const int32_t two[2] = {45000, 23000};
  EXPECT_TRUE(r.proc.addTrial(two, 2));
  EXPECT_STREQ(r.proc.startRefusal(), "trial_wheels");
  r.set(Key::Wheels, 2);
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
  r.proc.clearTrials();
  r.set(Key::Wheels, 3);
  r.trial(45000, 100000, 78000);  // the dial ends at 99.999
  EXPECT_STREQ(r.proc.startRefusal(), "trial_out_of_range");
}

TEST(Procedure, StartIsRefusedForAWatchSpeedAboveTheMaximumDialSpeed) {
  // 4 rev/s on a dial with 100 graduations is 400 numbers/s.
  ProcRig r;
  r.set(Key::FinalMnps, 400000);
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
  r.set(Key::FinalMnps, 400001);
  EXPECT_STREQ(r.proc.startRefusal(), "over_limit:fin_mnps");
}

TEST(Procedure, TheListHoldsSixteenTrialCombinations) {
  ProcRig r;
  for (int i = 0; i < safecracker::kMaxTrials; ++i) {
    r.trial(1000 * i, 2000, 3000);
  }
  const int32_t n[3] = {1000, 2000, 3000};
  EXPECT_FALSE(r.proc.addTrial(n, 3));
  r.proc.clearTrials();
  EXPECT_EQ(r.proc.trialCount(), 0);
  EXPECT_TRUE(r.proc.addTrial(n, 3));
}

// ------------------------------------------------------------- wheel count

// A run with no trial combinations, carried through the contact region.
void throughTheRegion(ProcRig& r) {
  r.startParked();
  for (int i = 0; i < 3; ++i) {
    r.good(36000);
  }
  for (int i = 0; i < 3; ++i) {
    r.good(72000);
  }
}

TEST(Procedure, TheWheelCountParksSixTurnsTheOpeningWayThenTurnsBack) {
  // S&G: "Turn the dial right (clockwise) at least six times, stopping at 60
  // on the last turn", then left (guide p. 11). Right is toward lower
  // numbers, the opening direction. The parked number is the one opposite
  // the contact region.
  ProcRig r;
  throughTheRegion(r);
  ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 65000);
  EXPECT_EQ(st.dir, -1);
  EXPECT_EQ(st.turns, 6);
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  // Six turns and a quarter toward higher numbers, at 0.4 rev/s: 40
  // numbers a second on a dial with 100 graduations.
  EXPECT_EQ(st.travelMnum, 625000);
  EXPECT_EQ(st.speedMnps, 40000);
}

TEST(Procedure, TheWheelCountTurnsTheOtherWayOnALockThatOpensUpward) {
  ProcRig r;
  r.set(Key::OpenUp, 1);
  throughTheRegion(r);
  ProcStep st = r.move();
  EXPECT_EQ(st.dir, 1);
  EXPECT_EQ(st.turns, 6);
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -625000);
}

TEST(Procedure, ThreeRisesAreReportedAsThreeWheels) {
  ProcRig r;
  throughTheRegion(r);
  r.countThree();
  EXPECT_EQ(r.proc.wheels(), 3);
  EXPECT_TRUE(r.sent(R"("code":"wheel_count")"));
  EXPECT_TRUE(r.sent(R"("n":3,"meas":3,"at":65,)"));
  EXPECT_TRUE(r.sent(R"("unm":[30000,70000,110000,150000,150000,150000])"));
  // Each pickup came as the dial passed the parked number.
  EXPECT_TRUE(r.sent(R"("pick":[65,65,65])"));
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Procedure, TheRunGoesOnWithTheMeasuredCount) {
  // The lock profile says 3 wheels and the turns show 4.
  ProcRig r;
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
  r.countTurns(mnm);
  EXPECT_EQ(r.proc.wheels(), 4);
  EXPECT_TRUE(r.sent(R"("n":4,"meas":4,)"));
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Procedure, AnUnclearCountFallsBackOnTheLockProfile) {
  // "If the steps are unclear, the profile's default count is used and the
  // result is flagged" (design, user requirement U6). No rise at all here.
  ProcRig r;
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 30, 30, 30, 30, 30};
  r.countTurns(mnm);
  EXPECT_EQ(r.proc.wheels(), 3);
  EXPECT_TRUE(r.sent(R"("n":3,"meas":null,"at":65,)"));
  EXPECT_TRUE(r.sent(R"("pick":[])"));
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Procedure, WithCountWheelsOffTheProfileCountIsUsedAndADifferenceHolds) {
  // "A measured value disagrees with your override: hold, and ask on the
  // dashboard" (design, U6).
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
  r.countTurns(mnm);
  EXPECT_EQ(r.proc.wheels(), 3);
  EXPECT_TRUE(r.sent(R"("n":3,"meas":4,)"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldWheelCount);
  // Resume goes on with the profile's count.
  r.proc.resume();
  EXPECT_EQ(r.proc.wheels(), 3);
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Procedure, WithCountWheelsOffAnEqualCountDoesNotHold) {
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  r.countThree();
  EXPECT_TRUE(r.sent(R"("n":3,"meas":3,)"));
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Procedure, TheSmallestRiseIsARunSetting) {
  // Rises of 1 mN.m: none counts at the setting's 2 mN.m, all do at 1.
  const int mnm[safecracker::kCountTurns] = {30, 31, 32, 33, 33, 33};
  ProcRig r;
  throughTheRegion(r);
  (void)r.move();
  r.countTurns(mnm);
  EXPECT_TRUE(r.sent(R"("n":3,"meas":null,)"));
  ProcRig fine;
  fine.set(Key::CountRiseUnm, 1000);
  throughTheRegion(fine);
  (void)fine.move();
  fine.countTurns(mnm);
  EXPECT_TRUE(fine.sent(R"("n":3,"meas":3,)"));
}

TEST(Procedure, AfterAHoldInTheSixTurnsTheWheelsAreParkedAgain) {
  ProcRig r;
  throughTheRegion(r);
  (void)r.move();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Watch);
  safecracker::Sample s{};
  s.angleMdeg = 65 * 3600 + 5000;
  s.raw = kTare + 30 * kCountsPerMnm;
  EXPECT_FALSE(r.proc.watchSample(s));
  r.proc.resume();  // the state machine held the run in the first turn
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 65000);
  EXPECT_EQ(st.turns, 6);
  r.seq = 0;
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 150, 150};
  r.countTurns(mnm);
  EXPECT_TRUE(r.sent(R"("n":3,"meas":3,)"));
}

// ------------------------------------------- on the simulated wheel pack

// Carries out the procedure's steps on the simulated wheel pack, as the
// state machine does on the robot: a Go to number as one turn, a reading
// from the model's contact point, and a Final turn in steps of 0.09 degree
// with the model's torque as the load cell sample.
struct Bench {
  explicit Bench(const sim::LockModelParams& p = sim::LockModelParams())
      : lock(p) {
    rig.set(Key::CrMidMnum, 9000);  // the model's region is 5.5 to 12.5
    rig.set(Key::CrSpanMnum, 6000);
    rig.set(Key::ReadingsPerPoint, 1);
  }
  int32_t dialMnum() const {
    return static_cast<int32_t>(((at % kFull) + kFull) % kFull);
  }
  double turn(int64_t deltaMnum) {
    at += deltaMnum;
    return lock.turnTo(static_cast<double>(at) * 360.0 / kFull);
  }
  // Machine::deltaToNumber, in thousandths of a number.
  void goTo(const ProcStep& st) {
    int64_t d = ((st.mnum - dialMnum()) % kFull + kFull) % kFull;
    if (st.dir < 0) {
      d -= (d != 0 ? kFull : 0) + static_cast<int64_t>(st.turns) * kFull;
    } else {
      d -= (st.dir == 0 && d > kFull / 2) ? kFull : 0;
      d += static_cast<int64_t>(st.turns) * kFull;
    }
    goPeakMnm = fmax(goPeakMnm, fabs(turn(d)));
    rig.proc.moveDone();
  }
  // The dial stops 1 number past the contact point, as a reading does.
  void reading(const ProcStep& st) {
    const double cp =
        st.side == 0 ? lock.lowContactNum() : lock.highContactNum();
    const double to = cp + (st.side == 0 ? -1.0 : 1.0);
    (void)turn(static_cast<int64_t>(lround(to * 1000)) - dialMnum());
    for (int k = 0; k < 3; ++k) {
      wheelAfterReading[k] = lock.wheelNum(k + 1);
    }
    rig.proc.readingDone(
        {true, true, "ok", static_cast<int32_t>(lround(cp * 3600)), ++seq});
  }
  void watch(const ProcStep& st) {
    const int64_t travel = st.travelMnum < 0 ? -st.travelMnum : st.travelMnum;
    // Longer than a turn: the six turns of the wheel count, not a Final turn.
    double& peak = travel > kFull ? countPeakMnm : watchPeakMnm;
    for (int64_t moved = 0; moved < travel; moved += 25) {
      const double mnm = turn(st.travelMnum < 0 ? -25 : 25);
      peak = fmax(peak, fabs(mnm));
      safecracker::Sample s{};
      s.seq = ++seq;
      s.raw = kTare + static_cast<int32_t>(lround(mnm * kCountsPerMnm));
      s.angleMdeg = static_cast<int32_t>(at * 360 / 100);
      if (rig.proc.watchSample(s)) {
        break;
      }
    }
    rig.proc.watchDone(seq);
  }
  // Runs the procedure to its end. False: it held, or did not end.
  bool run() {
    for (int i = 0; i < 2000; ++i) {
      const ProcStep st = rig.proc.step();
      switch (st.kind) {
        case ProcStep::Kind::GoToNumber:
          goTo(st);
          break;
        case ProcStep::Kind::Reading:
          reading(st);
          break;
        case ProcStep::Kind::Watch:
          watch(st);
          break;
        case ProcStep::Kind::Hold:
          return false;
        case ProcStep::Kind::Complete:
          return true;
      }
    }
    return false;
  }
  int trials() const {
    int n = 0;
    for (const std::string& line : rig.link.lines) {
      n += line.find(R"("code":"trial")") != std::string::npos ? 1 : 0;
    }
    return n;
  }

  sim::LockModel lock;
  ProcRig rig;
  int64_t at = 0;  // the dial's travel so far, in thousandths of a number
  uint32_t seq = 0;
  double watchPeakMnm = 0;  // highest load in a Final turn
  double countPeakMnm = 0;  // and in the turns of the wheel count
  double goPeakMnm = 0;
  double wheelAfterReading[3] = {};  // where the last reading left the wheels
};

TEST(WheelPack, AWrongTrialCombinationPassesAndTheRightOneOpens) {
  // The model's lock: 35-80-53. The watched travel begins at the drive cam's
  // running torque of 30 mN.m, so the stop rise is half of 270 mN.m and the
  // turn ends at 165 mN.m.
  Bench b;
  b.rig.trial(10000, 20000, 30000);
  b.rig.trial(35000, 80000, 53000);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_TRUE(b.lock.gatesAligned());
  EXPECT_EQ(b.trials(), 2);
  EXPECT_TRUE(b.rig.sent(R"("n":[10,20,30],"opened":false})"));
  EXPECT_TRUE(b.rig.sent(R"("n":[35,80,53],"opened":true,"stop":)"));
  // The bolt's travel is 20 degrees past the contact point at 7.67: the
  // hard stop is at 2.1. The turn ended there, below the torque limit.
  EXPECT_NEAR(b.lock.dialNum(), 2.1, 0.5);
  EXPECT_GE(b.watchPeakMnm, 165.0);
  EXPECT_LT(b.watchPeakMnm, 175.0);
  // The Resets before it carried all three wheels at 150 mN.m.
  EXPECT_NEAR(b.goPeakMnm, 150.0, 5.0);
}

TEST(WheelPack, TrialCombinationsThatAllFailLeadIntoTheContactRegion) {
  Bench b;
  b.rig.trial(10000, 20000, 30000);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_FALSE(b.rig.proc.opened());
  // The wrong combination climbed out of the cam gate far below the stop
  // rise.
  EXPECT_LT(b.watchPeakMnm, 40.0);
  EXPECT_TRUE(b.rig.sent(R"("code":"position","s":)"));
  EXPECT_TRUE(b.rig.sent(R"("left":5.5,"right":12.5)"));
  // The readings moved no wheel: all three still sat opposite the region.
  for (int k = 0; k < 3; ++k) {
    EXPECT_NEAR(b.wheelAfterReading[k], 59.0, 1e-6) << "wheel " << k + 1;
  }
}

TEST(WheelPack, TheLastNumberIsFoundWithTheOtherTwoKnown) {
  // Phase 8: 35-80-x with x at every 2.5. 52.5 is within the model's
  // dialing tolerance of the gate at 53, and is the 22nd number tried.
  Bench b;
  b.rig.proc.start();
  b.rig.proc.know(1, 35000);
  b.rig.proc.know(2, 80000);
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_EQ(b.trials(), 22);
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[35,80,0],"opened":false})"));
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[35,80,52.5],"opened":true)"));
  EXPECT_LT(b.watchPeakMnm, 300.0);
}

TEST(WheelPack, TheLastNumberCanBelongToAnyWheel) {
  Bench b;
  b.rig.proc.start();
  b.rig.proc.know(1, 35000);
  b.rig.proc.know(3, 53000);
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_TRUE(b.rig.sent(R"("n":[35,80,53],"opened":true)"));
}

TEST(WheelPack, AllFortyLastNumbersAreTriedWhenNoneOpens) {
  Bench b;
  b.rig.proc.start();
  b.rig.proc.know(1, 36000);
  b.rig.proc.know(2, 20000);  // not this lock's second number
  ASSERT_TRUE(b.run());
  EXPECT_FALSE(b.rig.proc.opened());
  EXPECT_EQ(b.trials(), safecracker::kLastNumberTrials);
  EXPECT_TRUE(b.rig.sent(R"("n":[36,20,97.5],"opened":false})"));
}

TEST(WheelPack, AFourWheelLockOpensWithTheFourWheelSequence) {
  // S&G's four-wheel instructions: right five times, left four, right
  // three, left two, then right to the stop.
  sim::LockModelParams p;
  p.wheelCount = 4;
  p.wheels[0] = {20.0, 5.0, 40.0, 0.0};
  p.wheels[1] = {60.0, 5.5, 40.0, 0.0};
  p.wheels[2] = {85.0, 6.0, 40.0, 0.0};
  p.wheels[3] = {35.0, 6.5, 40.0, 0.0};
  Bench b(p);
  b.rig.set(Key::Wheels, 4);
  const int32_t n[4] = {20000, 60000, 85000, 35000};
  ASSERT_TRUE(b.rig.proc.addTrial(n, 4));
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_LT(b.watchPeakMnm, 300.0);
}

TEST(WheelPack, ALockThatOpensTowardHigherNumbersOpensToo) {
  sim::LockModelParams p;
  p.openDir = 1;
  Bench b(p);
  b.rig.set(Key::OpenUp, 1);
  b.rig.trial(35000, 80000, 53000);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  // 20 degrees past the high contact point at 8.17.
  EXPECT_NEAR(b.lock.dialNum(), 13.7, 0.5);
}

TEST(WheelPack, TheSixTurnsCountTheModelsThreeWheels) {
  // The model: cam drag 30 mN.m and 40 mN.m for each carried wheel. The
  // wheels are parked at 59, opposite the middle of the region at 9, and
  // each is picked up as the dial passes 59 again.
  Bench b;
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_EQ(b.rig.proc.wheels(), 3);
  EXPECT_TRUE(b.rig.sent(R"("n":3,"meas":3,"at":59,)"));
  EXPECT_TRUE(b.rig.sent(R"("pick":[59,59,59])"));
  // The mean of a turn includes the nose passing through the cam gate once,
  // the same in every turn: under 0.1 mN.m.
  JsonDocument d;
  for (const std::string& line : b.rig.link.lines) {
    if (line.find("wheel_count") != std::string::npos) {
      ASSERT_EQ(deserializeJson(d, line), DeserializationError::Ok);
    }
  }
  const double mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 150, 150};
  for (int t = 0; t < safecracker::kCountTurns; ++t) {
    EXPECT_NEAR(d["unm"][t].as<double>() / 1000.0, mnm[t], 0.1) << t + 1;
  }
  // All three wheels were carried and none met the torque limit.
  EXPECT_EQ(b.lock.carriedWheels(), 3);
  EXPECT_LT(b.countPeakMnm, 160.0);
}

TEST(WheelPack, AFourWheelLockIsCountedWithAThreeWheelProfile) {
  sim::LockModelParams p;
  p.wheelCount = 4;
  p.wheels[3] = {20.0, 7.0, 40.0, 0.0};
  Bench b(p);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_EQ(b.rig.proc.wheels(), 4);
  EXPECT_TRUE(b.rig.sent(R"("n":4,"meas":4,"at":59,)"));
  EXPECT_TRUE(b.rig.sent(R"("pick":[59,59,59,59])"));
}

TEST(WheelPack, ATwoWheelLockIsCounted) {
  sim::LockModelParams p;
  p.wheelCount = 2;
  Bench b(p);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_EQ(b.rig.proc.wheels(), 2);
  EXPECT_TRUE(b.rig.sent(R"("n":2,"meas":2,"at":59,)"));
}

TEST(WheelPack, FixedFlysShowAsPickupsBeforeTheParkedNumber) {
  // Each fixed fly brings its pickup 10 numbers earlier (the model's
  // flyOffsetNum): turning toward higher numbers from 59, at 49, 39 and 29.
  sim::LockModelParams p;
  p.flyOffsetNum = 10.0;
  Bench b(p);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_EQ(b.rig.proc.wheels(), 3);
  EXPECT_TRUE(b.rig.sent(R"("n":3,"meas":3,"at":59,)"));
  EXPECT_TRUE(b.rig.sent(R"("pick":[49,39,29])"));
}

TEST(WheelPack, ALockThatOpensUpwardIsCountedTurningDownward) {
  sim::LockModelParams p;
  p.openDir = 1;
  Bench b(p);
  b.rig.set(Key::OpenUp, 1);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_EQ(b.rig.proc.wheels(), 3);
  EXPECT_TRUE(b.rig.sent(R"("n":3,"meas":3,"at":59,)"));
  EXPECT_TRUE(b.rig.sent(R"("pick":[59,59,59])"));
}

}  // namespace
