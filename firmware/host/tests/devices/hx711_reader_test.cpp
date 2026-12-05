// The Load cell task's read sequence against a simulated HX711 and a
// simulated data-ready interrupt (docs/firmware-architecture.md, "Reading
// the load cell amplifier", steps 2 to 6).
#include "safecracker/devices/hx711_reader.h"

#include <gtest/gtest.h>

#include <functional>
#include <vector>

#include "sim_hx711.h"

namespace {

using safecracker::Hx711;
using safecracker::Hx711Reader;
using safecracker::Status;

// The pin interrupt and the task's wait. An edge is reported only while
// the interrupt is on, and the report turns it off, as the robot's
// interrupt handler does. Turning it on forgets what came before, as
// ESP-IDF's gpio_hal_intr_enable_on_core() does.
class SimReady : public safecracker::Hx711Ready {
 public:
  explicit SimReady(sim::SimHx711& chip) : chip_(chip) {}

  // The chip finishes a conversion at time t: DOUT falls.
  void convert(uint32_t raw, int64_t t) {
    const bool fell = chip_.doutHigh();
    chip_.convert(raw);
    if (fell && on) {
      reported = true;
      reportedUs = t;
      on = false;
    }
  }

  bool takeEdge(bool wait, int64_t& tUs) override {
    if (wait) {
      ++waits;
      if (duringWait) {
        std::function<void()> f;
        f.swap(duringWait);
        f();
      }
    }
    const bool had = reported;
    if (had) {
      reported = false;
      tUs = reportedUs;
    }
    if (wait && afterWait) {
      std::function<void()> f;
      f.swap(afterWait);
      f();
    }
    return had;
  }
  void interruptOff() override { on = false; }
  void interruptOn() override {
    // A read with the interrupt on would report its own data bits.
    readsWithInterruptOn += on ? 1 : 0;
    if (beforeOn) {
      std::function<void()> f;
      f.swap(beforeOn);
      f();
    }
    reported = false;
    on = true;
    if (afterOn) {
      std::function<void()> f;
      f.swap(afterOn);
      f();
    }
  }
  int64_t nowUs() override { return chip_.now; }

  bool on = true;
  bool reported = false;
  int64_t reportedUs = 0;
  int waits = 0;
  int readsWithInterruptOn = 0;
  // Each runs once, at the named moment of the next call.
  std::function<void()> duringWait;
  std::function<void()> afterWait;  // after the wait has given up
  std::function<void()> beforeOn;
  std::function<void()> afterOn;

 private:
  sim::SimHx711& chip_;
};

struct Got {
  int64_t tUs;
  Status st;
  int32_t counts;
  bool late;
};

class Sink : public safecracker::Hx711Sink {
 public:
  void onLoadCell(int64_t tUs, Status st, int32_t counts, bool late) override {
    got.push_back({tUs, st, counts, late});
  }
  std::vector<Got> got;
};

struct Rig {
  sim::SimHx711 chip;
  Hx711 adc{chip};
  SimReady ready{chip};
  Sink sink;
  Hx711Reader reader{adc, ready, sink};

  Rig() {
    // Past the 50 ms settling time after the restart.
    adc.restart();
    chip.now = safecracker::hx711::kSettlingUs;
  }
  // The interrupt is on, or a sample waits that the next pass reads
  // without it.
  bool nothingCanBeLost() { return ready.on || ready.reported || waitsLow(); }
  bool waitsLow() { return !chip.doutHigh(); }
};

TEST(Hx711Reader, AnEdgeGivesOneSampleWithTheTimeOfTheEdge) {
  Rig r;
  r.ready.duringWait = [&] { r.ready.convert(0x000123, 60000); };
  r.chip.now = 60040;  // the task runs 40 us after the edge
  EXPECT_EQ(r.reader.pass(), 1);
  ASSERT_EQ(r.sink.got.size(), 1u);
  EXPECT_EQ(r.sink.got[0].tUs, 60000);
  EXPECT_EQ(r.sink.got[0].st, Status::Ok);
  EXPECT_EQ(r.sink.got[0].counts, 0x123);
  EXPECT_FALSE(r.sink.got[0].late);
  EXPECT_EQ(r.chip.pulses, 25);
  EXPECT_TRUE(r.ready.on);
}

TEST(Hx711Reader, WithNoSampleAPassReadsNothing) {
  Rig r;
  EXPECT_EQ(r.reader.pass(), 0);
  EXPECT_EQ(r.chip.pulses, 0);
  EXPECT_TRUE(r.sink.got.empty());
  EXPECT_TRUE(r.ready.on);
  EXPECT_EQ(r.ready.waits, 1);
}

// No HX711 connected: the pull-up holds DOUT high.
TEST(Hx711Reader, DoutHeldHighNeverReads) {
  Rig r;
  r.chip.stuckHigh = true;
  for (int i = 0; i < 100; ++i) {
    EXPECT_EQ(r.reader.pass(), 0);
  }
  EXPECT_EQ(r.chip.pulses, 0);
  EXPECT_TRUE(r.sink.got.empty());
}

// Step 5: the next sample became ready during the read, while the
// interrupt was off. The first sample is bad (step 6, second check), and
// the second is read at once with the time of its read.
TEST(Hx711Reader, ASampleThatBecameReadyDuringTheReadIsReadAtOnceAndLate) {
  Rig r;
  r.ready.duringWait = [&] { r.ready.convert(0x000111, 60000); };
  r.ready.beforeOn = [&] {
    r.ready.convert(0x000222, 72500);
    r.chip.now = 72600;
  };
  EXPECT_EQ(r.reader.pass(), 2);
  ASSERT_EQ(r.sink.got.size(), 2u);
  EXPECT_EQ(r.sink.got[0].tUs, 60000);
  EXPECT_EQ(r.sink.got[0].st, Status::Timeout);
  EXPECT_EQ(r.sink.got[0].counts, 0x111);
  EXPECT_FALSE(r.sink.got[0].late);
  EXPECT_EQ(r.sink.got[1].tUs, 72600);
  EXPECT_EQ(r.sink.got[1].st, Status::Ok);
  EXPECT_EQ(r.sink.got[1].counts, 0x222);
  EXPECT_TRUE(r.sink.got[1].late);
  EXPECT_TRUE(r.ready.on);
}

// The next sample became ready just after the interrupt was back on: its
// edge is reported, so the first sample is good and the second has the
// time of its edge.
TEST(Hx711Reader, AnEdgeAfterTheInterruptIsBackOnKeepsBothSamplesGood) {
  Rig r;
  r.ready.duringWait = [&] { r.ready.convert(0x000111, 60000); };
  r.ready.afterOn = [&] { r.ready.convert(0x000222, 72500); };
  EXPECT_EQ(r.reader.pass(), 2);
  ASSERT_EQ(r.sink.got.size(), 2u);
  EXPECT_EQ(r.sink.got[0].st, Status::Ok);
  EXPECT_EQ(r.sink.got[1].tUs, 72500);
  EXPECT_EQ(r.sink.got[1].st, Status::Ok);
  EXPECT_FALSE(r.sink.got[1].late);
  EXPECT_TRUE(r.ready.on);
}

// A sample that was ready before the interrupt was first on, or whose edge
// was lost: the pass finds DOUT low after its wait.
TEST(Hx711Reader, ASampleWithNoEdgeIsReadAfterTheWaitAndLate) {
  Rig r;
  r.ready.on = false;
  r.ready.convert(0x000333, 60000);  // not reported
  r.ready.on = true;
  r.chip.now = 61000;
  EXPECT_EQ(r.reader.pass(), 1);
  ASSERT_EQ(r.sink.got.size(), 1u);
  EXPECT_EQ(r.sink.got[0].tUs, 61000);
  EXPECT_EQ(r.sink.got[0].st, Status::Ok);
  EXPECT_TRUE(r.sink.got[0].late);
  EXPECT_TRUE(r.ready.on);
  EXPECT_EQ(r.ready.readsWithInterruptOn, 0);
}

// The edge comes just after the wait gave up: the pass finds DOUT low, and
// then finds the edge's report, so the sample keeps the time of its edge.
TEST(Hx711Reader, AnEdgeJustAfterTheWaitKeepsItsTime) {
  Rig r;
  r.ready.afterWait = [&] { r.ready.convert(0x000666, 60000); };
  r.chip.now = 60005;
  EXPECT_EQ(r.reader.pass(), 1);
  ASSERT_EQ(r.sink.got.size(), 1u);
  EXPECT_EQ(r.sink.got[0].tUs, 60000);
  EXPECT_EQ(r.sink.got[0].st, Status::Ok);
  EXPECT_FALSE(r.sink.got[0].late);
  EXPECT_EQ(r.ready.readsWithInterruptOn, 0);
}

// DOUT shorted to ground: every read is bad, and a pass makes no more than
// kMaxReadsPerPass of them, so the task cannot take the processor.
TEST(Hx711Reader, DoutHeldLowIsReadAtMostTwiceAPassAndEveryReadIsBad) {
  Rig r;
  r.chip.stuckLow = true;
  for (int i = 1; i <= 5; ++i) {
    EXPECT_EQ(r.reader.pass(), Hx711Reader::kMaxReadsPerPass);
    EXPECT_EQ(r.chip.pulses, i * Hx711Reader::kMaxReadsPerPass * 25);
  }
  ASSERT_EQ(r.sink.got.size(), 10u);
  for (const Got& g : r.sink.got) {
    EXPECT_EQ(g.st, Status::Invalid);
    EXPECT_TRUE(g.late);
  }
  // Only the first pass waited: a sample was waiting at every later one.
  EXPECT_EQ(r.ready.waits, 1);
}

// An edge with DOUT high again by the time the task runs (noise on the
// pin): nothing is clocked out and the interrupt goes back on.
TEST(Hx711Reader, AnEdgeWithNoSampleBehindItSendsNoPulse) {
  Rig r;
  r.ready.reported = true;
  r.ready.reportedUs = 60000;
  r.ready.on = false;
  EXPECT_EQ(r.reader.pass(), 1);
  EXPECT_EQ(r.chip.pulses, 0);
  EXPECT_TRUE(r.sink.got.empty());
  EXPECT_TRUE(r.ready.on);
}

TEST(Hx711Reader, SamplesInsideTheSettlingTimeAreReadButNotPassedOn) {
  Rig r;
  r.adc.restart();  // at 50 ms
  r.ready.duringWait = [&] { r.ready.convert(0x000444, 62500); };
  EXPECT_EQ(r.reader.pass(), 1);
  EXPECT_EQ(r.chip.pulses, 25);  // read, so that DOUT goes high again
  EXPECT_TRUE(r.sink.got.empty());
  r.chip.now = 2 * safecracker::hx711::kSettlingUs;
  r.ready.duringWait = [&] { r.ready.convert(0x000555, 100000); };
  EXPECT_EQ(r.reader.pass(), 1);
  ASSERT_EQ(r.sink.got.size(), 1u);
  EXPECT_EQ(r.sink.got[0].counts, 0x555);
}

// The values the driver marks bad stay bad on their way through.
TEST(Hx711Reader, ASaturatedSampleIsPassedOnAsBad) {
  Rig r;
  r.ready.duringWait = [&] { r.ready.convert(0x7FFFFF, 60000); };
  EXPECT_EQ(r.reader.pass(), 1);
  ASSERT_EQ(r.sink.got.size(), 1u);
  EXPECT_EQ(r.sink.got[0].st, Status::Invalid);
}

// 80 samples a second for 10 s, with the read of every 50th sample held up
// past the next conversion. Every conversion that was not overwritten in
// the chip reaches the sink once, in order, and the interrupt is never
// left off with nothing waiting.
TEST(Hx711Reader, ALongRunLosesNoSampleAndNeverLeavesTheInterruptOff) {
  Rig r;
  constexpr int kSamples = 800;
  constexpr int64_t kPeriodUs = 12500;
  int made = 0;
  int64_t t = r.chip.now;
  while (made < kSamples) {
    t += kPeriodUs;
    ++made;
    const auto raw = static_cast<uint32_t>(made);
    r.chip.now = t;
    r.ready.duringWait = [&r, raw, t] { r.ready.convert(raw, t); };
    if (made % 50 == 0 && made < kSamples) {
      ++made;
      const auto next = static_cast<uint32_t>(made);
      t += kPeriodUs;
      r.ready.beforeOn = [&r, next, t] {
        r.ready.convert(next, t);
        r.chip.now = t + 100;
      };
    }
    EXPECT_GE(r.reader.pass(), 1);
    EXPECT_TRUE(r.nothingCanBeLost()) << made;
  }
  ASSERT_EQ(r.sink.got.size(), static_cast<size_t>(kSamples));
  int bad = 0;
  int late = 0;
  for (int i = 0; i < kSamples; ++i) {
    EXPECT_EQ(r.sink.got[static_cast<size_t>(i)].counts, i + 1);
    bad += r.sink.got[static_cast<size_t>(i)].st == Status::Timeout ? 1 : 0;
    late += r.sink.got[static_cast<size_t>(i)].late ? 1 : 0;
  }
  EXPECT_EQ(r.ready.readsWithInterruptOn, 0);
  EXPECT_EQ(bad, 15);   // samples 50, 100, ... 750: read too late
  EXPECT_EQ(late, 15);  // the samples after them: no edge seen
}

}  // namespace
