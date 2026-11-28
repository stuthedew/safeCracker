#include "safecracker/moves.h"

#include "safecracker/assert.h"

namespace safecracker {

DialSequence::DialSequence(int wheels, int32_t openDir, int32_t fullMnum)
    : wheels_(wheels), openDir_(openDir), full_(fullMnum) {
  SAFECRACKER_ASSERT(wheels >= kMinWheels && wheels <= kMaxWheels);
  SAFECRACKER_ASSERT(openDir == 1 || openDir == -1);
  SAFECRACKER_ASSERT(fullMnum > 0);
}

int32_t DialSequence::wrap(int64_t mnum) const {
  const int64_t m = mnum % full_;
  return static_cast<int32_t>(m < 0 ? m + full_ : m);
}

int32_t DialSequence::ahead(int32_t fromMnum, int32_t toMnum) const {
  return wrap(static_cast<int64_t>(toMnum - fromMnum) * openDir_);
}

int32_t DialSequence::wheelDir(int k) const {
  SAFECRACKER_ASSERT(k >= 1 && k <= wheels_);
  // The last wheel is dialed against the opening direction, the one before
  // it with the opening direction, and so on.
  return (wheels_ - k) % 2 == 0 ? -openDir_ : openDir_;
}

DialMove DialSequence::reset(int32_t mnum, int32_t dir) const {
  SAFECRACKER_ASSERT(dir == 1 || dir == -1);
  SAFECRACKER_ASSERT(mnum >= 0 && mnum < full_);
  return {mnum, dir, wheels_ + 1};
}

DialMove DialSequence::wheelMove(int k, int32_t mnum) const {
  SAFECRACKER_ASSERT(k >= 2 && k <= wheels_);
  SAFECRACKER_ASSERT(mnum >= 0 && mnum < full_);
  // After the reversal the drive cam picks up one wheel a turn, starting
  // with the wheel next to it (S&G guide p. 11: one contact on each of the
  // first three turns).
  return {mnum, wheelDir(k), wheels_ - k + 1};
}

void DialSequence::combination(const int32_t* mnum, DialMove* out) const {
  SAFECRACKER_ASSERT(mnum != nullptr && out != nullptr);
  out[0] = reset(mnum[0], wheelDir(1));
  for (int k = 2; k <= wheels_; ++k) {
    out[k - 1] = wheelMove(k, mnum[k - 1]);
  }
}

DialMove DialSequence::toContactRegion(int32_t mnum) const {
  SAFECRACKER_ASSERT(mnum >= 0 && mnum < full_);
  return {mnum, openDir_, 0};
}

FinalTurnPlan DialSequence::finalTurn(int32_t lastMnum, int32_t edgeMnum,
                                      int32_t zoneMnum) const {
  SAFECRACKER_ASSERT(zoneMnum > 0 && zoneMnum < full_);
  SAFECRACKER_ASSERT(lastMnum >= 0 && lastMnum < full_);
  const int32_t start = wrap(static_cast<int64_t>(edgeMnum) -
                             static_cast<int64_t>(openDir_) * kFinalLeadMnum);
  const int32_t inZone = ahead(start, lastMnum);
  FinalTurnPlan plan{};
  if (inZone < zoneMnum) {
    // The last number lies inside the watch zone: watch from where the dial
    // is to the end of the zone.
    plan.travelMnum = openDir_ * (zoneMnum - inZone);
  } else {
    plan.rapid = true;
    plan.toStart = {start, openDir_, 0};
    plan.travelMnum = openDir_ * zoneMnum;
  }
  return plan;
}

bool DialSequence::readingDisturbs(int32_t mnum, int32_t midMnum,
                                   int32_t spanMnum) const {
  SAFECRACKER_ASSERT(spanMnum > 0 && spanMnum < full_ / 2);
  const int32_t reach = spanMnum + full_ / 100 * kPickupTolCturn;
  const int32_t d = ahead(midMnum, mnum);
  return d <= reach || d >= full_ - reach;
}

int32_t DialSequence::outOfTheWay(int32_t midMnum) const {
  return wrap(static_cast<int64_t>(midMnum) + full_ / 2);
}

int32_t FinalTurn::level(int32_t runningPeakCounts, int32_t limitCounts) {
  SAFECRACKER_ASSERT(limitCounts > 0);
  SAFECRACKER_ASSERT(runningPeakCounts >= 0);
  if (runningPeakCounts >= limitCounts) {
    return limitCounts;
  }
  return runningPeakCounts + (limitCounts - runningPeakCounts) / 2;
}

void FinalTurn::begin(int32_t tareCounts, int32_t levelCounts) {
  SAFECRACKER_ASSERT(levelCounts > 0);
  tare_ = tareCounts;
  level_ = levelCounts;
  watching_ = true;
  stopped_ = false;
  stopMdeg_ = 0;
}

bool FinalTurn::sample(const Sample& s) {
  if (!watching_) {
    return false;
  }
  // Two-sided, as the torque limit is: one load cell carries both
  // directions (docs/firmware-architecture.md, "Torque limit").
  const int64_t d = static_cast<int64_t>(s.raw) - tare_;
  if ((d < 0 ? -d : d) < level_) {
    return false;
  }
  watching_ = false;
  stopped_ = true;
  stopMdeg_ = s.angleMdeg;
  return true;
}

}  // namespace safecracker
