// Contact point fit: segmented regression with two lines. One line is fitted
// to the free-running samples and one to the rising samples, and the
// breakpoint where they meet is the contact point (design document, "How the
// robot reads one contact point"; Muggeo, segmented).
//
// The split between the two lines is found by trying every split and keeping
// the one with the smallest residual sum of squares. Sums are 64-bit
// integers and only the final solve uses double (controller document). The
// host repeats the fit with the piecewise-regression package as the check.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace safecracker {

struct FitPoint {
  int32_t x;  // dial angle, 0.001 degree
  int32_t y;  // load cell counts
};

enum class FitStatus : uint8_t {
  Ok = 0,
  TooFewPoints,  // fewer than kFitMinPerLine points for one of the lines
  NoBreakpoint,  // the two lines are parallel
  OutOfRange,    // the lines meet outside the sampled angles
};

struct FitResult {
  FitStatus status;
  int32_t breakpointMdeg;  // the contact point
  double slopeFree;        // counts per 0.001 degree, free-running line
  double slopeRise;        // counts per 0.001 degree, rising line
  double rss;              // residual sum of squares of both lines, counts^2
  uint16_t nFree;
  uint16_t nRise;
};

// Fewest samples on each line. Klipper's load cell probe fits the same two
// lines and sets the same minimum: "at least 3 samples each below and above
// the contact point are required" (https://www.klipper3d.org/Load_Cell.html).
constexpr size_t kFitMinPerLine = 3;
// Longest reading the fit accepts: 12.8 s at 80 samples/s.
constexpr size_t kFitMaxPoints = 1024;

// `points` are in the order they were taken, free-running first.
FitResult fitContactPoint(const FitPoint* points, size_t n);
const char* fitStatusName(FitStatus s);

}  // namespace safecracker
