// One reading, tested with scripted samples (reading.h).
#include "safecracker/reading.h"

#include <gtest/gtest.h>

namespace {

safecracker::Sample at(int32_t mdeg, int32_t raw) {
  safecracker::Sample s{};
  s.angleMdeg = mdeg;
  s.raw = raw;
  return s;
}

// Feeds a free-running line at `base` counts from 0 to `contactMdeg`, then a
// rise of `slope` counts per sample. Returns the angle at which the reading
// said stop, or -1.
int32_t feed(safecracker::Reading& r, int32_t base, int32_t contactMdeg,
             int32_t slope, int32_t endMdeg) {
  int32_t raw = base;
  for (int32_t mdeg = 0; mdeg <= endMdeg; mdeg += 45) {
    if (mdeg > contactMdeg) {
      raw += slope;
    }
    if (r.sample(at(mdeg, raw))) {
      return mdeg;
    }
  }
  return -1;
}

TEST(Reading, StopsWhenTheLoadHasRisenByTheStopSettingAboveItsBaseline) {
  safecracker::Reading r;
  r.begin(500);
  EXPECT_TRUE(r.collecting());
  const int32_t stop = feed(r, 100000, 5000, 100, 20000);
  // The fifth sample past the contact point at 5 degrees: samples come
  // every 0.045 degree, at 5.040, 5.085, 5.130, 5.175 and 5.220.
  EXPECT_EQ(stop, 5220);
  EXPECT_TRUE(r.triggered());
  EXPECT_FALSE(r.collecting());
  safecracker::FitResult fit{};
  bool ok = false;
  EXPECT_STREQ(r.result(fit, ok), "ok");
  EXPECT_TRUE(ok);
  EXPECT_NEAR(fit.breakpointMdeg, 5000, 45);
}

TEST(Reading, TheBaselineIsTheFirstDegreeOfThisReadingNotAFixedValue) {
  // The same rise is found on a load that sits far from zero.
  safecracker::Reading r;
  r.begin(500);
  EXPECT_EQ(feed(r, -700000, 5000, 100, 20000), 5220);
}

TEST(Reading, NoStopBeforeTheBaselineIsKnown) {
  // A rise inside the first degree becomes part of the baseline: the torque
  // limit, not the reading, is the safety stop there.
  safecracker::Reading r;
  r.begin(500);
  EXPECT_FALSE(r.sample(at(0, 100000)));
  EXPECT_FALSE(r.sample(at(500, 190000)));
  EXPECT_FALSE(r.triggered());
}

TEST(Reading, TravelWithoutARiseIsNoContact) {
  safecracker::Reading r;
  r.begin(500);
  EXPECT_EQ(feed(r, 100000, 30000, 100, 20000), -1);
  safecracker::FitResult fit{};
  bool ok = true;
  EXPECT_STREQ(r.result(fit, ok), "no_contact");
  EXPECT_FALSE(ok);
}

TEST(Reading, MoreSamplesThanTheFitHoldsIsTooLong) {
  safecracker::Reading r;
  r.begin(500);
  int32_t mdeg = 0;
  for (size_t i = 0; i < safecracker::kFitMaxPoints + 1; ++i, mdeg += 45) {
    ASSERT_FALSE(r.sample(at(mdeg, 100000)));
  }
  ASSERT_TRUE(r.sample(at(mdeg, 100600)));
  safecracker::FitResult fit{};
  bool ok = true;
  EXPECT_STREQ(r.result(fit, ok), "too_long");
  EXPECT_FALSE(ok);
}

// ------------------------------------------- confirmation travel and shape

TEST(Reading, WithAConfirmationTravelTheMoveGoesOnPastTheStopRise) {
  safecracker::Reading r;
  r.begin(500, 500);
  // The stop rise is reached at 5.220 as before. The move goes on until the
  // dial is half a degree further: 5.760 is the first sample there.
  EXPECT_EQ(feed(r, 100000, 5000, 100, 20000), 5760);
  EXPECT_TRUE(r.triggered());
  EXPECT_FALSE(r.collecting());
}

TEST(Reading, TheConfirmationSamplesAreNotPartOfTheFit) {
  safecracker::Reading plain;
  plain.begin(500);
  (void)feed(plain, 100000, 5000, 100, 20000);
  safecracker::Reading confirmed;
  confirmed.begin(500, 500);
  (void)feed(confirmed, 100000, 5000, 100, 20000);
  safecracker::FitResult a{};
  safecracker::FitResult b{};
  bool ok = false;
  EXPECT_STREQ(plain.result(a, ok), "ok");
  EXPECT_STREQ(confirmed.result(b, ok), "ok");
  EXPECT_EQ(a.breakpointMdeg, b.breakpointMdeg);
  EXPECT_EQ(a.nRise, b.nRise);
}

TEST(Reading, TheShapeHoldsBothLinesAndTheConfirmationTravel) {
  safecracker::Reading r;
  r.begin(500, 500);
  (void)feed(r, 100000, 5000, 100, 20000);
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  bool ok = false;
  EXPECT_STREQ(r.result(fit, ok, &shape), "ok");
  EXPECT_TRUE(shape.contact);
  EXPECT_TRUE(shape.fitted);
  EXPECT_EQ(shape.baseCounts, 100000);
  EXPECT_EQ(shape.levelCounts, 100000);  // both lines at the contact point
  EXPECT_EQ(shape.slopeFree, 0);
  // 100 counts each 0.045 degree: 2222 counts per degree.
  EXPECT_EQ(shape.slopeRise, 2222);
  // 117 samples up to the stop rise at 5.220, 12 more to 5.760.
  EXPECT_EQ(shape.nFree + shape.nRise, 117);
  EXPECT_EQ(shape.nConfirm, 12);
  // The load went on up the same line.
  EXPECT_EQ(shape.confirmRmsCounts, 0);
  EXPECT_EQ(shape.residualCounts, 0);
}

TEST(Reading, ALoadThatLeavesTheRisingLineShowsInTheConfirmationTravel) {
  // A bump: past the stop rise the load falls back to the free-running
  // level, 500 counts and more below the rising line carried on.
  safecracker::Reading r;
  r.begin(500, 500);
  int32_t raw = 100000;
  bool stop = false;
  for (int32_t mdeg = 0; mdeg <= 20000 && !stop; mdeg += 45) {
    raw += mdeg > 5000 && !r.triggered() ? 100 : 0;
    stop = r.sample(at(mdeg, r.triggered() ? 100000 : raw));
  }
  ASSERT_TRUE(stop);
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  bool ok = false;
  EXPECT_STREQ(r.result(fit, ok, &shape), "ok");
  EXPECT_EQ(shape.nConfirm, 12);
  EXPECT_GT(shape.confirmRmsCounts, 500);
}

TEST(Reading,
     ATravelThatEndsInsideTheConfirmationTravelStillGivesAContactPoint) {
  safecracker::Reading r;
  r.begin(500, 500);
  EXPECT_EQ(feed(r, 100000, 5000, 100, 5400), -1);  // the move ends at 5.4
  EXPECT_TRUE(r.triggered());
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  bool ok = false;
  EXPECT_STREQ(r.result(fit, ok, &shape), "ok");
  EXPECT_EQ(shape.nConfirm, 4);  // 5.265 to 5.400
}

TEST(Reading, AReadingWithoutAContactPointHasNoShape) {
  safecracker::Reading r;
  r.begin(500, 500);
  (void)feed(r, 100000, 30000, 100, 20000);
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  shape.fitted = true;
  bool ok = true;
  EXPECT_STREQ(r.result(fit, ok, &shape), "no_contact");
  EXPECT_FALSE(shape.contact);
  EXPECT_FALSE(shape.fitted);
  EXPECT_EQ(shape.baseCounts, 100000);
}

TEST(Reading, TheShapeNamesTheSampleThatReachedTheStopRise) {
  safecracker::Reading r;
  r.begin(500, 500);
  int32_t raw = 100000;
  uint32_t seq = 1000;
  for (int32_t mdeg = 0; mdeg <= 20000; mdeg += 45) {
    raw += mdeg > 5000 ? 100 : 0;
    safecracker::Sample s = at(mdeg, raw);
    s.seq = ++seq;
    if (r.sample(s)) {
      break;
    }
  }
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  bool ok = false;
  (void)r.result(fit, ok, &shape);
  EXPECT_EQ(shape.triggerSeq, 1117u);  // the sample at 5.220, the 117th
  EXPECT_EQ(seq, 1129u);
}

TEST(Reading, ACancelledReadingTakesNoMoreSamples) {
  safecracker::Reading r;
  r.begin(500);
  r.cancel();
  EXPECT_FALSE(r.collecting());
  EXPECT_FALSE(r.triggered());
}

// A move that is stopped in the confirmation travel has met the contact
// point: the samples up to the stop rise are fitted as usual.
TEST(Reading, AReadingCancelledPastTheStopRiseKeepsItsContactPoint) {
  safecracker::Reading whole;
  whole.begin(500);
  (void)feed(whole, 100000, 5000, 100, 20000);
  safecracker::Reading cut;
  cut.begin(500, 500);
  EXPECT_EQ(feed(cut, 100000, 5000, 100, 5400), -1);  // stop rise at 5.220
  ASSERT_TRUE(cut.collecting());
  cut.cancel();
  EXPECT_FALSE(cut.collecting());
  EXPECT_TRUE(cut.triggered());
  safecracker::FitResult a{};
  safecracker::FitResult b{};
  bool ok = false;
  EXPECT_STREQ(whole.result(a, ok), "ok");
  EXPECT_STREQ(cut.result(b, ok), "ok");
  EXPECT_EQ(a.breakpointMdeg, b.breakpointMdeg);
}

}  // namespace
