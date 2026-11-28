// The false-contact checks on simulated readings: how many real contacts
// each check rejects, and whether a drag bump and one bad load cell sample
// are caught. The same cases as the short back-off review's
// false_contact_cutoffs.py, run through the firmware's own reading and fit
// (reading.h; procedure.h, Procedure::checkShape).
#include <gtest/gtest.h>
#include <math.h>

#include <algorithm>
#include <random>

#include "safecracker/reading.h"

namespace {

// The review's inputs: load cell noise 0.11 mN.m, a stop rise of 2 mN.m, a
// measurement feed rate of 0.75 number/s at 80 samples/s (0.03375 degree a
// sample), and 17,000 counts per mN.m as on the simulated robot.
constexpr double kCountsPerMnm = 17000.0;
constexpr double kNoiseMnm = 0.11;
constexpr double kStepDeg = 0.75 * 3.6 / 80.0;
constexpr int32_t kStopCounts = 34000;
constexpr int32_t kConfirmMdeg = 500;
// The cutoffs the run settings start with.
constexpr double kLineMax = 2.0;
constexpr double kSlopeLo = 0.91;
constexpr double kSlopeHi = 1.11;

struct Fault {
  double bumpMnm = 0.0;   // height of a drag bump 1.5 degrees before 0
  double bumpDeg = 0.0;   // its width (standard deviation)
  double spikeMnm = 0.0;  // one bad sample 1.5 degrees before 0
};

struct Outcome {
  bool ok = false;     // the fit gave a contact point
  double cpDeg = 0.0;  // where
  double line = 0.0;   // confirmation RMS over the noise
  double slope = 0.0;  // rising slope in mN.m per degree
};

// One reading whose free-running line is `freeDeg` long, after the degree
// of the reversal zone, and whose load rises by `slopeMnm` per degree from
// angle 0. With a fault the contact is 10 degrees further on, so that the
// fault is what ends the reading.
Outcome reading(std::mt19937& rng, double freeDeg, double slopeMnm,
                const Fault& fault = Fault()) {
  std::normal_distribution<double> noise(0.0, kNoiseMnm);
  const bool faulty = fault.bumpMnm > 0.0 || fault.spikeMnm > 0.0;
  const double contactDeg = faulty ? 10.0 : 0.0;
  const int spikeAt = static_cast<int>(lround((freeDeg - 1.5) / kStepDeg));
  safecracker::Reading r;
  r.begin(kStopCounts, kConfirmMdeg);
  for (int i = 0; i < 1000; ++i) {
    const double x = i * kStepDeg - freeDeg;
    double mnm = noise(rng);
    mnm += x > contactDeg ? slopeMnm * (x - contactDeg) : 0.0;
    if (fault.bumpMnm > 0.0) {
      const double z = (x + 1.5) / fault.bumpDeg;
      mnm += fault.bumpMnm * exp(-0.5 * z * z);
    }
    mnm += i == spikeAt ? fault.spikeMnm : 0.0;
    safecracker::Sample s{};
    s.seq = static_cast<uint32_t>(i);
    s.angleMdeg = static_cast<int32_t>(lround(x * 1000.0));
    s.raw = static_cast<int32_t>(lround(mnm * kCountsPerMnm));
    if (r.sample(s)) {
      break;
    }
  }
  safecracker::FitResult fit{};
  safecracker::ReadingShape shape;
  Outcome o;
  (void)r.result(fit, o.ok, &shape);
  if (o.ok) {
    o.cpDeg = fit.breakpointMdeg / 1000.0;
    o.line = shape.confirmRmsCounts / (kNoiseMnm * kCountsPerMnm);
    o.slope = shape.slopeRise / kCountsPerMnm;
  }
  return o;
}

TEST(FalseContact, RealContactsPassBothChecks) {
  // The cutoffs were set for 0.27% of real contacts rejected by each check,
  // against the true slope. Each of the four cases stays under 1%.
  std::mt19937 rng(20261128);
  const int n = 2000;
  for (double freeDeg : {3.0, 17.0}) {
    for (double slope : {0.55, 2.0}) {
      int line = 0, low = 0, high = 0;
      for (int i = 0; i < n; ++i) {
        const Outcome o = reading(rng, freeDeg, slope);
        ASSERT_TRUE(o.ok);
        EXPECT_NEAR(o.cpDeg, 0.0, 0.5);
        line += o.line > kLineMax ? 1 : 0;
        low += o.slope < kSlopeLo * slope ? 1 : 0;
        high += o.slope > kSlopeHi * slope ? 1 : 0;
      }
      // Measured: line check none at 0.55 mN.m per degree, 0.15% and 0.40%
      // at 2; slope check none at 0.55, 0.60% and 0.75% at 2.
      EXPECT_LT(line, n / 100) << freeDeg << " deg, " << slope << " mN.m/deg";
      EXPECT_LT(low + high, n / 100)
          << freeDeg << " deg, " << slope << " mN.m/deg";
    }
  }
}

TEST(FalseContact, AgainstAMeasuredEarlierSlopeMoreRealContactsAreRejected) {
  // On the robot the earlier slope is itself a measurement: the median of
  // the last position's three readings here. Its scatter adds to the
  // reading's own.
  std::mt19937 rng(20261128);
  const int n = 2000;
  for (double slope : {0.55, 2.0}) {
    int outside = 0;
    for (int i = 0; i < n; ++i) {
      double ref[3];
      for (double& v : ref) {
        v = reading(rng, 5.0, slope).slope;
      }
      std::sort(ref, ref + 3);
      const double ratio = reading(rng, 5.0, slope).slope / ref[1];
      outside += ratio < kSlopeLo || ratio > kSlopeHi ? 1 : 0;
    }
    // Measured: none of 2,000 at 0.55 mN.m per degree, 2.55% at 2.
    EXPECT_LT(outside, n / 20) << slope << " mN.m/deg";
  }
}

// How many of `n` faulty readings each check catches, as the procedure
// applies them: the fit's own rejection first, then the line check, then
// the slope check against the true slope of 0.55 mN.m per degree.
void caught(const Fault& fault, int n, int& byFit, int& byLine, int& bySlope,
            int& byAny) {
  std::mt19937 rng(20261128);
  byFit = byLine = bySlope = byAny = 0;
  for (int i = 0; i < n; ++i) {
    const Outcome o = reading(rng, 17.0, 0.55, fault);
    const bool line = o.ok && o.line > kLineMax;
    const bool slope =
        o.ok && (o.slope < kSlopeLo * 0.55 || o.slope > kSlopeHi * 0.55);
    byFit += o.ok ? 0 : 1;
    byLine += line ? 1 : 0;
    bySlope += slope ? 1 : 0;
    byAny += !o.ok || line || slope ? 1 : 0;
  }
}

TEST(FalseContact, ADragBumpIsCaught) {
  struct Case {
    const char* name;
    Fault fault;
  };
  const Case cases[] = {
      {"bump 2.2 mN.m, 0.3 deg", {2.2, 0.3, 0.0}},
      {"bump 3 mN.m, 0.3 deg", {3.0, 0.3, 0.0}},
      {"bump 5 mN.m, 0.3 deg", {5.0, 0.3, 0.0}},
      {"bump 2.5 mN.m, 1 deg", {2.5, 1.0, 0.0}},
      {"bump 2.5 mN.m, 3 deg", {2.5, 3.0, 0.0}},
  };
  const int n = 500;
  for (const Case& c : cases) {
    int fit = 0, line = 0, slope = 0, any = 0;
    caught(c.fault, n, fit, line, slope, any);
    EXPECT_GE(any, n * 99 / 100) << c.name;
    // The slope check catches every one. The line check catches the narrow
    // bumps and few of the wide ones, as in the review.
    EXPECT_GE(slope, n * 99 / 100) << c.name;
    if (c.fault.bumpDeg < 1.0) {
      EXPECT_GE(line, n * 99 / 100) << c.name;
    } else {
      EXPECT_LT(line, n / 10) << c.name;
    }
  }
}

TEST(FalseContact, OneBadSampleIsCaught) {
  const int n = 500;
  for (double spike : {2.5, 10.0}) {
    int fit = 0, line = 0, slope = 0, any = 0;
    caught({0.0, 0.0, spike}, n, fit, line, slope, any);
    EXPECT_GE(line, n * 99 / 100) << spike << " mN.m";
    EXPECT_GE(slope, n * 99 / 100) << spike << " mN.m";
    EXPECT_EQ(any, n) << spike << " mN.m";
  }
}

}  // namespace
