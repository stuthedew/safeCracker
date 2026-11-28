// Noise of a run of load cell samples: the RMS of the samples about a
// least-squares straight line through them, so that slow creep does not
// count as noise (design document, "Load cell health checks").
//
// The sums are 64-bit integers and exact; only the last step uses double,
// as in the contact point fit (fit.h). Samples are counted from the first
// one, so a large offset costs no precision.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace safecracker {

class LineNoise {
 public:
  // The most samples one run may hold. With 24-bit samples the sums then
  // stay inside 64 bits (line_noise.cpp).
  static constexpr int32_t kMaxSamples = 256;

  void reset();
  // Takes the next sample. Samples are taken at equal intervals.
  void add(int32_t counts);
  int32_t count() const { return n_; }
  // RMS about the fitted line, in counts. 0 with fewer than 3 samples: a
  // line passes through any two.
  double rmsCounts() const;

 private:
  int32_t n_ = 0;
  int32_t first_ = 0;
  int64_t sumY_ = 0;
  int64_t sumYY_ = 0;
  int64_t sumXY_ = 0;
};

// How far a noise figure from n samples may exceed its limit before the
// limit counts as exceeded: 1 + 2u, where u = 1/sqrt(2(n - 1)) is the
// relative standard uncertainty of a noise figure from n samples and 2u
// the guard band of a guarded rejection. The design document gives both
// with their sources ("Load cell health checks": JCGM 100:2008, 4.3.2, and
// JCGM 106:2012, 8.3.2.3 and 8.3.3). 1.16 for n = 80.
double noiseGuardFactor(int32_t n);

}  // namespace safecracker
