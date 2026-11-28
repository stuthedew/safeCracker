#include "safecracker/reading.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

int64_t iabs(int64_t v) { return v < 0 ? -v : v; }

}  // namespace

void Reading::begin(int32_t stopCounts) {
  n_ = 0;
  stopCounts_ = stopCounts;
  collecting_ = true;
  overflow_ = false;
  triggered_ = false;
  baseSet_ = false;
  baseStartMdeg_ = 0;
  baseN_ = 0;
  baseSum_ = 0;
  baseCounts_ = 0;
}

bool Reading::sample(const Sample& s) {
  SAFECRACKER_ASSERT(collecting_);
  SAFECRACKER_ASSERT(stopCounts_ > 0);
  if (n_ < kFitMaxPoints) {
    points_[n_++] = {s.angleMdeg, s.raw};
  } else {
    overflow_ = true;
  }
  if (!baseSet_) {
    if (baseN_ == 0) {
      baseStartMdeg_ = s.angleMdeg;
    }
    baseSum_ += s.raw;
    ++baseN_;
    if (iabs(static_cast<int64_t>(s.angleMdeg) - baseStartMdeg_) >=
        kBaselineMdeg) {
      baseCounts_ = static_cast<int32_t>(baseSum_ / baseN_);
      baseSet_ = true;
    }
    return false;
  }
  if (iabs(static_cast<int64_t>(s.raw) - baseCounts_) >= stopCounts_) {
    collecting_ = false;
    triggered_ = true;
    return true;
  }
  return false;
}

// A reading that reached the end of its travel without the load rising found
// no contact point, and is not fitted. A CNC probing move ends the same way:
// "If the probe is not tripped before the destination is reached G38.2 and
// G38.4 will signal an error" (LinuxCNC G-code reference, G38.n).
const char* Reading::result(FitResult& r, bool& ok) const {
  SAFECRACKER_ASSERT(n_ <= kFitMaxPoints);
  ok = false;
  if (!triggered_) {
    return "no_contact";
  }
  if (overflow_) {
    return "too_long";
  }
  r = fitContactPoint(points_, n_);
  ok = r.status == FitStatus::Ok;
  return fitStatusName(r.status);
}

}  // namespace safecracker
