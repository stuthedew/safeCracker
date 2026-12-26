#include "safecracker/moves.h"

#include "safecracker/assert.h"
#include "safecracker/reading.h"

namespace safecracker {

namespace {
int64_t iabs(int64_t v) { return v < 0 ? -v : v; }
}  // namespace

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

FinalTurnPlan DialSequence::finalTurn(int32_t lastMnum, int32_t startMnum,
                                      int32_t regionMnum,
                                      int32_t zoneMnum) const {
  SAFECRACKER_ASSERT(zoneMnum > 0 && zoneMnum < full_);
  SAFECRACKER_ASSERT(regionMnum >= 0 && regionMnum <= zoneMnum);
  SAFECRACKER_ASSERT(lastMnum >= 0 && lastMnum < full_);
  SAFECRACKER_ASSERT(startMnum >= 0 && startMnum < full_);
  const int32_t inZone = ahead(startMnum, lastMnum);
  const int32_t tol = full_ / 100 * kPickupTolCturn;
  FinalTurnPlan plan{};
  if (inZone <= regionMnum) {
    // In the watch margin or the contact region: watched from here. At
    // least 0.001 number, as below, so that the plan always has one
    // watched part.
    const int32_t rest = zoneMnum - inZone;
    const int32_t watched = rest < full_ - tol ? rest : full_ - tol;
    plan.firstMnum = openDir_ * (watched < 1 ? 1 : watched);
  } else {
    // The dial has yet to reach the region. The watch ends the pickup
    // tolerance before the dial is back at the last number.
    const int32_t room = inZone - tol;
    const int32_t watched = zoneMnum < room ? zoneMnum : room;
    plan.rapid = true;
    plan.toStart = {startMnum, openDir_, 0};
    plan.travelMnum = openDir_ * (watched < 1 ? 1 : watched);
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

void FinalTurn::begin(int32_t riseCounts, int32_t refTareCounts,
                      int32_t limitCounts) {
  SAFECRACKER_ASSERT(riseCounts >= 0);
  SAFECRACKER_ASSERT(limitCounts > 0);
  rise_ = riseCounts;
  refTare_ = refTareCounts;
  limit_ = limitCounts;
  phase_ = Phase::Baseline;
  baseN_ = 0;
  baseSum_ = 0;
  peak_ = 0;
  stopMdeg_ = 0;
}

int32_t FinalTurn::baseOffsetCounts() const {
  if (!baseKnown()) {
    return 0;
  }
  const int64_t d = iabs(static_cast<int64_t>(base_) - refTare_);
  return d > INT32_MAX ? INT32_MAX : static_cast<int32_t>(d);
}

bool FinalTurn::sample(const Sample& s) {
  switch (phase_) {
    case Phase::Baseline:
      baselineSample(s);
      return false;
    case Phase::Watch:
      return watchSample(s);
    case Phase::Idle:
    case Phase::Stopped:
      return false;  // samples while the dial slows down after the stop
  }
  SAFECRACKER_ASSERT(false);
  return true;  // the safe answer: the move stops
}

void FinalTurn::baselineSample(const Sample& s) {
  if (baseN_ == 0) {
    baseStartMdeg_ = s.angleMdeg;
  }
  baseSum_ += s.raw;
  ++baseN_;
  if (iabs(static_cast<int64_t>(s.angleMdeg) - baseStartMdeg_) <
      kBaselineMdeg) {
    return;
  }
  base_ = static_cast<int32_t>(baseSum_ / baseN_);
  phase_ = Phase::Watch;
  if (rise_ == 0) {
    // Half the room between the baseline and the torque limit.
    const int64_t room = limit_ - iabs(static_cast<int64_t>(base_) - refTare_);
    rise_ = room > 2 ? static_cast<int32_t>(room / 2) : 1;
  }
}

bool FinalTurn::watchSample(const Sample& s) {
  // Either way from the baseline, as in a reading: one load cell carries
  // both directions (docs/firmware-architecture.md, "Torque limit").
  const int64_t d = iabs(static_cast<int64_t>(s.raw) - base_);
  if (d > peak_) {
    peak_ = d > INT32_MAX ? INT32_MAX : static_cast<int32_t>(d);
  }
  if (d < rise_) {
    return false;
  }
  phase_ = Phase::Stopped;
  stopMdeg_ = s.angleMdeg;
  return true;
}

}  // namespace safecracker
