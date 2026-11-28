#include "safecracker/fit.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

struct Sums {
  int64_t n, x, y, xx, xy, yy;
};

// Least-squares line through the points summarised in `s`.
// Returns false when all x are equal.
bool solveLine(const Sums& s, double& slope, double& intercept, double& rss) {
  SAFECRACKER_ASSERT(s.n >= static_cast<int64_t>(kFitMinPerLine));
  const double n = static_cast<double>(s.n);
  const double sxx = static_cast<double>(s.xx) -
                     static_cast<double>(s.x) * static_cast<double>(s.x) / n;
  const double sxy = static_cast<double>(s.xy) -
                     static_cast<double>(s.x) * static_cast<double>(s.y) / n;
  const double syy = static_cast<double>(s.yy) -
                     static_cast<double>(s.y) * static_cast<double>(s.y) / n;
  if (sxx <= 0.0) {
    return false;
  }
  slope = sxy / sxx;
  intercept = (static_cast<double>(s.y) - slope * static_cast<double>(s.x)) / n;
  rss = syy - slope * sxy;
  if (rss < 0.0) {
    rss = 0.0;  // rounding
  }
  return true;
}

void add(Sums& s, int64_t x, int64_t y) {
  SAFECRACKER_ASSERT(s.n >= 0);
  s.n += 1;
  s.x += x;
  s.y += y;
  s.xx += x * x;
  s.xy += x * y;
  s.yy += y * y;
}

struct Split {
  bool found;
  size_t k;  // points 0..k-1 on the free-running line, k..n-1 on the rising one
  double rss;
  double slope1, intercept1, slope2, intercept2;
};

// Tries every split and keeps the one with the smallest residual sum of
// squares. Values are relative to (x0, y0) to keep the sums small.
Split bestSplit(const FitPoint* points, size_t n, int32_t x0, int32_t y0) {
  SAFECRACKER_ASSERT(points != nullptr);
  SAFECRACKER_ASSERT(n >= 2 * kFitMinPerLine && n <= kFitMaxPoints);
  Sums total = {0, 0, 0, 0, 0, 0};
  for (size_t i = 0; i < n; ++i) {
    add(total, static_cast<int64_t>(points[i].x) - x0,
        static_cast<int64_t>(points[i].y) - y0);
  }
  Split best = {false, 0, 0.0, 0.0, 0.0, 0.0, 0.0};
  Sums left = {0, 0, 0, 0, 0, 0};
  for (size_t k = 1; k <= n - kFitMinPerLine; ++k) {
    add(left, static_cast<int64_t>(points[k - 1].x) - x0,
        static_cast<int64_t>(points[k - 1].y) - y0);
    if (k < kFitMinPerLine) {
      continue;
    }
    const Sums right = {total.n - left.n,   total.x - left.x,
                        total.y - left.y,   total.xx - left.xx,
                        total.xy - left.xy, total.yy - left.yy};
    double s1, i1, r1, s2, i2, r2;
    if (!solveLine(left, s1, i1, r1) || !solveLine(right, s2, i2, r2)) {
      continue;
    }
    if (!best.found || r1 + r2 < best.rss) {
      best = {true, k, r1 + r2, s1, i1, s2, i2};
    }
  }
  return best;
}

}  // namespace

FitResult fitContactPoint(const FitPoint* points, size_t n) {
  FitResult r = {FitStatus::TooFewPoints, 0, 0.0, 0.0, 0.0, 0, 0};
  if (points == nullptr || n < 2 * kFitMinPerLine || n > kFitMaxPoints) {
    return r;
  }
  const int32_t x0 = points[0].x;
  const Split best = bestSplit(points, n, x0, points[0].y);
  if (!best.found) {
    return r;
  }
  SAFECRACKER_ASSERT(best.k >= kFitMinPerLine && best.k <= n - kFitMinPerLine);
  r.slopeFree = best.slope1;
  r.slopeRise = best.slope2;
  r.rss = best.rss;
  r.nFree = static_cast<uint16_t>(best.k);
  r.nRise = static_cast<uint16_t>(n - best.k);
  const double dSlope = best.slope2 - best.slope1;
  if (dSlope == 0.0) {
    r.status = FitStatus::NoBreakpoint;
    return r;
  }
  const double xb = (best.intercept1 - best.intercept2) / dSlope;  // from x0
  // The breakpoint must lie inside the sampled angles.
  double lo = 0.0, hi = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double x = static_cast<double>(points[i].x) - x0;
    if (i == 0 || x < lo) lo = x;
    if (i == 0 || x > hi) hi = x;
  }
  if (xb < lo || xb > hi) {
    r.status = FitStatus::OutOfRange;
    return r;
  }
  r.breakpointMdeg = x0 + static_cast<int32_t>(xb + (xb >= 0 ? 0.5 : -0.5));
  r.status = FitStatus::Ok;
  return r;
}

const char* fitStatusName(FitStatus s) {
  SAFECRACKER_ASSERT(s <= FitStatus::OutOfRange);
  switch (s) {
    case FitStatus::Ok:
      return "ok";
    case FitStatus::TooFewPoints:
      return "too_few_points";
    case FitStatus::NoBreakpoint:
      return "no_breakpoint";
    case FitStatus::OutOfRange:
      return "out_of_range";
  }
  return "?";
}

}  // namespace safecracker
