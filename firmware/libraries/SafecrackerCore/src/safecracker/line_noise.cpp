#include "safecracker/line_noise.h"

#include <math.h>

#include "safecracker/assert.h"

namespace safecracker {

void LineNoise::reset() {
  n_ = 0;
  first_ = 0;
  sumY_ = 0;
  sumYY_ = 0;
  sumXY_ = 0;
}

void LineNoise::add(int32_t counts) {
  SAFECRACKER_ASSERT(n_ < kMaxSamples);
  if (n_ == 0) {
    first_ = counts;
  }
  // y is at most 2^25 for 24-bit samples (the HX711's), so with 256 samples
  // sumYY_ stays under 2^58 and sumXY_ under 2^41.
  const int64_t y = static_cast<int64_t>(counts) - first_;
  sumY_ += y;
  sumYY_ += y * y;
  sumXY_ += y * n_;
  ++n_;
}

double LineNoise::rmsCounts() const {
  SAFECRACKER_ASSERT(n_ >= 0 && n_ <= kMaxSamples);
  if (n_ < 3) {
    return 0.0;
  }
  // With x = 0 to n - 1: n times the sums of squares about the means.
  const int64_t n = n_;
  const int64_t sumX = n * (n - 1) / 2;
  const int64_t sumXX = (n - 1) * n * (2 * n - 1) / 6;
  const int64_t nSxx = n * sumXX - sumX * sumX;
  const int64_t nSyy = n * sumYY_ - sumY_ * sumY_;
  const int64_t nSxy = n * sumXY_ - sumX * sumY_;
  // Residual sum of squares about the least-squares line: Syy - Sxy^2/Sxx.
  const double nRss = static_cast<double>(nSyy) -
                      static_cast<double>(nSxy) * static_cast<double>(nSxy) /
                          static_cast<double>(nSxx);
  const double meanSquare =
      nRss / (static_cast<double>(n) * static_cast<double>(n));
  return meanSquare > 0.0 ? sqrt(meanSquare) : 0.0;
}

double noiseGuardFactor(int32_t n) {
  SAFECRACKER_ASSERT(n >= 3);
  return 1.0 + 2.0 / sqrt(2.0 * static_cast<double>(n - 1));
}

}  // namespace safecracker
