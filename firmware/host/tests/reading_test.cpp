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
  // limit, not the reading, protects the lock there.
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

TEST(Reading, ACancelledReadingTakesNoMoreSamples) {
  safecracker::Reading r;
  r.begin(500);
  r.cancel();
  EXPECT_FALSE(r.collecting());
  EXPECT_FALSE(r.triggered());
}

}  // namespace
