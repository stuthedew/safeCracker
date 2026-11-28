// Noise of a run of samples about a fitted straight line (line_noise.h).
#include "safecracker/line_noise.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

namespace {

using safecracker::LineNoise;

double figure(const std::vector<int32_t>& y) {
  LineNoise noise;
  for (const int32_t v : y) {
    noise.add(v);
  }
  return noise.rmsCounts();
}

// The same figure in floating point, from the normal equations.
double reference(const std::vector<int32_t>& y) {
  const double n = static_cast<double>(y.size());
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (size_t i = 0; i < y.size(); ++i) {
    const double x = static_cast<double>(i);
    const double v = static_cast<double>(y[i] - y[0]);
    sx += x;
    sy += v;
    sxx += x * x;
    sxy += x * v;
  }
  const double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
  const double offset = (sy - slope * sx) / n;
  double rss = 0;
  for (size_t i = 0; i < y.size(); ++i) {
    const double r = static_cast<double>(y[i] - y[0]) -
                     (offset + slope * static_cast<double>(i));
    rss += r * r;
  }
  return sqrt(rss / n);
}

TEST(LineNoise, AStraightLineHasNoNoise) {
  std::vector<int32_t> y;
  for (int i = 0; i < 80; ++i) {
    y.push_back(123456 + 7 * i);  // creep only
  }
  EXPECT_NEAR(figure(y), 0.0, 1e-6);
}

TEST(LineNoise, MatchesTheFloatingPointFit) {
  std::mt19937 rng(1);
  std::normal_distribution<double> gauss(
      0.0, 1870.0);  // 0.11 mN.m at 17 counts/uN.m
  std::vector<int32_t> y;
  for (int i = 0; i < 80; ++i) {
    y.push_back(123456 - 40 * i + static_cast<int32_t>(lround(gauss(rng))));
  }
  const double want = reference(y);
  EXPECT_GT(want, 1500.0);
  EXPECT_LT(want, 2300.0);
  EXPECT_NEAR(figure(y), want, want * 1e-9);
}

TEST(LineNoise, ALargeOffsetCostsNoPrecision) {
  std::vector<int32_t> low, high;
  for (int i = 0; i < 80; ++i) {
    const int32_t v = (i % 2 == 0 ? 3 : -3) + i;
    low.push_back(v);
    high.push_back(v + 8388000);  // near the top of the HX711's range
  }
  EXPECT_GT(figure(low), 2.9);
  EXPECT_EQ(figure(low), figure(high));
}

TEST(LineNoise, FewerThanThreeSamplesGiveNoFigure) {
  EXPECT_EQ(figure({}), 0.0);
  EXPECT_EQ(figure({5}), 0.0);
  EXPECT_EQ(figure({5, 900}), 0.0);
}

TEST(LineNoise, TheGuardFactorIs116PercentFor80Samples) {
  EXPECT_NEAR(safecracker::noiseGuardFactor(80), 1.159, 0.001);
}

}  // namespace
