// The procedure's sequencer, tested with scripted readings: no motor, no
// clock and no simulated lock (procedure.h).
#include "safecracker/procedure.h"

#include <gtest/gtest.h>

#include <string>

#include "sim.h"

namespace {

using safecracker::Key;
using safecracker::ProcStep;

// A dial with 100 graduations whose zero is at angle 0: 3.6 degrees a number.
class Dial : public safecracker::DialUnits {
 public:
  int32_t mdegToMnum(int32_t mdeg) const override {
    return static_cast<int32_t>(static_cast<int64_t>(mdeg) * 100 / 360);
  }
};

struct ProcRig {
  ProcRig() {
    EXPECT_EQ(settings.set(Key::CrMidMnum, 15000), safecracker::Status::Ok);
    EXPECT_EQ(settings.set(Key::CrSpanMnum, 10000), safecracker::Status::Ok);
    EXPECT_EQ(settings.set(Key::ReadingsPerPoint, 3), safecracker::Status::Ok);
    proc.start();
  }
  // Carries out the GoToNumber step that every reading starts with.
  void toMiddle() {
    const ProcStep st = proc.step();
    ASSERT_EQ(st.kind, ProcStep::Kind::GoToNumber);
    EXPECT_EQ(st.mnum, 15000);
    proc.moveDone();
  }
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
  safecracker::Procedure proc{settings, out, dial};
  uint32_t seq = 0;
};

TEST(Procedure, EachReadingStartsFromTheMiddleAndTurnsTowardItsSide) {
  ProcRig r;
  r.toMiddle();
  ProcStep st = r.proc.step();
  ASSERT_EQ(st.kind, ProcStep::Kind::Reading);
  EXPECT_EQ(st.side, 0);
  EXPECT_EQ(st.travelMnum, -10000);  // left: toward lower numbers
  r.proc.readingDone({true, true, "ok", 36000, 1});
  // The next reading starts from the middle again.
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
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
  r.good(36000);  // dial number 10
  r.good(39600);  // 11, an outlier the median leaves out
  r.good(36360);  // 10.1
  r.good(72000);  // 20
  r.good(72360);  // 20.1
  r.good(71640);  // 19.9
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Complete);
  EXPECT_TRUE(r.sent(R"("code":"position")"));
  EXPECT_TRUE(r.sent(R"("pos":15,"left":10.1,"right":20)"));
}

TEST(Procedure, ARejectedFitIsRepeatedThreeTimesBeforeTheHold) {
  ProcRig r;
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
  r.rejected(false);
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::Hold);
}

TEST(Procedure, AfterAHoldTheSameReadingIsTakenAgain) {
  ProcRig r;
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

TEST(Procedure, AHoldDuringAMoveStartsThatMoveAgain) {
  ProcRig r;
  r.toMiddle();
  ASSERT_EQ(r.proc.step().kind, ProcStep::Kind::Reading);
  r.proc.resume();  // the host held the run during the reading
  EXPECT_EQ(r.proc.step().kind, ProcStep::Kind::GoToNumber);
}

}  // namespace
