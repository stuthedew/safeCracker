// The procedure's sequencer, tested with scripted readings and on the
// simulated wheel pack: no motor and no clock (procedure.h).
#include "safecracker/procedure.h"

#include <ArduinoJson.h>
#include <gtest/gtest.h>
#include <math.h>

#include <string>
#include <vector>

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
  int32_t reversalMdeg() const override { return reversal; }
  int32_t reversal = safecracker::kReversalMdeg;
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
    // Every reading from the middle of the region. The tests of the short
    // back-off set it (Backoff.*).
    set(Key::ReadBackoffMdeg, 0);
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
  void toMiddle() { EXPECT_EQ(move().mnum, settings.get(Key::CrMidMnum)); }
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
  // turn in mN.m: the wheels are parked opposite the middle of the region
  // (at 65 for the rig's 15), and the dial turns toward higher numbers with
  // one sample in each hundredth of a turn.
  void countTurns(const int* mnm) {
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Watch);
    const int32_t parkMnum = (settings.get(Key::CrMidMnum) + 50000) % 100000;
    safecracker::Sample s{};
    for (int i = 0; i < 100 * safecracker::kCountTurns; ++i) {
      s.seq = ++seq;
      s.angleMdeg = parkMnum * 36 / 10 + i * 3600 + 1800;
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
  // One position of Mapping or Narrowing: the moves that dial the wheels
  // and turn into the region, then three readings a side with the contact
  // points at `leftMnum` and `rightMnum`. Returns how many moves dialed the
  // wheels.
  int position(int32_t leftMnum, int32_t rightMnum) {
    int moves = -1;  // the last move is the turn into the region
    while (proc.step().kind == ProcStep::Kind::GoToNumber) {
      proc.moveDone();
      ++moves;
    }
    for (int side = 0; side < 2; ++side) {
      for (int i = 0; i < 3; ++i) {
        if (proc.step().kind == ProcStep::Kind::GoToNumber) {
          proc.moveDone();
        }
        EXPECT_EQ(proc.step().kind, ProcStep::Kind::Reading);
        proc.readingDone({true, true, "ok",
                          (side == 0 ? leftMnum : rightMnum) * 36 / 10, ++seq});
      }
    }
    return moves;
  }
  // A whole Mapping whose contact region is 10 to 20 everywhere except at
  // the position `lowIndex`, where it is 10.25 to 19.75.
  void mapWithLowAt(int lowIndex) {
    for (int i = 0; i < safecracker::kMapPositions; ++i) {
      const bool low = i == lowIndex;
      (void)position(low ? 10250 : 10000, low ? 19750 : 20000);
    }
  }
  // The newest line that holds `text`.
  std::string last(const std::string& text) const {
    for (auto it = link.lines.rbegin(); it != link.lines.rend(); ++it) {
      if (it->find(text) != std::string::npos) {
        return *it;
      }
    }
    return "";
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
  EXPECT_TRUE(
      r.sent(R"("ph":2,"pos":15,"n":[65,65,65],"left":10.1,"right":20)"));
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
  EXPECT_TRUE(r.sent(
      R"("code":"trial","s":1,"ph":1,"n":[45,23,78],"opened":false,"peak_unm":134000,"base_unm":30000})"));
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
  EXPECT_TRUE(
      r.sent(R"("n":[45,23,78],"opened":true,"stop":92,"base_unm":30000})"));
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
  EXPECT_TRUE(r.sent(
      R"("n":[45,23,10],"opened":false,"peak_unm":134000,"base_unm":30000})"));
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
  EXPECT_TRUE(
      r.sent(R"("n":[45,23,90],"opened":true,"stop":95,"base_unm":30000})"));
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

TEST(Procedure, ALastNumberAtTheEndOfAShortWatchZoneMakesNoOtherMove) {
  // An opening stop position of 15, inside the contact region 5 to 25: the
  // zone runs from 26 down to 14, 1 number past the stop. A last number of
  // 14 leaves none of it to watch. The trial ends there, not opened; the dial
  // is not sent to another number first.
  ProcRig r;
  r.set(Key::OpenStopMnum, 15000);
  r.trial(45000, 23000, 14000);
  r.proc.start();
  for (int i = 0; i < 3; ++i) (void)r.move();
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Watch);
  EXPECT_EQ(st.travelMnum, -1);
  r.watch(-1);
  EXPECT_TRUE(r.sent(R"("n":[45,23,14],"opened":false)"));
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
  EXPECT_TRUE(r.sent(
      R"("n":[45,23,78],"opened":false,"peak_unm":134000,"base_unm":30000})"));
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
  EXPECT_TRUE(
      r.sent(R"("n":[45,23,78],"opened":true,"stop":10,"base_unm":30000})"));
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
  // Mapping follows: a Reset of four turns to its first number, 0.
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 0);
  EXPECT_EQ(st.turns, 4);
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
  // The Resets of the Mapping that follows turn once more: wheels + 1.
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 0);
  EXPECT_EQ(st.turns, 5);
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
  EXPECT_EQ(r.move().turns, 4);  // on to Mapping with three wheels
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
  EXPECT_EQ(r.move().turns, 4);  // on to Mapping with three wheels
}

TEST(Procedure, TheWheelCountHoldOffersTheMeasuredCountToo) {
  // The dashboard asks which count to use; the answer can be the measured
  // one (design, U6: automatic detection with a manual override).
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
  r.countTurns(mnm);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  // Only the two counts of the hold are offered.
  EXPECT_FALSE(r.proc.chooseCount(2, 9000));
  EXPECT_EQ(r.proc.wheels(), 3);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  r.link.lines.clear();
  EXPECT_TRUE(r.proc.chooseCount(4, 9001));
  EXPECT_EQ(r.proc.wheels(), 4);
  // The event is sent again with the count in use.
  EXPECT_TRUE(
      r.sent(R"("code":"wheel_count","s":9001,"n":4,"meas":4,"at":65,)"));
  EXPECT_TRUE(r.sent(R"("pick":[65,65,65,65])"));
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);  // until Resume
  r.proc.resume();
  const ProcStep st = r.move();
  EXPECT_EQ(st.mnum, 0);
  EXPECT_EQ(st.turns, 5);  // a Reset of a four-wheel lock
  (void)r.position(10000, 20000);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":0,"n":[0,0,0,0],)"));
}

TEST(Procedure, TheProfilesCountCanBeChosenByName) {
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
  r.countTurns(mnm);
  EXPECT_TRUE(r.proc.chooseCount(3, 9001));
  EXPECT_EQ(r.proc.wheels(), 3);
  EXPECT_TRUE(r.sent(R"("s":9001,"n":3,"meas":4,)"));
  r.proc.resume();
  EXPECT_EQ(r.move().turns, 4);
}

TEST(Procedure, NoCountCanBeChosenOutsideTheWheelCountHold) {
  ProcRig r;
  throughTheRegion(r);
  r.countThree();
  EXPECT_FALSE(r.proc.chooseCount(3, 9001));
  // A hold for another cause offers none either.
  ProcRig h;
  throughTheRegion(h);
  h.countThree();
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    (void)h.position(10000, 20000);
  }
  ASSERT_EQ(h.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_FALSE(h.proc.chooseCount(3, 9001));
}

TEST(Procedure, WithCountWheelsOffAnEqualCountDoesNotHold) {
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  r.countThree();
  EXPECT_TRUE(r.sent(R"("n":3,"meas":3,)"));
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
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

// ---------------------------------------------------- mapping and narrowing

// A run with no trial combinations, carried to the start of Mapping.
void toMapping(ProcRig& r) {
  throughTheRegion(r);
  r.countThree();
}

TEST(Procedure, MappingReadsFortyPositionsEachAfterAReset) {
  // "40 positions, at intervals of 2.5 dial graduations ... rotating all
  // wheels to the left four times, stopping at the number under test" (Blaze
  // p. 28). Left is toward higher numbers.
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const ProcStep st = r.proc.step();
    ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber) << i;
    // Where a reading would disturb the last wheel, more moves follow this
    // Reset; it still goes to the number under test.
    EXPECT_EQ(st.mnum, i * 2500) << i;
    EXPECT_EQ(st.turns, 4) << i;
    EXPECT_EQ(st.dir, 1) << i;
    (void)r.position(10000, 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":0,"n":[0,0,0],"left":10,"right":20)"));
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":97.5,"n":[97.5,97.5,97.5],)"));
}

TEST(Procedure, APositionAReadingWouldDisturbParksTheLastWheelOutOfTheWay) {
  // "the last wheel could simply be moved out of the way to a fixed position
  // before readings are taken" (Blaze p. 26). The rig's region is set as
  // 5 to 25; with the pickup tolerance of 2 numbers the last wheel is moved
  // for 3 to 27.
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const int moves = r.position(10000, 20000);
    const bool inside = i * 2500 >= 3000 && i * 2500 <= 27000;
    EXPECT_EQ(moves, inside ? 3 : 1) << i;
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":2.5,"n":[2.5,2.5,2.5],)"));
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":5,"n":[5,5,65],)"));
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":27.5,"n":[27.5,27.5,27.5],)"));
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":25,"n":[25,25,65],)"));
}

TEST(Procedure, TheNarrowestPositionIsTheLowPointAndNarrowingReadsRoundIt) {
  // "repeat the mapping procedure of the previous step at the eleven
  // graduated dial positions +-5 from the identified low point" (Blaze
  // p. 28).
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);  // 52.5
  EXPECT_TRUE(r.sent(R"("code":"low_point")"));
  EXPECT_TRUE(r.sent(R"("ph":4,"n":52.5,"w":9.5,"high":10})"));
  // 52.5 is halfway between two whole numbers: the eleven are 48 to 58.
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const ProcStep st = r.proc.step();
    ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber) << i;
    EXPECT_EQ(st.mnum, 48000 + i * 1000) << i;
    EXPECT_EQ(st.turns, 4) << i;
    (void)r.position(10000, 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"pos":48,"n":[48,48,48],)"));
  EXPECT_TRUE(r.sent(R"("ph":5,"pos":58,"n":[58,58,58],)"));
}

TEST(Procedure, TwoEquallyNarrowPositionsPutTheLowPointBetweenThem) {
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const bool low = i == 21 || i == 22;  // 52.5 and 55
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"n":53.75,"w":9.5,"high":10})"));
  EXPECT_EQ(r.proc.step().mnum, 49000);  // round 54
}

TEST(Procedure, ALowAreaAcrossZeroIsOneLowArea) {
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const bool low = i == 39 || i == 0;  // 97.5 and 0
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"n":98.75,"w":9.5,"high":10})"));
  EXPECT_EQ(r.proc.step().mnum, 94000);  // 99 is the middle of the eleven
}

TEST(Procedure, TheGateNumberIsTheCentreOfTheNarrowingsLowArea) {
  // Blaze: "narrow down the exact position of the low point, to find the
  // center of the gate" (p. 28). The region is narrow at 51 to 55.
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;  // 51 to 55 of 48 to 58
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"n":53,"w":9.5,"high":10})"));
  int32_t gate = 0;
  EXPECT_TRUE(r.proc.gate(gate));
  EXPECT_EQ(gate, 53000);
  // Phase 6 follows: its first test combination is dialed.
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
}

TEST(Procedure, AShallowEdgeOfTheLowAreaIsLeftOut) {
  // Narrowing by 0.5 at 52 to 54, and by 0.2 at 51 and 55: those two are
  // above the half level and outside the low area.
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const int32_t in = i >= 4 && i <= 6 ? 250 : (i == 3 || i == 7 ? 100 : 0);
    (void)r.position(10000 + in, 20000 - in);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"n":53,"w":9.5,"high":10})"));
}

TEST(Procedure, AnEvenLowAreaGivesAHalfNumber) {
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 6;  // 51 to 54
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"n":52.5,"w":9.5,"high":10})"));
}

TEST(Procedure, AMappingWithNoLowPointHoldsAndResumeMapsAgain) {
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    (void)r.position(10000, 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"n":null,"w":10,"high":10})"));
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldNoLowPoint);
  r.proc.resume();
  st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 0);
  int32_t gate = 0;
  EXPECT_FALSE(r.proc.gate(gate));
}

TEST(Procedure, ANarrowingThatDoesNotShowTheLowPointAgainHolds) {
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    (void)r.position(10000, 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"n":null,"w":10,"high":10})"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldNoLowPoint);
}

TEST(Procedure, AKnownWheelStaysOnItsGateWhileTheOthersAreMapped) {
  // "testing 0-38-0, 2.5-38-2.5, 5-38-5, and so on" (Blaze p. 29). The
  // numbers are dialed as a combination: a Reset to the first number, then
  // one Go to number for each further wheel.
  ProcRig r;
  r.proc.start();
  r.proc.know(2, 38000);
  (void)r.move();
  for (int i = 0; i < 3; ++i) {
    r.good(36000);
  }
  for (int i = 0; i < 3; ++i) {
    r.good(72000);
  }
  r.countThree();
  EXPECT_EQ(r.position(10000, 20000), 3);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":0,"n":[0,38,0],)"));
  ProcStep st = r.proc.step();  // the Reset to 2.5, the first number's way
  EXPECT_EQ(st.mnum, 2500);
  EXPECT_EQ(st.dir, 1);
  EXPECT_EQ(st.turns, 4);
  (void)r.position(10000, 20000);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":2.5,"n":[2.5,38,2.5],)"));
  // At 5 a reading would push the last wheel: it goes opposite the region.
  (void)r.position(10000, 20000);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":5,"n":[5,38,65],)"));
}

TEST(Procedure, AHoldBeforeTheRegionDialsThePositionAgain) {
  ProcRig r;
  toMapping(r);
  (void)r.position(10000, 20000);
  (void)r.move();   // the Reset to 2.5
  r.proc.resume();  // held on the way into the region
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 2500);
  EXPECT_EQ(st.turns, 4);
}

TEST(Procedure, AHoldInTheRegionRepeatsTheReadingWithoutDialingAgain) {
  ProcRig r;
  toMapping(r);
  (void)r.position(10000, 20000);
  (void)r.move();  // the Reset to 2.5
  r.toMiddle();    // into the region
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Reading);
  r.proc.resume();  // held during the reading
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 15000);  // back to the middle, the shorter way
  EXPECT_EQ(st.turns, 0);
  EXPECT_EQ(st.dir, 0);
}

TEST(Procedure, AContactRegionAcrossZeroHasItsWidthMeasuredUpTheDial) {
  // Left at 97, right at 4: 7 numbers wide. Phase 2 reads the same region,
  // so the dial slip check sees no slip.
  ProcRig r;
  r.set(Key::CrMidMnum, 500);
  r.startParked();
  for (int i = 0; i < 3; ++i) {
    r.good(349200);  // 97
  }
  for (int i = 0; i < 3; ++i) {
    r.good(14400);  // 4
  }
  r.countThree();
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const bool low = i == 20;
    (void)r.position(low ? 97250 : 97000, low ? 3750 : 4000);
  }
  EXPECT_TRUE(r.sent(R"("ph":4,"n":50,"w":6.5,"high":7})"));
}

// --------------------------------------------------------- short back-off

// The rig's dial: 1 degree is 0.277 of a number. The reversal zone of 1
// degree and a free-running line of 5 degrees are 1.666 numbers, of 3
// degrees 1.111, and of 8 degrees 2.5.
// --------------------------------------------------- wheel identification

// Mapping with its low point at 52.5, then a Narrowing narrow at 51 to 55:
// the gate number is 53, at a width of 9.5 against the high level of 10.
void toWheelId(ProcRig& r) {
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
}
// One test combination whose contact region is low (9.5) or high (10).
void test(ProcRig& r, bool high) {
  (void)r.position(high ? 10000 : 10250, high ? 20000 : 19750);
}

TEST(Procedure, EachWheelIsTestedWithOnlyItMovedOffTheGate) {
  // "In each test combination, we dial the low point on two of the wheels
  // but some number other than the low point on the wheel under test"
  // (Blaze pp. 28-29), 10 numbers away (US 4,905,490). The Mapping is 10
  // wide at both 42.5 and 62.5, so the test number is 63.
  ProcRig r;
  toWheelId(r);
  // Each test is dialed as a combination: one Go to number for each wheel.
  EXPECT_EQ(r.position(10250, 19750), 3);
  EXPECT_EQ(r.position(10250, 19750), 3);
  EXPECT_EQ(r.position(10000, 20000), 3);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[63,53,53],"left":10.25,)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[53,63,53],)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[53,53,63],"left":10,)"));
  // "We should measure a higher relative fence depth with the test
  // combination that moves the largest wheel away" (Blaze p. 29).
  EXPECT_EQ(
      r.last("wheel_id"),
      R"({"t":"evt","code":"wheel_id","s":)" + std::to_string(r.seq) +
          R"(,"ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],"high":10,"low":9.5})");
  int32_t n = 0;
  ASSERT_TRUE(r.proc.known(3, n));
  EXPECT_EQ(n, 53000);
  EXPECT_FALSE(r.proc.known(1, n));
}

TEST(Procedure, TheTestNumberIsOnTheSideTheMappingFoundWider) {
  // The Mapping is wider at 42.5 than at 62.5: the test number is 43.
  ProcRig r;
  toMapping(r);
  for (int i = 0; i < safecracker::kMapPositions; ++i) {
    const bool low = i == 21;
    const bool wide = i == 17;
    (void)r.position(low ? 10250 : (wide ? 9750 : 10000),
                     low ? 19750 : (wide ? 20250 : 20000));
  }
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[43,53,53],)"));
}

TEST(Procedure, PhaseSevenMapsAgainWithTheFoundWheelOnItsGate) {
  // "we must park the known wheel at its low point" (Blaze p. 29).
  ProcRig r;
  toWheelId(r);
  test(r, false);
  test(r, true);  // wheel 2 owns 53
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":2,"w":[9.5,10,9.5],)"));
  (void)r.position(10000, 20000);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":0,"n":[0,53,0],)"));
}

TEST(Procedure, ForTheNextGateOnlyTheUnknownWheelsAreTested) {
  // Wheel 2 is known at 38; the next gate, 53, is tested on wheels 1 and 3.
  // With every number but one known, phase 8 tries the last one.
  ProcRig r;
  r.proc.start();
  r.proc.know(2, 38000);
  (void)r.move();
  for (int i = 0; i < 6; ++i) {
    r.good(i < 3 ? 36000 : 72000);
  }
  r.countThree();
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  test(r, true);
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[63,38,53],)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[53,38,63],)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":1,"w":[10,null,9.5],)"));
  // Phase 8 begins: the first trial, 53-38-0, starts with the Reset to
  // wheel 1's 53, as every trial combination does.
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 53000);
  EXPECT_EQ(st.turns, 4);
  EXPECT_EQ(st.dir, 1);
}

TEST(Procedure, NoTestReadingHighHoldsAndResumeTestsAgain) {
  ProcRig r;
  toWheelId(r);
  for (int i = 0; i < 3; ++i) {
    test(r, false);
  }
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":null,"w":[9.5,9.5,9.5],)"));
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldWheelUnclear);
  int32_t n = 0;
  EXPECT_FALSE(r.proc.known(1, n) || r.proc.known(2, n) || r.proc.known(3, n));
  r.proc.resume();
  r.link.lines.clear();
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[63,53,53],)"));
}

TEST(Procedure, TwoTestsReadingHighHold) {
  ProcRig r;
  toWheelId(r);
  test(r, true);
  test(r, false);
  test(r, true);
  EXPECT_TRUE(r.sent(R"("wheel":null,"w":[10,9.5,10],)"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldWheelUnclear);
}

TEST(Procedure, TheLastWheelsTestTakesTheOtherNumberWhenAReadingWouldPushIt) {
  // A gate at 0: the test number is 10, inside the part of the dial a
  // reading travels over (3 to 27 with the pickup tolerance). The last
  // wheel's test takes 90 instead.
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(0);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;  // 98 to 2 of 95 to 5
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  EXPECT_TRUE(r.sent(R"("ph":5,"n":0,)"));
  for (int i = 0; i < 3; ++i) {
    test(r, i == 2);
  }
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":0,"n":[10,0,0],)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":0,"n":[0,0,90],)"));
  EXPECT_TRUE(r.sent(R"("wheel":3,)"));
}

struct BackoffRig : ProcRig {
  BackoffRig() { set(Key::ReadBackoffMdeg, 5000); }
  // Carries out the move to the reading's start, when one is due, and
  // returns the reading. `startMnum` is where that move went, or -1.
  ProcStep toReading(int32_t* startMnum = nullptr) {
    ProcStep st = proc.step();
    if (startMnum != nullptr) {
      *startMnum = st.kind == ProcStep::Kind::GoToNumber ? st.mnum : -1;
    }
    if (st.kind == ProcStep::Kind::GoToNumber) {
      EXPECT_EQ(st.dir, 0);
      EXPECT_EQ(st.turns, 0);
      proc.moveDone();
      st = proc.step();
    }
    EXPECT_EQ(st.kind, ProcStep::Kind::Reading);
    return st;
  }
  void done(int32_t mnum) {
    proc.readingDone({true, true, "ok", mnum * 36 / 10, ++seq});
  }
  // One whole position with every reading at its side's contact point.
  // Returns the readings' steps.
  std::vector<ProcStep> readPosition(int32_t leftMnum, int32_t rightMnum) {
    std::vector<ProcStep> readings;
    const size_t before = count(R"("code":"position")");
    for (int i = 0; i < 40 && count(R"("code":"position")") == before; ++i) {
      const ProcStep st = proc.step();
      if (st.kind == ProcStep::Kind::GoToNumber) {
        proc.moveDone();
      } else if (st.kind == ProcStep::Kind::Reading) {
        readings.push_back(st);
        done(st.side == 0 ? leftMnum : rightMnum);
      } else {
        ADD_FAILURE() << "a step that is neither a move nor a reading";
        break;
      }
    }
    return readings;
  }
  size_t count(const std::string& text) const {
    size_t n = 0;
    for (const std::string& line : link.lines) {
      n += line.find(text) != std::string::npos ? 1 : 0;
    }
    return n;
  }
  // Phase 2 with the contact points at 10 and 20, then the wheel count: the
  // run is at the first position of the Mapping.
  void toMapping() {
    startParked();
    (void)readPosition(10000, 20000);
    countThree();
  }
};

TEST(Backoff, TheFirstReadingOfASideLocatesAndTheRepeatsStartShortOfIt) {
  BackoffRig r;
  r.startParked();
  r.toMiddle();
  // No contact point is known yet: the locating reading starts from the
  // middle, as every reading did before.
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Reading);
  EXPECT_EQ(st.side, 0);
  EXPECT_EQ(st.travelMnum, -10000);
  r.done(9000);
  EXPECT_EQ(
      r.last("reading"),
      R"({"t":"evt","code":"reading","s":1,"s0":0,"side":"left","i":0,"fit":"ok","cp":9,"bo":5,"loc":true})");
  // Each repeat starts 1.666 numbers before the contact point the locating
  // reading found, and ends where a reading from the middle ends, at 5.
  const int32_t left[3] = {10000, 10100, 10100};
  for (int i = 0; i < 3; ++i) {
    int32_t start = 0;
    st = r.toReading(&start);
    EXPECT_EQ(start, 10666) << i;
    EXPECT_EQ(st.side, 0) << i;
    EXPECT_EQ(st.travelMnum, -5666) << i;
    r.done(left[i]);
  }
  EXPECT_EQ(
      r.last("reading"),
      R"({"t":"evt","code":"reading","s":4,"s0":0,"side":"left","i":2,"fit":"ok","cp":10.1,"bo":5})");
  // The right side locates from the middle too, then starts short.
  int32_t start = 0;
  st = r.toReading(&start);
  EXPECT_EQ(start, 15000);
  EXPECT_EQ(st.side, 1);
  EXPECT_EQ(st.travelMnum, 10000);
  r.done(20000);
  for (int i = 0; i < 3; ++i) {
    st = r.toReading(&start);
    EXPECT_EQ(start, 18334) << i;
    EXPECT_EQ(st.travelMnum, 6666) << i;
    r.done(20000);
  }
  // The median of the three repeats. With the locating reading at 9 among
  // the first three, the left one would be 10.
  EXPECT_TRUE(
      r.sent(R"("ph":2,"pos":15,"n":[65,65,65],"left":10.1,"right":20)"));
  EXPECT_EQ(r.count(R"("code":"reading")"), 8u);
  EXPECT_EQ(r.count(R"("loc":true)"), 2u);
}

TEST(Backoff, TheNextPositionLocatesFromTheLastPositionsContactPoints) {
  BackoffRig r;
  r.toMapping();
  // The first position of the Mapping takes the shorter line, 3 degrees:
  // the repeats start 1.111 numbers before the contact point, and the
  // locating reading one number more, before the contact points of phase 2.
  const std::vector<ProcStep> readings = r.readPosition(10000, 20000);
  ASSERT_EQ(readings.size(), 8u);
  EXPECT_EQ(readings[0].travelMnum, -7111);  // from 12.111 to 5
  EXPECT_EQ(readings[1].travelMnum, -6111);  // from 11.111
  EXPECT_EQ(readings[3].travelMnum, -6111);
  EXPECT_EQ(readings[4].travelMnum, 7111);  // from 17.889 to 25
  EXPECT_EQ(readings[5].travelMnum, 6111);
  EXPECT_TRUE(r.sent(R"("i":0,"fit":"ok","cp":10,"bo":3,"loc":true})"));
}

TEST(Backoff, ThePositionsOfAPhaseTakeTheThreeLinesInTurn) {
  // Box's Evolutionary Operation: the best known setting and one step
  // either side of it, in a cycle.
  BackoffRig r;
  r.toMapping();
  const char* line[4] = {R"("bo":3})", R"("bo":5})", R"("bo":8})",
                         R"("bo":3})"};
  const int32_t repeat[4] = {-6111, -6666, -7500, -6111};
  for (int i = 0; i < 4; ++i) {
    const std::vector<ProcStep> readings = r.readPosition(10000, 20000);
    ASSERT_EQ(readings.size(), 8u);
    EXPECT_EQ(readings[1].travelMnum, repeat[i]) << i;
    EXPECT_NE(r.last("reading").find(line[i]), std::string::npos) << i;
  }
  // The one position of phase 2 took the setting itself.
  EXPECT_NE(r.link.lines[0].find(R"("bo":5,"loc":true})"), std::string::npos)
      << r.link.lines[0];
}

TEST(Backoff, WithTheCycleOffEveryPositionTakesTheSetting) {
  BackoffRig r;
  r.set(Key::ReadBackoffCycle, 0);
  r.set(Key::ReadBackoffMdeg, 4000);
  r.toMapping();
  for (int i = 0; i < 3; ++i) {
    (void)r.readPosition(10000, 20000);
    EXPECT_NE(r.last("reading").find(R"("bo":4})"), std::string::npos) << i;
  }
}

TEST(Backoff, TheVariantsAreRunSettings) {
  BackoffRig r;
  r.set(Key::ReadBackoffLoMdeg, 2000);
  r.set(Key::ReadBackoffHiMdeg, 12500);
  r.toMapping();
  (void)r.readPosition(10000, 20000);
  EXPECT_NE(r.last("reading").find(R"("bo":2})"), std::string::npos);
  (void)r.readPosition(10000, 20000);
  (void)r.readPosition(10000, 20000);
  EXPECT_NE(r.last("reading").find(R"("bo":12.5})"), std::string::npos);
}

TEST(Backoff, ARejectedLocatingReadingIsRepeatedFromTheMiddle) {
  // Where the last position's contact point was, the load may already be
  // rising at this one.
  BackoffRig r;
  r.toMapping();
  (void)r.move();  // the Reset of the position
  (void)r.move();  // the turn into the region
  int32_t start = 0;
  ProcStep st = r.toReading(&start);
  EXPECT_EQ(start, 12111);
  r.proc.readingDone({true, false, "out_of_range", 0, ++r.seq});
  EXPECT_NE(
      r.last("reading").find(R"("fit":"out_of_range","bo":3,"loc":true})"),
      std::string::npos);
  st = r.toReading(&start);
  EXPECT_EQ(start, 15000);
  EXPECT_EQ(st.travelMnum, -10000);
  r.done(10000);
  EXPECT_NE(r.last("reading").find(R"("loc":true})"), std::string::npos);
  // The repeats start before the contact point that reading found.
  st = r.toReading(&start);
  EXPECT_EQ(start, 11111);
}

TEST(Backoff, AfterAHoldTheSideLocatesAgainFromTheMiddleAndKeepsItsReadings) {
  BackoffRig r;
  r.startParked();
  r.toMiddle();
  r.done(10000);  // locating
  (void)r.toReading();
  r.done(10000);  // the first of the three
  (void)r.toReading();
  r.proc.readingDone({false, false, "no_contact", 0, ++r.seq});
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  r.proc.resume();
  int32_t start = 0;
  ProcStep st = r.toReading(&start);
  EXPECT_EQ(start, 15000);
  EXPECT_EQ(st.travelMnum, -10000);
  r.done(10500);
  EXPECT_NE(r.last("reading").find(
                R"("i":1,"fit":"ok","cp":10.5,"bo":5,"loc":true})"),
            std::string::npos);
  st = r.toReading(&start);
  EXPECT_EQ(start, 12166);  // before the new locating reading's 10.5
  r.done(10500);
  EXPECT_NE(r.last("reading").find(R"("i":1,"fit":"ok","cp":10.5,"bo":5})"),
            std::string::npos);
}

TEST(Backoff, ALineLongerThanTheWayFromTheMiddleStartsAtTheMiddle) {
  // 31 degrees are 8.6 numbers, and the contact points are 5 from the
  // middle: this is the long approach.
  BackoffRig r;
  r.set(Key::ReadBackoffMdeg, 30000);
  r.startParked();
  const std::vector<ProcStep> readings = r.readPosition(10000, 20000);
  ASSERT_EQ(readings.size(), 8u);
  for (const ProcStep& st : readings) {
    EXPECT_EQ(st.travelMnum, st.side == 0 ? -10000 : 10000);
  }
}

TEST(Backoff, AContactRegionAcrossZeroStartsItsRepeatsAcrossZeroToo) {
  BackoffRig r;
  r.set(Key::CrMidMnum, 500);
  r.startParked();
  r.toMiddle();
  r.done(97000);  // locating: the left contact point is at 97
  int32_t start = 0;
  ProcStep st = r.toReading(&start);
  EXPECT_EQ(start, 98666);          // 1.666 numbers above 97
  EXPECT_EQ(st.travelMnum, -8166);  // to 90.5
  for (int i = 0; i < 3; ++i) {
    r.done(97000);
    st = r.toReading(&start);
  }
  EXPECT_EQ(start, 500);  // the right side locates from the middle
  r.done(4000);           // and finds its contact point at 4
  st = r.toReading(&start);
  EXPECT_EQ(start, 2334);
  EXPECT_EQ(st.travelMnum, 8166);  // to 10.5
}

TEST(Backoff, TheLeadTakesTheReversalZoneFromTheStateMachine) {
  // With the dial angle from the step count the reversal zone is longer by
  // the play (robot setting rev_play_mdeg, 1.2 degrees to start with): the
  // repeats start 1 + 1.2 + 3 degrees, 1.444 numbers, before the contact
  // point, where they start 1.111 with the angle sensor.
  BackoffRig r;
  r.dial.reversal = safecracker::kReversalMdeg + 1200;
  r.toMapping();
  const std::vector<ProcStep> readings = r.readPosition(10000, 20000);
  ASSERT_EQ(readings.size(), 8u);
  EXPECT_EQ(readings[0].travelMnum, -7444);  // from 12.444 to 5
  EXPECT_EQ(readings[1].travelMnum, -6444);  // from 11.444
  EXPECT_EQ(readings[5].travelMnum, 6444);
}

TEST(Backoff, WithTheSettingAtZeroEveryReadingStartsFromTheMiddle) {
  ProcRig r;  // the rig sets 0
  r.startParked();
  r.good(36000);
  r.good(36000);
  r.good(36000);
  EXPECT_EQ(
      r.last("reading"),
      R"({"t":"evt","code":"reading","s":3,"s0":0,"side":"left","i":2,"fit":"ok","cp":10})");
  EXPECT_FALSE(r.sent(R"("loc")"));
}

TEST(Backoff, StartIsRefusedForALineShorterThanAReadingCanFit) {
  ProcRig r;
  r.set(Key::ReadBackoffMdeg, safecracker::kMinBackoffMdeg - 1);
  EXPECT_STREQ(r.proc.startRefusal(), "under_limit:rd_bo_mdeg");
  r.set(Key::ReadBackoffMdeg, safecracker::kMinBackoffMdeg);
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
  r.set(Key::ReadBackoffMdeg, 0);
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
}

// --------------------------------------------------- false-contact checks

// Readings with a shape: a rising slope in counts per degree, and the RMS
// distance of the confirmation samples from the rising line, with a load
// cell noise of 1,000 counts. Every reading starts from the middle.
struct CheckRig : ProcRig {
  // The outcome of a reading with a contact point at `mnum`.
  safecracker::ReadingOutcome shaped(int32_t mnum, int32_t slope,
                                     int32_t confirmRms) {
    safecracker::ReadingOutcome o{true, true, "ok", mnum * 36 / 10, ++seq};
    o.shape.contact = true;
    o.shape.fitted = true;
    o.shape.triggerSeq = seq - 12;
    o.shape.baseCounts = 5000;
    o.shape.levelCounts = 5010;
    o.shape.riseCounts = 5020;
    o.shape.slopeFree = 7;
    o.shape.slopeRise = slope;
    o.shape.nFree = 110;
    o.shape.nRise = 80;
    o.shape.residualCounts = 990;
    o.shape.nConfirm = 12;
    o.shape.confirmRmsCounts = confirmRms;
    o.noiseCounts = 1000;
    return o;
  }
  // Carries out the move to the middle, when one is due, then the reading.
  void read(int32_t mnum, int32_t slope, int32_t confirmRms = 1000) {
    if (proc.step().kind == ProcStep::Kind::GoToNumber) {
      proc.moveDone();
    }
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Reading);
    proc.readingDone(shaped(mnum, slope, confirmRms));
  }
};

TEST(Checks, EveryReadingWithAContactSendsItsFitDetails) {
  CheckRig r;
  r.startParked();
  r.read(10000, 9000);
  ASSERT_GE(r.link.lines.size(), 2u);
  EXPECT_EQ(
      r.link.lines[0],
      R"({"t":"evt","code":"reading","s":1,"s0":0,"side":"left","i":0,"fit":"ok","cp":10})");
  // No earlier slope yet: the slope check has nothing to report.
  EXPECT_EQ(
      r.link.lines[1],
      R"({"t":"evt","code":"fit","s":1,"trig":4294967285,"base":5000,"xm":36000,"lf":5010,"lr":5020,"mf":7,"mr":9000,"nf":110,"nr":80,"rs":990,"lc":1,"nz":1000})");
  r.read(10000, 9450, 1500);
  EXPECT_EQ(
      r.last(R"("code":"fit")"),
      R"({"t":"evt","code":"fit","s":2,"trig":4294967286,"base":5000,"xm":36000,"lf":5010,"lr":5020,"mf":7,"mr":9450,"nf":110,"nr":80,"rs":990,"lc":1.5,"nz":1000,"sc":1.05,"ms":9000})");
}

TEST(Checks, AReadingThatLeavesTheRisingLineIsRejectedAndRepeated) {
  CheckRig r;
  r.startParked();
  r.read(10000, 9000, 2000);  // 2.0 times the noise: still inside
  EXPECT_TRUE(r.sent(R"("i":0,"fit":"ok","cp":10})"));
  r.read(10000, 9000, 2001);
  EXPECT_EQ(
      r.last(R"("code":"reading")"),
      R"({"t":"evt","code":"reading","s":2,"s0":0,"side":"left","i":1,"fit":"line_check"})");
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("lc":2.001,"nz":1000)"),
            std::string::npos);
  // The same reading is taken again.
  r.read(10000, 9000);
  EXPECT_TRUE(r.sent(R"("i":1,"fit":"ok","cp":10})"));
}

TEST(Checks, FourRejectedReadingsInARowHold) {
  CheckRig r;
  r.startParked();
  for (int i = 0; i < safecracker::kMaxRepeats; ++i) {
    r.read(10000, 9000, 5000);
    EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber) << i;
  }
  r.read(10000, 9000, 5000);
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
}

TEST(Checks, ASlopeOutsideTheWindowOfTheEarlierSlopeIsRejected) {
  CheckRig r;
  r.startParked();
  r.read(10000, 10000);  // the first accepted reading is the earlier slope
  r.read(10000, 9100);   // 0.91: the low edge
  EXPECT_TRUE(r.sent(R"("i":1,"fit":"ok","cp":10})"));
  r.read(10000, 9099);
  EXPECT_NE(r.last(R"("code":"reading")").find(R"("i":2,"fit":"slope_check"})"),
            std::string::npos);
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("sc":0.909,"ms":10000})"),
            std::string::npos);
  r.read(10000, 11110);  // 1.111: the ratio is kept to a thousandth
  EXPECT_NE(r.last(R"("code":"reading")").find(R"("fit":"slope_check"})"),
            std::string::npos);
  r.read(10000, 11100);  // 1.11: the high edge
  EXPECT_TRUE(r.sent(R"("i":2,"fit":"ok","cp":10})"));
}

TEST(Checks, ARiseTheOtherWayIsOutsideTheWindow) {
  CheckRig r;
  r.startParked();
  r.read(10000, -10000);
  r.read(10000, 10000);
  EXPECT_NE(r.last(R"("code":"reading")").find(R"("fit":"slope_check"})"),
            std::string::npos);
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("sc":-1,"ms":-10000})"),
            std::string::npos);
}

TEST(Checks, EachSideHasItsOwnEarlierSlope) {
  CheckRig r;
  r.startParked();
  for (int i = 0; i < 3; ++i) {
    r.read(10000, -9000);
  }
  r.read(20000, 12000);  // the right side's first: nothing to hold it against
  EXPECT_TRUE(r.sent(R"("side":"right","i":0,"fit":"ok","cp":20})"));
  EXPECT_EQ(r.last(R"("code":"fit")").find(R"("sc")"), std::string::npos);
}

TEST(Checks, AfterAPositionTheEarlierSlopeIsTheMedianOfItsReadings) {
  CheckRig r;
  r.startParked();
  r.read(10000, 9000);
  r.read(10000, 9300);
  r.read(10000, 9600);
  for (int i = 0; i < 3; ++i) {
    r.read(20000, 9000);
  }
  ASSERT_TRUE(r.sent(R"("code":"position")"));
  r.countThree();
  (void)r.move();  // the Reset of the first Mapping position
  r.read(10000, 9300);
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("sc":1,"ms":9300})"),
            std::string::npos);
}

TEST(Checks, WithNoEarlierSlopeTheRangeOfTheLockProfileIsUsedWhenSet) {
  // 17,000 counts per mN.m: 8,500 counts per degree are 0.5 mN.m per degree.
  CheckRig r;
  r.set(Key::ReadSlopeMin, 520);
  r.set(Key::ReadSlopeMax, 2000);
  r.startParked();
  r.read(10000, 8500);
  EXPECT_NE(r.last(R"("code":"reading")").find(R"("i":0,"fit":"slope_check"})"),
            std::string::npos);
  r.read(10000, -9350);  // 0.55 mN.m per degree, whichever way the load goes
  EXPECT_TRUE(r.sent(R"("i":0,"fit":"ok","cp":10})"));
}

TEST(Checks, TheChecksAreRunSettings) {
  CheckRig r;
  r.set(Key::ReadLineMax, 3000);
  r.set(Key::ReadSlopeLo, 500);
  r.set(Key::ReadSlopeHi, 2000);
  r.startParked();
  r.read(10000, 10000, 3000);
  r.read(10000, 5000);
  r.read(10000, 20000);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  EXPECT_FALSE(r.sent("_check"));
  EXPECT_TRUE(r.sent(R"("i":2,"fit":"ok","cp":10})"));
}

TEST(Checks, ACheckThatIsOffRejectsNothingAndTheLineValueIsStillSent) {
  CheckRig r;
  r.set(Key::ReadLineMax, 0);
  r.set(Key::ReadSlopeHi, 0);
  r.startParked();
  r.read(10000, 10000);
  r.read(10000, 30000, 9000);
  EXPECT_TRUE(r.sent(R"("i":1,"fit":"ok","cp":10})"));
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("lc":9,"nz":1000})"),
            std::string::npos);
}

// The `fit` line has room for a ratio up to 999.999. The checks decide on
// the whole value.
TEST(Checks, ARatioTooLargeForTheLineIsReportedAtItsTopAndStillChecked) {
  CheckRig r;
  r.set(Key::ReadLineMax, 2000000);
  r.set(Key::ReadSlopeHi, 2000000);
  r.startParked();
  r.read(10000, 1000);
  r.read(10000, 1500000, 1500000);  // 1,500 times the slope and the noise
  EXPECT_TRUE(r.sent(R"("i":1,"fit":"ok","cp":10})"));
  EXPECT_NE(r.last(R"("code":"fit")")
                .find(R"("lc":999.999,"nz":1000,"sc":999.999,"ms":1000})"),
            std::string::npos);
  r.read(10000, 1000, 2500000);
  EXPECT_NE(r.last("reading").find(R"("fit":"line_check")"), std::string::npos);
  r.read(10000, -2500000);
  EXPECT_NE(r.last("reading").find(R"("fit":"slope_check")"),
            std::string::npos);
  EXPECT_NE(r.last(R"("code":"fit")").find(R"("sc":-999.999,"ms":1000})"),
            std::string::npos);
}

TEST(Checks, AReadingWithoutConfirmationSamplesHasNoLineCheck) {
  CheckRig r;
  r.startParked();
  (void)r.move();
  safecracker::ReadingOutcome o = r.shaped(10000, 9000, 9000);
  o.shape.nConfirm = 0;
  r.proc.readingDone(o);
  EXPECT_TRUE(r.sent(R"("i":0,"fit":"ok","cp":10})"));
  EXPECT_EQ(r.last(R"("code":"fit")").find(R"("lc")"), std::string::npos);
}

TEST(Checks, ARejectedFitSendsTheBaselineAndTheTriggerOnly) {
  CheckRig r;
  r.startParked();
  (void)r.move();
  safecracker::ReadingOutcome o{true, false, "out_of_range", 0, ++r.seq};
  o.shape.contact = true;
  o.shape.triggerSeq = 77;
  o.shape.baseCounts = -4000;
  r.proc.readingDone(o);
  EXPECT_EQ(r.last(R"("code":"fit")"),
            R"({"t":"evt","code":"fit","s":1,"trig":77,"base":-4000})");
}

TEST(Checks, AReadingWithoutAContactSendsNoFitLine) {
  CheckRig r;
  r.startParked();
  r.rejected(false);
  EXPECT_FALSE(r.sent(R"("code":"fit")"));
}

TEST(Checks, StartIsRefusedForASlopeRangeTheWrongWayRound) {
  ProcRig r;
  r.set(Key::ReadSlopeLo, 1200);
  EXPECT_STREQ(r.proc.startRefusal(), "over_limit:rd_slope_lo");
  r.set(Key::ReadSlopeHi, 0);  // the check is off
  EXPECT_EQ(r.proc.startRefusal(), nullptr);
  r.set(Key::ReadSlopeMin, 2000);
  r.set(Key::ReadSlopeMax, 500);
  EXPECT_STREQ(r.proc.startRefusal(), "over_limit:rd_slope_min");
}

// -------------------------------------------------------------------- defer

// A run with Defer on (run setting rd_defer), at the first position of the
// Mapping. Every reading starts from the middle.
struct DeferRig : ProcRig {
  DeferRig() {
    set(Key::ReadDefer, 1);
    toMapping(*this);
  }
  // Dials the position that is due and fails it: its first reading finds no
  // contact point.
  void fail() {
    while (proc.step().kind == ProcStep::Kind::GoToNumber) {
      proc.moveDone();
    }
    ASSERT_EQ(proc.step().kind, ProcStep::Kind::Reading);
    proc.readingDone({false, false, "no_contact", 0, ++seq});
  }
  void read(int positions = 1) {
    for (int i = 0; i < positions; ++i) {
      (void)position(10000, 20000);
    }
  }
  size_t count(const std::string& text) const {
    size_t n = 0;
    for (const std::string& line : link.lines) {
      n += line.find(text) != std::string::npos ? 1 : 0;
    }
    return n;
  }
};

TEST(Defer, IsOffUntilTheRunChoosesItAndAFailedPositionHolds) {
  ProcRig r;
  EXPECT_EQ(r.settings.get(Key::ReadDefer), 0);
  toMapping(r);
  (void)r.move();
  r.rejected(false);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_FALSE(r.sent(R"("code":"deferred")"));
}

TEST(Defer, AFailedPositionIsLeftOutAndTheNextOneIsRead) {
  // "Logs the rejected reading, skips to the next position" (dashboard
  // design document, "When a reading fails", option C).
  DeferRig r;
  r.read();
  r.fail();  // 2.5
  EXPECT_EQ(
      r.last("deferred"),
      R"({"t":"evt","code":"deferred","s":614,"ph":4,"pos":2.5,"n":1,"why":"reading_rejected"})");
  EXPECT_FALSE(r.sent(R"("code":"reading_rejected")"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 5000);
  EXPECT_EQ(st.turns, 4);
}

TEST(Defer, ARejectedFitIsRepeatedBeforeThePositionIsDeferred) {
  DeferRig r;
  (void)r.move();
  for (int i = 0; i < safecracker::kMaxRepeats; ++i) {
    r.rejected(true);
    EXPECT_FALSE(r.sent(R"("code":"deferred")")) << i;
  }
  r.rejected(true);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":0,"n":1,"why":"reading_rejected"})"));
  EXPECT_EQ(r.proc.step().mnum, 2500);
}

TEST(Defer, DeferredPositionsAreReadAgainBeforeTheLowPointIsFound) {
  // A Mapping position that is left out may be the only one inside a gate:
  // here it is, at 52.5.
  DeferRig r;
  r.read(21);
  r.fail();  // 52.5
  r.read(17);
  EXPECT_FALSE(r.sent(R"("code":"redo")"));
  EXPECT_FALSE(r.sent(R"("code":"low_point")"));
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(r.proc.step().mnum, 97500);
  r.read();
  EXPECT_NE(r.last(R"("code":"redo")").find(R"("ph":4,"n":1})"),
            std::string::npos);
  EXPECT_FALSE(r.sent(R"("code":"low_point")"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 52500);
  EXPECT_EQ(st.turns, 4);
  (void)r.position(10250, 19750);
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":52.5,"n":[52.5,52.5,52.5],)"));
  EXPECT_EQ(
      r.last("redone"),
      R"({"t":"evt","code":"redone","s":848,"ph":4,"pos":52.5,"ok":true,"n":0})");
  EXPECT_TRUE(r.sent(R"("ph":4,"n":52.5,"w":9.5,"high":10})"));
  EXPECT_EQ(r.proc.step().mnum, 48000);  // the Narrowing has begun
}

TEST(Defer, SeveralDeferredPositionsAreReadAgainLowestFirst) {
  DeferRig r;
  r.read(5);
  r.fail();  // 12.5
  r.read(10);
  r.fail();  // 40
  r.read(22);
  r.fail();  // 97.5, the last position of the phase
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":97.5,"n":3,"why":"reading_rejected"})"));
  EXPECT_NE(r.last(R"("code":"redo")").find(R"("ph":4,"n":3})"),
            std::string::npos);
  for (int32_t mnum : {12500, 40000, 97500}) {
    EXPECT_EQ(r.proc.step().mnum, mnum);
    r.read();
  }
  EXPECT_EQ(r.count(R"("code":"redone")"), 3u);
  EXPECT_TRUE(r.sent(R"("pos":40,"ok":true,"n":1})"));
  // Every width is 10: the graph of the 40 has no low point.
  EXPECT_TRUE(r.sent(R"("ph":4,"n":null,"w":10,"high":10})"));
}

TEST(Defer, TheThirdPositionInARowToFailHolds) {
  // "Escalates to Hold after 3 consecutive rejected positions" (same
  // section). A cause that lasts would fail every position.
  DeferRig r;
  r.read(7);
  r.fail();  // 17.5
  r.fail();  // 20
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  r.fail();  // 22.5
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  EXPECT_TRUE(r.sent(R"("code":"reading_rejected")"));
  // The first two stay deferred; the third is the one the robot holds at.
  EXPECT_EQ(r.count(R"("code":"deferred")"), 2u);
  EXPECT_TRUE(r.sent(R"("pos":20,"n":2,"why":"reading_rejected"})"));
  // Unhold takes the reading again, at the same position.
  r.proc.resume();
  r.read();
  EXPECT_TRUE(r.sent(R"("ph":4,"pos":22.5,"n":[22.5,22.5,65],)"));
  EXPECT_EQ(r.proc.step().mnum, 25000);
}

TEST(Defer, AfterTheHoldAPositionThatFailsAgainHoldsAgain) {
  DeferRig r;
  r.fail();
  r.fail();
  r.fail();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  r.proc.resume();
  r.fail();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_EQ(r.count(R"("code":"deferred")"), 2u);
}

TEST(Defer, APositionThatIsReadStartsTheCountOfFailuresAgain) {
  DeferRig r;
  r.fail();
  r.fail();
  r.read();
  r.fail();
  r.fail();
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  EXPECT_TRUE(r.sent(R"("pos":10,"n":4,"why":"reading_rejected"})"));
  EXPECT_FALSE(r.sent(R"("code":"reading_rejected")"));
}

TEST(Defer, ADeferredPositionThatFailsAgainHolds) {
  // "or when a deferred retry fails" (same section).
  DeferRig r;
  r.read(3);
  r.fail();  // 7.5
  r.read(36);
  EXPECT_EQ(r.proc.step().mnum, 7500);
  r.fail();
  EXPECT_EQ(
      r.last("redone"),
      R"({"t":"evt","code":"redone","s":843,"ph":4,"pos":7.5,"ok":false,"n":1})");
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  EXPECT_TRUE(r.sent(R"("code":"reading_rejected")"));
  // Unhold takes the reading again; the position is then read.
  r.proc.resume();
  r.read();
  EXPECT_TRUE(r.sent(R"("pos":7.5,"ok":true,"n":0})"));
  EXPECT_TRUE(r.sent(R"("code":"low_point")"));
}

TEST(Defer, TheNarrowingDefersTooAndFindsTheGateAfterItsRedo) {
  DeferRig r;
  r.mapWithLowAt(21);  // 52.5: the Narrowing reads 48 to 58
  r.read(5);
  r.fail();  // 53, the gate
  EXPECT_TRUE(r.sent(R"("ph":5,"pos":53,"n":1,"why":"reading_rejected"})"));
  r.read(5);
  EXPECT_NE(r.last(R"("code":"redo")").find(R"("ph":5,"n":1})"),
            std::string::npos);
  int32_t gate = 0;
  EXPECT_FALSE(r.proc.gate(gate));
  EXPECT_EQ(r.proc.step().mnum, 53000);
  (void)r.position(10250, 19750);
  EXPECT_TRUE(r.sent(R"("ph":5,"pos":53,"ok":true,"n":0})"));
  ASSERT_TRUE(r.proc.gate(gate));
  EXPECT_EQ(gate, 53000);
}

TEST(Defer, AMappingThatIsMappedAgainStartsWithNothingDeferred) {
  DeferRig r;
  r.fail();
  r.read(39);
  r.read();  // the redo of 0; every width is 10, so no low point
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  r.proc.resume();
  r.mapWithLowAt(21);
  EXPECT_EQ(r.count(R"("code":"redo")"), 1u);
  EXPECT_EQ(r.proc.step().mnum, 48000);  // the Narrowing
}

TEST(Defer, TheContactRegionHoldsAtOnce) {
  // "Every later reading needs the contact region, because its travel has
  // to reach the contact point" (same section, "By phase").
  ProcRig r;
  r.set(Key::ReadDefer, 1);
  r.startParked();
  r.rejected(false);
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  EXPECT_FALSE(r.sent(R"("code":"deferred")"));
}

// The Mapping and the Narrowing of toWheelId, with nothing deferred: the
// three test combinations of the gate number 53 are next.
void toTests(DeferRig& r) {
  r.mapWithLowAt(21);
  for (int i = 0; i < safecracker::kNarrowPositions; ++i) {
    const bool low = i >= 3 && i <= 7;
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
}

TEST(Defer, ATestCombinationThatFailsIsReadAgainAfterTheOthers) {
  // "Defers. Retries after the other two, before they are compared"
  // (dashboard design document, "When a reading fails", "By phase").
  DeferRig r;
  toTests(r);
  r.fail();  // the test of wheel 1
  EXPECT_NE(
      r.last(R"("code":"deferred")")
          .find(R"("ph":6,"pos":53,"wheel":1,"n":1,"why":"reading_rejected"})"),
      std::string::npos);
  test(r, false);
  test(r, true);
  EXPECT_NE(r.last(R"("code":"redo")").find(R"("ph":6,"n":1})"),
            std::string::npos);
  EXPECT_FALSE(r.sent(R"("code":"wheel_id")"));
  r.link.lines.clear();
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"n":[63,53,53],)"));
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"wheel":1,"ok":true,"n":0})"));
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],)"));
  EXPECT_FALSE(r.sent(R"("code":"reading_rejected")"));
  int32_t n = 0;
  ASSERT_TRUE(r.proc.known(3, n));
  EXPECT_EQ(n, 53000);
}

TEST(Defer, TheWheelIsFoundWhenItsOwnTestWasTheDeferredOne) {
  DeferRig r;
  toTests(r);
  test(r, false);
  test(r, false);
  r.fail();  // the test of wheel 3, which owns the gate
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"wheel":3,"n":1,)"));
  EXPECT_FALSE(r.sent(R"("code":"wheel_id")"));
  test(r, true);
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],)"));
}

TEST(Defer, ADeferredTestCombinationThatFailsAgainHolds) {
  DeferRig r;
  toTests(r);
  test(r, false);
  r.fail();  // the test of wheel 2
  test(r, true);
  r.fail();
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"wheel":2,"ok":false,"n":1})"));
  const ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  EXPECT_FALSE(r.sent(R"("code":"wheel_id")"));
  // Unhold takes the reading again, and the tests are compared after it.
  r.proc.resume();
  test(r, false);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"wheel":2,"ok":true,"n":0})"));
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],)"));
}

TEST(Defer, TheThirdTestCombinationInARowToFailHolds) {
  DeferRig r;
  toTests(r);
  r.fail();
  r.fail();
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  r.fail();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_EQ(r.count(R"("code":"deferred")"), 2u);
  EXPECT_TRUE(r.sent(R"("ph":6,"pos":53,"wheel":2,"n":2,)"));
  r.proc.resume();
  test(r, true);  // wheel 3
  EXPECT_NE(r.last(R"("code":"redo")").find(R"("ph":6,"n":2})"),
            std::string::npos);
  test(r, false);  // wheel 1 again
  test(r, false);  // wheel 2 again
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],)"));
}

TEST(Defer, TestsThatAreDialedAgainStartWithNothingDeferred) {
  // No test reads high: the robot holds with `wheel_unclear`, and Resume
  // dials every test again.
  DeferRig r;
  toTests(r);
  r.fail();
  test(r, false);
  test(r, false);
  test(r, false);  // wheel 1 again
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(r.proc.step().why, safecracker::kHoldWheelUnclear);
  r.proc.resume();
  test(r, false);
  test(r, false);
  test(r, true);
  EXPECT_EQ(r.count(R"("code":"redo")"), 1u);
  EXPECT_TRUE(r.sent(R"("ph":6,"n":53,"wheel":3,"w":[9.5,9.5,10],)"));
}

TEST(Defer, AfterADeferredPositionTheLocatingReadingsStartFromTheMiddle) {
  // The failed position gave no contact points to start before.
  BackoffRig r;
  r.set(Key::ReadDefer, 1);
  r.toMapping();
  (void)r.readPosition(10000, 20000);
  while (r.proc.step().kind == ProcStep::Kind::GoToNumber) {
    r.proc.moveDone();
  }
  r.proc.readingDone({false, false, "no_contact", 0, ++r.seq});
  ASSERT_TRUE(r.sent(R"("code":"deferred")"));
  const std::vector<ProcStep> readings = r.readPosition(10000, 20000);
  ASSERT_EQ(readings.size(), 8u);
  EXPECT_EQ(readings[0].travelMnum, -10000);  // from the middle, 15, to 5
  EXPECT_EQ(readings[4].travelMnum, 10000);   // from 15 to 25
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
    const size_t lines = rig.link.lines.size();
    rig.proc.readingDone(
        {true, true, "ok", static_cast<int32_t>(lround(cp * 3600)), ++seq});
    // The position's last reading: keeps where the readings left the wheels
    // next to the position line.
    for (size_t i = lines; i < rig.link.lines.size(); ++i) {
      if (rig.link.lines[i].find(R"("code":"position")") != std::string::npos) {
        positions.push_back({rig.link.lines[i],
                             {wheelAfterReading[0], wheelAfterReading[1],
                              wheelAfterReading[2]}});
      }
    }
  }
  void watch(const ProcStep& st) {
    const int64_t travel = st.travelMnum < 0 ? -st.travelMnum : st.travelMnum;
    // Longer than a turn: the six turns of the wheel count, not a Final turn.
    const bool count = travel > kFull;
    double& peak = count ? countPeakMnm : watchPeakMnm;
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
    if (count) {
      countCarried = lock.carriedWheels();
    }
    rig.proc.watchDone(seq);
  }
  // Runs the procedure to its end, or until a line that holds `until` has
  // been sent. False: it held, or did not end.
  bool run(const char* until = nullptr) {
    for (int i = 0; i < 20000; ++i) {
      if (until != nullptr && rig.sent(until)) {
        return true;
      }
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
  int countCarried = 0;     // wheels the cam carried when those turns ended
  double goPeakMnm = 0;
  double wheelAfterReading[3] = {};  // where the last reading left the wheels
  // Every position line with the wheels as its readings left them.
  struct Position {
    std::string line;
    double wheel[3];
  };
  std::vector<Position> positions;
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
  EXPECT_TRUE(b.rig.sent(R"("n":[10,20,30],"opened":false,"peak_unm":)"));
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
  ASSERT_TRUE(b.run(R"("code":"position")"));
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
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[35,80,0],"opened":false,"peak_unm":)"));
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

TEST(WheelPack, BothPassesOfLastNumbersAreTriedWhenNoneOpens) {
  Bench b;
  b.rig.proc.start();
  b.rig.proc.know(1, 36000);
  b.rig.proc.know(2, 20000);  // not this lock's second number
  ASSERT_TRUE(b.run());
  EXPECT_FALSE(b.rig.proc.opened());
  EXPECT_EQ(b.trials(), 80);
  // The first pass ends at 97.5; the second starts at 1.25 and ends at 98.75.
  EXPECT_TRUE(b.rig.sent(R"("n":[36,20,97.5],"opened":false,"peak_unm":)"));
  EXPECT_TRUE(b.rig.sent(R"("n":[36,20,1.25],"opened":false,"peak_unm":)"));
  EXPECT_TRUE(b.rig.sent(R"("n":[36,20,98.75],"opened":false,"peak_unm":)"));
}

TEST(WheelPack, ATightLockMissedByTheFirstPassOpensInTheSecond) {
  // Dialing tolerance +-0.75, the tight end of Blaze's range (p. 5), and the
  // last gate at 54: 1.5 from 52.5 and 1 from 55, so no number of the first
  // pass opens it. 53.75 of the second pass is 0.25 from it: the 62nd trial
  // (40 + 22).
  sim::LockModelParams p;
  p.toleranceNum = 0.75;
  p.wheels[2].gateNum = 54.0;
  Bench b(p);
  b.rig.proc.start();
  b.rig.proc.know(1, 35000);
  b.rig.proc.know(2, 80000);
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_EQ(b.trials(), 62);
  EXPECT_TRUE(b.rig.sent(R"("n":[35,80,52.5],"opened":false,"peak_unm":)"));
  EXPECT_TRUE(b.rig.sent(R"("n":[35,80,55],"opened":false,"peak_unm":)"));
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[35,80,53.75],"opened":true)"));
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
  EXPECT_EQ(b.countCarried, 3);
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

// ---------------------------------------- mapping and narrowing on the model

// The line that ends the first Narrowing, with the gate number.
constexpr char kNarrowed[] = R"("ph":5,"n")";

TEST(WheelPack, MappingAndNarrowingFindTheGateOfTheWheelTheFenceRestsOn) {
  // The model's fence rests on wheel 3, the highest, whose gate is at 53.
  // With that gate under the fence the nose sits lower in the drive cam and
  // the contact region is 0.75 of a number narrower: 6.25 against 7.
  Bench b;
  b.rig.proc.start();
  ASSERT_TRUE(b.run(kNarrowed));
  // The Mapping reads every 2.5: 52.5 and 55 are both within the gate.
  EXPECT_EQ(
      b.rig.last("\"ph\":4,\"n\""),
      R"({"t":"evt","code":"low_point","s":25082,"ph":4,"n":53.75,"w":6.25,"high":7})");
  EXPECT_EQ(
      b.rig.last("\"ph\":5,\"n\""),
      R"({"t":"evt","code":"low_point","s":25104,"ph":5,"n":53,"w":6.25,"high":7})");
  int32_t gate = 0;
  ASSERT_TRUE(b.rig.proc.gate(gate));
  EXPECT_EQ(gate, 53000);
  // One position of phase 2, forty of Mapping and eleven of Narrowing.
  EXPECT_EQ(b.positions.size(), 52U);
  EXPECT_LT(b.goPeakMnm, 160.0);
}

TEST(WheelPack, TheReadingsLeaveEveryWheelWhereThePositionPutIt) {
  // Design change 3: a reading that travels over the last wheel's number
  // would carry that wheel along. Every position line names where the
  // wheels were dialed; the model says where the readings left them.
  Bench b;
  b.rig.proc.start();
  ASSERT_TRUE(b.run(kNarrowed));
  int outOfTheWay = 0;
  for (size_t i = 1; i < b.positions.size(); ++i) {  // 0 is phase 2
    JsonDocument d;
    ASSERT_EQ(deserializeJson(d, b.positions[i].line),
              DeserializationError::Ok);
    for (int k = 0; k < 3; ++k) {
      EXPECT_NEAR(b.positions[i].wheel[k], d["n"][k].as<double>(), 0.01)
          << b.positions[i].line;
    }
    outOfTheWay += d["n"][2].as<double>() != d["pos"].as<double>() ? 1 : 0;
  }
  // The bench's region is set as 3 to 15; with the pickup tolerance of 2
  // numbers the last wheel is moved for 1 to 17: 6 positions of the Mapping
  // (2.5 to 15) and none of the Narrowing's 48 to 58.
  EXPECT_EQ(outOfTheWay, 6);
  EXPECT_TRUE(b.rig.sent(R"("ph":4,"pos":7.5,"n":[7.5,7.5,59],)"));
}

TEST(WheelPack, WithOneGateKnownTheNextWheelsGateIsFound) {
  // Wheel 3 stays on its gate at 53 (Blaze p. 29) and the fence rests on
  // wheel 2, whose gate is at 80.
  Bench b;
  b.rig.proc.start();
  b.rig.proc.know(3, 53000);
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(
      b.rig.sent(R"("ph":4,"pos":80,"n":[80,80,53],"left":6,"right":11.5})"));
  EXPECT_TRUE(b.rig.sent(R"("ph":4,"n":80,"w":5.5,"high":6.25})"));
  EXPECT_TRUE(b.rig.sent(R"("ph":5,"n":80,"w":5.5,"high":6.25})"));
  int32_t gate = 0;
  ASSERT_TRUE(b.rig.proc.gate(gate));
  EXPECT_EQ(gate, 80000);
}

TEST(WheelPack, TheGateIsFoundOnOtherLocks) {
  // A lock that opens toward higher numbers, and one with fixed flys.
  sim::LockModelParams up;
  up.openDir = 1;
  Bench a(up);
  a.rig.set(Key::OpenUp, 1);
  a.rig.proc.start();
  ASSERT_TRUE(a.run(kNarrowed));
  int32_t gate = 0;
  ASSERT_TRUE(a.rig.proc.gate(gate));
  EXPECT_EQ(gate, 53000);

  sim::LockModelParams fixed;
  fixed.flyOffsetNum = 10.0;
  Bench f(fixed);
  f.rig.proc.start();
  ASSERT_TRUE(f.run(kNarrowed));
  ASSERT_TRUE(f.rig.proc.gate(gate));
  EXPECT_EQ(gate, 53000);

  // Four wheels, the fourth the highest with its gate at 20.
  sim::LockModelParams four;
  four.wheelCount = 4;
  four.wheels[3] = {20.0, 7.0, 40.0, 0.0};
  Bench w(four);
  w.rig.proc.start();
  ASSERT_TRUE(w.run(kNarrowed));
  ASSERT_TRUE(w.rig.proc.gate(gate));
  EXPECT_EQ(gate, 20000);
  EXPECT_TRUE(w.rig.sent(R"("ph":4,"pos":20,"n":[20,20,20,20],)"));
}

// ------------------------------------------- wheel identification on the model

TEST(WheelPack, ARunFindsTheWholeCombinationAndOpens) {
  // The model: 35-80-53, the fence on wheel 3 (6.5), then wheel 2 (5.75),
  // then wheel 1 (5). Phase 6 finds 53 on wheel 3; phase 7 maps again with
  // wheel 3 on 53 and finds 80 on wheel 2; phase 8 tries wheel 1 at every
  // 2.5 and opens at 35, the 15th trial.
  Bench b;
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_TRUE(b.lock.gatesAligned());
  EXPECT_TRUE(b.rig.sent(R"("ph":6,"n":53,"wheel":3,"w":[6.25,6.25,7],)"));
  EXPECT_TRUE(b.rig.sent(
      R"("ph":6,"n":80,"wheel":2,"w":[5.5,6.25,null],"high":6.25,)"));
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[35,80,53],"opened":true)"));
  EXPECT_EQ(b.trials(), 15);
  EXPECT_LT(b.watchPeakMnm, 300.0);
  EXPECT_LT(b.goPeakMnm, 160.0);
}

TEST(WheelPack, OtherLocksAreFoundAndOpenToo) {
  // A lock that opens toward higher numbers.
  sim::LockModelParams up;
  up.openDir = 1;
  Bench a(up);
  a.rig.set(Key::OpenUp, 1);
  a.rig.proc.start();
  ASSERT_TRUE(a.run());
  EXPECT_TRUE(a.rig.proc.opened());
  EXPECT_TRUE(a.rig.sent(R"("n":[35,80,53],"opened":true)"));

  // Four wheels, the fourth the highest with its gate at 20.
  sim::LockModelParams four;
  four.wheelCount = 4;
  four.wheels[3] = {20.0, 7.0, 40.0, 0.0};
  Bench w(four);
  w.rig.proc.start();
  ASSERT_TRUE(w.run());
  EXPECT_TRUE(w.rig.proc.opened());
  EXPECT_TRUE(w.rig.sent(R"("ph":6,"n":20,"wheel":4,)"));
  EXPECT_TRUE(w.rig.sent(R"("n":[35,80,53,20],"opened":true)"));
}

TEST(WheelPack, TheSparrowsManualsLockWithLeverOneOpens) {
  // The manual's example with lever #1, which opens on two numbers: gates
  // 82 on wheel 3 and 25 on wheel 2, contact points 31 and 41 (pp. 4-6).
  // At 25 with 82 parked both gates are under the fence, and the contact
  // points "become extremely close" (p. 6): 0.5 of a number on the model.
  // The model's readings pass there; whether a real vault's do is on-target
  // check 7. Wheel 1 does not matter, so phase 8 opens at its first trial.
  Bench b(sim::sparrowsManualExample());
  b.rig.set(Key::CrMidMnum, 36000);
  b.rig.set(Key::CrSpanMnum, 7000);
  b.rig.proc.start();
  ASSERT_TRUE(b.run());
  EXPECT_TRUE(b.rig.proc.opened());
  EXPECT_TRUE(b.rig.sent(R"("ph":6,"n":82,"wheel":3,"w":[8,8,10],)"));
  EXPECT_TRUE(b.rig.sent(R"("ph":6,"n":25,"wheel":2,"w":[0.5,8,null],)"));
  EXPECT_TRUE(b.rig.sent(R"("ph":8,"n":[0,25,82],"opened":true)"));
  EXPECT_EQ(b.trials(), 1);
}

TEST(WheelPack, OnFixedFlysAGateOnAWheelDialedTheOtherWayHolds) {
  // The open point "Fixed or movable flys": the Mapping parks every wheel
  // the same way, and a test combination dials wheel 2 the other way, which
  // on fixed flys leaves it off the number the Mapping found. Here the
  // fence rests on wheel 2 first. The tests of wheels 1 and 3 leave wheel 2
  // off its gate and read high, so two tests read high. The run holds and
  // asks; it gives no wrong number.
  sim::LockModelParams fixed;
  fixed.flyOffsetNum = 10.0;
  fixed.wheels[1].heightNum = 6.5;
  fixed.wheels[2].heightNum = 5.75;
  Bench b(fixed);
  b.rig.proc.start();
  EXPECT_FALSE(b.run());
  EXPECT_TRUE(b.rig.sent(R"("ph":5,"n":80,)"));
  EXPECT_TRUE(b.rig.sent(R"("ph":6,"n":80,"wheel":null,"w":[7,6.25,7],)"));
  const ProcStep st = b.rig.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldWheelUnclear);
}

// ------------------------------------------------- the checkpoint's block

using safecracker::ProcedureBlock;

// A second rig takes over a run from the block of the first, as the robot
// does after a power cut. The run's settings go back first (run_store.h,
// planResume), which the tests do by giving both rigs the same ones.
ProcedureBlock saved(const ProcRig& r) {
  ProcedureBlock b{};
  r.proc.save(b);
  return b;
}

TEST(Block, HoldsItsVersionAndLength) {
  ProcRig r;
  const ProcedureBlock b = saved(r);
  EXPECT_EQ(b.version, safecracker::kProcedureBlockVersion);
  EXPECT_EQ(b.len, safecracker::kProcedureBlockBytes);
  EXPECT_LE(b.len, safecracker::kProcedureBlockMax);
  EXPECT_TRUE(r.proc.accepts(b));
}

TEST(Block, AnotherVersionOrLengthIsRefused) {
  ProcRig r;
  toMapping(r);
  ProcedureBlock b = saved(r);
  ProcRig to;
  b.version = safecracker::kProcedureBlockVersion + 1;
  EXPECT_FALSE(to.proc.accepts(b));
  EXPECT_FALSE(to.proc.restore(b));
  b.version = 0;  // an empty block (checkpoint.h)
  EXPECT_FALSE(to.proc.accepts(b));
  b.version = safecracker::kProcedureBlockVersion;
  b.len = safecracker::kProcedureBlockBytes - 1;
  EXPECT_FALSE(to.proc.accepts(b));
  // Nothing was changed by the refused blocks: no run is in hand.
  EXPECT_EQ(to.proc.step().kind, ProcStep::Kind::Complete);
}

TEST(Block, AnUnfinishedPositionIsDialedAgainAndTheReadOnesAreKept) {
  // "A run resumes at the first unfinished position" (design, "Checkpoints
  // and resume").
  ProcRig r;
  toMapping(r);
  (void)r.position(10250, 19750);  // 0, the low point
  (void)r.move();                  // the Reset of 2.5
  r.good(36000);                   // and one reading of it
  const ProcedureBlock b = saved(r);
  ProcRig to;
  ASSERT_TRUE(to.proc.accepts(b));
  ASSERT_TRUE(to.proc.restore(b));
  const ProcStep st = to.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 2500);
  EXPECT_EQ(st.turns, 4);
  for (int i = 1; i < safecracker::kMapPositions; ++i) {
    (void)to.position(10000, 20000);
  }
  EXPECT_TRUE(to.sent(R"("code":"low_point","s":)" + std::to_string(to.seq) +
                      R"(,"ph":4,"n":0,"w":9.5,"high":10})"));
  EXPECT_FALSE(to.sent(R"("ph":4,"pos":0,)"));
}

TEST(Block, TheContactRegionAndTheWheelCountComeBack) {
  ProcRig r;
  toMapping(r);
  const ProcedureBlock b = saved(r);
  ProcRig to;
  ASSERT_TRUE(to.proc.restore(b));
  EXPECT_EQ(to.proc.wheels(), 3);
  // The reading of the left contact point travels from the middle, 15, to
  // the edge of the region the first rig measured.
  ProcRig same;
  toMapping(same);
  (void)to.move();
  (void)same.move();
  to.toMiddle();
  same.toMiddle();
  EXPECT_EQ(to.proc.step().travelMnum, same.proc.step().travelMnum);
}

TEST(Block, TheListOfTrialCombinationsComesBack) {
  ProcRig r;
  r.trial(10000, 20000, 30000);
  r.trial(40000, 50000, 60000);
  r.proc.start();
  while (r.proc.step().kind == ProcStep::Kind::GoToNumber) {
    r.proc.moveDone();
  }
  r.watch(-1);
  ASSERT_TRUE(r.sent(R"("n":[10,20,30],"opened":false,)"));
  const ProcedureBlock b = saved(r);
  ProcRig to;
  ASSERT_TRUE(to.proc.restore(b));
  EXPECT_EQ(to.proc.trialCount(), 2);
  const ProcStep st = to.move();
  EXPECT_EQ(st.mnum, 40000);
  EXPECT_EQ(st.turns, 4);
}

TEST(Block, ATrialCombinationThatWasNotFinishedIsDialedFromItsReset) {
  ProcRig r;
  r.trial(10000, 20000, 30000);
  r.proc.start();
  (void)r.move();
  (void)r.move();
  const ProcedureBlock b = saved(r);
  ProcRig to;
  ASSERT_TRUE(to.proc.restore(b));
  const ProcStep st = to.move();
  EXPECT_EQ(st.mnum, 10000);
  EXPECT_EQ(st.turns, 4);
}

TEST(Block, AHoldIsAskedForAgain) {
  // A power cut does not answer the question the robot was holding for.
  ProcRig r;
  toMapping(r);
  (void)r.position(10000, 20000);
  (void)r.move();
  r.rejected(false);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  const ProcedureBlock b = saved(r);
  ProcRig to;
  ASSERT_TRUE(to.proc.restore(b));
  ProcStep st = to.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldReadingRejected);
  to.proc.resume();
  st = to.move();
  EXPECT_EQ(st.mnum, 2500);
  EXPECT_EQ(st.turns, 4);
}

TEST(Block, ASlipIsNotAskedForAgainAndThePhaseStartsOver) {
  // Phase 2 and the Mapping at 10 and 20 set the slip check's reference.
  // Three Narrowing positions later both contact points read a whole
  // number higher: the dial slipped (slip_check.h).
  ProcRig r;
  toMapping(r);
  r.mapWithLowAt(21);
  for (int i = 0; i < 3; ++i) {
    const bool low = i >= 3;
    (void)r.position(low ? 10250 : 10000, low ? 19750 : 20000);
  }
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
  (void)r.position(11000, 21000);
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(st.why, safecracker::kHoldDialSlip);
  EXPECT_TRUE(r.sent(R"("code":"dial_slip","s":)"));
  EXPECT_TRUE(
      r.sent(R"("ph":5,"pos":51,"at":44,"shift":1,"d":[1,1],"ref":[10,20])"));
  // The Narrowing starts again from its first number, 48: the positions
  // since the slip may lie in the wrong place.
  r.proc.resume();
  st = r.move();
  EXPECT_EQ(st.mnum, 48000);
  // A power cut in the hold: the block holds no hold, and the Narrowing
  // starts over too, after the Set zero that the lost dial position asks
  // for.
  ProcRig again;
  toMapping(again);
  again.mapWithLowAt(21);
  (void)again.position(11000, 21000);
  ASSERT_EQ(again.proc.step().kind, ProcStep::Kind::Hold);
  const ProcedureBlock b = saved(again);
  EXPECT_EQ(b.bytes[3], safecracker::kProcedureHoldNone);
  ProcRig to;
  ASSERT_TRUE(to.proc.restore(b));
  st = to.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
  EXPECT_EQ(st.mnum, 48000);
}

TEST(Block, TheWheelCountHoldStillOffersBothCounts) {
  ProcRig r;
  r.set(Key::CountWheels, 0);
  throughTheRegion(r);
  (void)r.move();
  const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
  r.countTurns(mnm);
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
  const ProcedureBlock b = saved(r);
  ProcRig to;
  to.set(Key::CountWheels, 0);
  ASSERT_TRUE(to.proc.restore(b));
  ASSERT_EQ(to.proc.step().kind, ProcStep::Kind::Hold);
  EXPECT_STREQ(to.proc.step().why, safecracker::kHoldWheelCount);
  EXPECT_FALSE(to.proc.chooseCount(2, 9000));
  EXPECT_TRUE(to.proc.chooseCount(4, 9001));
  EXPECT_TRUE(
      to.sent(R"("code":"wheel_count","s":9001,"n":4,"meas":4,"at":65,)"));
  EXPECT_TRUE(to.sent(R"("unm":[30000,70000,110000,150000,190000,190000])"));
  to.proc.resume();
  EXPECT_EQ(to.move().turns, 5);  // a Reset of a four-wheel lock
}

TEST(Block, DeferredPositionsAreStillReadAgain) {
  // "Deferred positions must survive a power cut: the checkpoint keeps
  // their list, so a resume still redoes them" (dashboard design document,
  // "When a reading fails").
  DeferRig r;
  r.read(3);
  r.fail();  // 7.5
  r.read(2);
  const ProcedureBlock b = saved(r);
  ProcRig to;
  to.set(Key::ReadDefer, 1);
  ASSERT_TRUE(to.proc.restore(b));
  EXPECT_EQ(to.proc.step().mnum, 15000);
  for (int i = 6; i < safecracker::kMapPositions; ++i) {
    (void)to.position(10000, 20000);
  }
  EXPECT_NE(to.last(R"("code":"redo")").find(R"("ph":4,"n":1})"),
            std::string::npos);
  EXPECT_EQ(to.proc.step().mnum, 7500);
  (void)to.position(10250, 19750);
  EXPECT_TRUE(to.sent(R"("ph":4,"pos":7.5,"ok":true,"n":0})"));
  EXPECT_TRUE(to.sent(R"("ph":4,"n":7.5,"w":9.5,"high":10})"));
}

TEST(Block, ADeferredPositionBeingReadAgainIsTakenUpThere) {
  DeferRig r;
  r.fail();  // 0
  r.read(4);
  r.fail();  // 12.5
  r.read(34);
  ASSERT_TRUE(r.sent(R"("code":"redo")"));
  r.read();  // 0 again
  const ProcedureBlock b = saved(r);
  ProcRig to;
  to.set(Key::ReadDefer, 1);
  ASSERT_TRUE(to.proc.restore(b));
  EXPECT_EQ(to.proc.step().mnum, 12500);
  (void)to.position(10250, 19750);
  EXPECT_TRUE(to.sent(R"("ph":4,"pos":12.5,"ok":true,"n":0})"));
  EXPECT_FALSE(to.sent(R"("code":"redo")"));  // it was sent before the cut
  EXPECT_TRUE(to.sent(R"("ph":4,"n":12.5,)"));
}

TEST(Block, ANumberOffTheDialIsRefusedByRestore) {
  // accepts() runs before the run's settings are back and cannot know the
  // dial; restore() can.
  ProcRig r;
  toMapping(r);
  const ProcedureBlock b = saved(r);  // contact points at 10 and 20
  ProcRig to;
  to.set(Key::Graduations, 15);
  EXPECT_TRUE(to.proc.accepts(b));
  EXPECT_FALSE(to.proc.restore(b));
  EXPECT_EQ(to.proc.step().kind, ProcStep::Kind::Complete);
}

// One simulated run with a wrong trial combination first, and a snapshot
// of the procedure's block, the lock and the dial at chosen save points.
struct Snapshot {
  ProcedureBlock block;
  sim::LockModel lock;
  int64_t at;
  uint32_t seq;
  size_t lines;
};

size_t savePoints(const ProcRig& r) {
  size_t n = 0;
  for (const std::string& line : r.link.lines) {
    n += line.find(R"("code":"position")") != std::string::npos ||
                 line.find(R"("code":"trial")") != std::string::npos ||
                 line.find(R"("code":"wheel_count")") != std::string::npos
             ? 1
             : 0;
  }
  return n;
}

TEST(Block, ARunRestoredAtASavePointGoesOnAsTheRunItCameFrom) {
  // The robot saves "after each position, while the motor is stopped"
  // (design, "Checkpoints and resume"). A run taken up from such a save
  // sends the same lines to its end as the run that was not interrupted.
  Bench a;
  a.rig.trial(10000, 20000, 30000);
  a.rig.proc.start();
  std::vector<Snapshot> shots;
  size_t points = 0;
  for (int i = 0; i < 20000; ++i) {
    const ProcStep st = a.rig.proc.step();
    if (st.kind == ProcStep::Kind::Complete) {
      break;
    }
    ASSERT_NE(st.kind, ProcStep::Kind::Hold);
    if (st.kind == ProcStep::Kind::GoToNumber) {
      a.goTo(st);
    } else if (st.kind == ProcStep::Kind::Reading) {
      a.reading(st);
    } else {
      a.watch(st);
    }
    const size_t now = savePoints(a.rig);
    // The first save points, which are the trial combination, the contact
    // region and the wheel count, and then every seventh.
    if (now != points && (now <= 4 || now % 7 == 0)) {
      shots.push_back(
          {saved(a.rig), a.lock, a.at, a.seq, a.rig.link.lines.size()});
    }
    points = now;
  }
  ASSERT_TRUE(a.rig.proc.opened());
  ASSERT_GE(shots.size(), 15u);
  for (const Snapshot& shot : shots) {
    Bench b;
    b.lock = shot.lock;
    b.at = shot.at;
    b.seq = shot.seq;
    ASSERT_TRUE(b.rig.proc.accepts(shot.block));
    ASSERT_TRUE(b.rig.proc.restore(shot.block));
    ASSERT_TRUE(b.run()) << "from line " << shot.lines;
    EXPECT_TRUE(b.rig.proc.opened());
    const std::vector<std::string> rest(a.rig.link.lines.begin() + shot.lines,
                                        a.rig.link.lines.end());
    EXPECT_EQ(b.rig.link.lines, rest) << "from line " << shot.lines;
  }
}

TEST(Block, ADamagedBlockIsRefusedOrLeavesAProcedureThatRuns) {
  // The block is stored data: "a copy that passes its CRC but holds an
  // impossible value counts as damaged" and is "checked and never asserted"
  // (run storage note). Blocks from six places of a run get one to three
  // bytes changed. Each is refused, or restored and run on with scripted
  // readings without a failed assertion.
  std::vector<ProcedureBlock> blocks;
  {
    ProcRig r;
    r.trial(10000, 20000, 30000);
    r.proc.start();
    blocks.push_back(saved(r));  // trial combinations
  }
  {
    ProcRig r;
    toMapping(r);
    blocks.push_back(saved(r));  // Mapping
  }
  {
    DeferRig r;
    r.fail();
    r.read(39);
    blocks.push_back(saved(r));  // Mapping, reading a deferred position
  }
  {
    ProcRig r;
    toWheelId(r);
    blocks.push_back(saved(r));  // Wheel identification
    test(r, false);
    test(r, false);
    test(r, true);
    blocks.push_back(saved(r));  // the next Mapping, wheel 3 known
  }
  {
    ProcRig r;
    r.set(Key::CountWheels, 0);
    throughTheRegion(r);
    (void)r.move();
    const int mnm[safecracker::kCountTurns] = {30, 70, 110, 150, 190, 190};
    r.countTurns(mnm);
    blocks.push_back(saved(r));  // the wheel count hold
  }
  uint32_t rnd = 12345;
  const auto next = [&rnd]() {
    rnd = rnd * 1664525u + 1013904223u;  // Numerical Recipes' generator
    return rnd >> 8;
  };
  int refused = 0;
  int ran = 0;
  for (const ProcedureBlock& good : blocks) {
    for (int i = 0; i < 1500; ++i) {
      ProcedureBlock b = good;
      const int changes = 1 + static_cast<int>(next() % 3);
      for (int c = 0; c < changes; ++c) {
        b.bytes[next() % b.len] = static_cast<uint8_t>(next());
      }
      ProcRig to;
      to.link.wireLines = false;
      to.set(Key::ReadDefer, 1);
      if (!to.proc.accepts(b) || !to.proc.restore(b)) {
        ++refused;
        continue;
      }
      ++ran;
      for (int k = 0; k < 400; ++k) {
        const ProcStep st = to.proc.step();
        if (st.kind == ProcStep::Kind::Complete) {
          break;
        }
        if (st.kind == ProcStep::Kind::GoToNumber) {
          to.proc.moveDone();
        } else if (st.kind == ProcStep::Kind::Reading) {
          to.proc.readingDone(
              {true, true, "ok", (st.side == 0 ? 36000 : 72000), ++to.seq});
        } else if (st.kind == ProcStep::Kind::Hold) {
          to.proc.resume();
        } else if (st.travelMnum > kFull || st.travelMnum < -kFull) {
          const int mnm[safecracker::kCountTurns] = {30,  70,  110,
                                                     150, 150, 150};
          to.countTurns(mnm);
        } else {
          to.watch(-1);
        }
      }
    }
  }
  EXPECT_GT(refused, 1000);
  EXPECT_GT(ran, 1000);
}

}  // namespace
