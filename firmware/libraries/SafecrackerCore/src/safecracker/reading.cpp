#include "safecracker/reading.h"

#include <math.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

int64_t iabs(int64_t v) { return v < 0 ? -v : v; }

int32_t rounded(double v) {
  const double lim = 2147483647.0;
  return static_cast<int32_t>(lround(v > lim ? lim : (v < -lim ? -lim : v)));
}

// The mean point of `n` samples, as distances from `origin`.
void centroid(const FitPoint* points, size_t n, const FitPoint& origin,
              double& x, double& y) {
  SAFECRACKER_ASSERT(points != nullptr && n > 0);
  int64_t sx = 0;
  int64_t sy = 0;
  for (size_t i = 0; i < n; ++i) {
    sx += static_cast<int64_t>(points[i].x) - origin.x;
    sy += static_cast<int64_t>(points[i].y) - origin.y;
  }
  x = static_cast<double>(sx) / static_cast<double>(n);
  y = static_cast<double>(sy) / static_cast<double>(n);
}

}  // namespace

void Reading::begin(int32_t stopCounts, int32_t confirmMdeg) {
  SAFECRACKER_ASSERT(confirmMdeg >= 0);
  n_ = 0;
  nFit_ = 0;
  stopCounts_ = stopCounts;
  confirmMdeg_ = confirmMdeg;
  triggerMdeg_ = 0;
  triggerSeq_ = 0;
  phase_ = Phase::Baseline;
  overflow_ = false;
  baseStartMdeg_ = 0;
  baseN_ = 0;
  baseSum_ = 0;
  baseCounts_ = 0;
}

bool Reading::sample(const Sample& s) {
  SAFECRACKER_ASSERT(collecting());
  SAFECRACKER_ASSERT(stopCounts_ > 0);
  if (n_ < kFitMaxPoints) {
    points_[n_++] = {s.angleMdeg, s.raw};
  } else if (!triggered()) {
    overflow_ = true;  // a confirmation travel that does not fit is shorter
  }
  switch (phase_) {
    case Phase::Baseline:
      baselineSample(s);
      return false;
    case Phase::Rise:
      return riseSample(s);
    case Phase::Confirm:
      // The confirmation travel: on past the stop rise, so that the samples
      // after it can be held against the rising line (procedure.h, "False
      // contact points").
      if (iabs(static_cast<int64_t>(s.angleMdeg) - triggerMdeg_) <
          confirmMdeg_) {
        return false;
      }
      phase_ = Phase::Contact;
      return true;
    case Phase::Ended:
    case Phase::Contact:
      break;  // refused by the first assertion
  }
  SAFECRACKER_ASSERT(false);
  return true;  // the safe answer: the move stops
}

void Reading::baselineSample(const Sample& s) {
  if (baseN_ == 0) {
    baseStartMdeg_ = s.angleMdeg;
  }
  baseSum_ += s.raw;
  ++baseN_;
  if (iabs(static_cast<int64_t>(s.angleMdeg) - baseStartMdeg_) >=
      kBaselineMdeg) {
    baseCounts_ = static_cast<int32_t>(baseSum_ / baseN_);
    phase_ = Phase::Rise;
  }
}

bool Reading::riseSample(const Sample& s) {
  if (iabs(static_cast<int64_t>(s.raw) - baseCounts_) < stopCounts_) {
    return false;
  }
  nFit_ = n_;
  triggerMdeg_ = s.angleMdeg;
  triggerSeq_ = s.seq;
  phase_ = confirmMdeg_ == 0 ? Phase::Contact : Phase::Confirm;
  return phase_ == Phase::Contact;
}

// A reading that reached the end of its travel without the load rising found
// no contact point, and is not fitted. A CNC probing move ends the same way:
// "If the probe is not tripped before the destination is reached G38.2 and
// G38.4 will signal an error" (LinuxCNC G-code reference, G38.n).
const char* Reading::result(FitResult& r, bool& ok, ReadingShape* shape) const {
  SAFECRACKER_ASSERT(n_ <= kFitMaxPoints && nFit_ <= n_);
  ok = false;
  if (shape != nullptr) {
    *shape = ReadingShape{};
    shape->contact = triggered();
    shape->triggerSeq = triggerSeq_;
    shape->baseCounts = baseCounts_;
  }
  if (!triggered()) {
    return "no_contact";
  }
  if (overflow_) {
    return "too_long";
  }
  r = fitContactPoint(points_, nFit_);
  ok = r.status == FitStatus::Ok;
  if (ok && shape != nullptr) {
    shapeOf(r, *shape);
  }
  return fitStatusName(r.status);
}

// The free-running line of the fit, the rising line, and how far the
// samples of the confirmation travel lie from the rising line carried on.
//
// The rising line here is fitted again to the samples from the contact
// point to the stop rise. The fit's own rising line starts at the split
// with the smallest residual, which can lie a few samples before the
// contact point, and those free-running samples pull its slope down. The
// checks' cutoffs were worked out for the line fitted from the contact
// point (short back-off review, false_contact_cutoffs.py).
void Reading::shapeOf(const FitResult& r, ReadingShape& shape) const {
  SAFECRACKER_ASSERT(r.status == FitStatus::Ok);
  SAFECRACKER_ASSERT(r.nFree >= kFitMinPerLine && r.nRise >= kFitMinPerLine);
  SAFECRACKER_ASSERT(static_cast<size_t>(r.nFree) + r.nRise == nFit_);
  const FitPoint origin = points_[0];
  double fx = 0.0;
  double fy = 0.0;
  centroid(points_, r.nFree, origin, fx, fy);
  const double xb = static_cast<double>(r.breakpointMdeg) - origin.x;
  // The first sample at or past the contact point, the way the dial turns.
  // At least two samples make the line.
  const bool rising = points_[nFit_ - 1].x >= origin.x;
  size_t k = 0;
  while (k < nFit_ - 2 && (rising ? points_[k].x < r.breakpointMdeg
                                  : points_[k].x > r.breakpointMdeg)) {
    ++k;
  }
  double rx = 0.0;
  double ry = 0.0;
  centroid(points_ + k, nFit_ - k, origin, rx, ry);
  double sxx = 0.0;
  double sxy = 0.0;
  for (size_t i = k; i < nFit_; ++i) {
    const double dx = static_cast<double>(points_[i].x) - origin.x - rx;
    const double dy = static_cast<double>(points_[i].y) - origin.y - ry;
    sxx += dx * dx;
    sxy += dx * dy;
  }
  const double slope = sxx > 0.0 ? sxy / sxx : r.slopeRise;
  shape.fitted = true;
  shape.levelCounts = rounded(origin.y + fy + r.slopeFree * (xb - fx));
  shape.riseCounts = rounded(origin.y + ry + slope * (xb - rx));
  shape.slopeFree = rounded(r.slopeFree * 1000.0);
  shape.slopeRise = rounded(slope * 1000.0);
  shape.nFree = r.nFree;
  shape.nRise = static_cast<uint16_t>(nFit_ - k);
  // Four fitted values: two slopes and two intercepts.
  shape.residualCounts =
      nFit_ > 4 ? rounded(sqrt(r.rss / static_cast<double>(nFit_ - 4))) : 0;
  double sum = 0.0;
  for (size_t i = nFit_; i < n_; ++i) {
    const double x = static_cast<double>(points_[i].x) - origin.x;
    const double y = static_cast<double>(points_[i].y) - origin.y;
    const double off = y - (ry + slope * (x - rx));
    sum += off * off;
  }
  shape.nConfirm = static_cast<uint16_t>(n_ - nFit_);
  shape.confirmRmsCounts =
      n_ > nFit_ ? rounded(sqrt(sum / static_cast<double>(n_ - nFit_))) : 0;
}

}  // namespace safecracker
