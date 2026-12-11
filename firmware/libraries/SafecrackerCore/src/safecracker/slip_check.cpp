#include "safecracker/slip_check.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

int32_t medianOf(const int32_t* v, int n) {
  SAFECRACKER_ASSERT(v != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kSlipRefPositions);
  int32_t sorted[kSlipRefPositions];
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j > 0 && sorted[j - 1] > v[i]) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v[i];
  }
  if (n % 2 == 1) {
    return sorted[n / 2];
  }
  return static_cast<int32_t>(
      (static_cast<int64_t>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2);
}

int32_t wrapTo(int64_t mnum, int32_t fullMnum) {
  int64_t r = mnum % fullMnum;
  return static_cast<int32_t>(r < 0 ? r + fullMnum : r);
}

// 0.6745 * |d| / mad > 3.5, as standsOut (low_point.cpp) works it out: the
// distance at which a contact point stands out, rounded up.
int32_t limitFor(int32_t mad) {
  SAFECRACKER_ASSERT(mad >= 0);
  return static_cast<int32_t>((static_cast<int64_t>(mad) * 35000 + 6744) /
                              6745);
}

}  // namespace

int32_t dialDiff(int32_t a, int32_t b, int32_t fullMnum) {
  SAFECRACKER_ASSERT(fullMnum > 0);
  int64_t d = (static_cast<int64_t>(a) - b) % fullMnum;
  if (d > fullMnum / 2) {
    d -= fullMnum;
  } else if (d <= -(fullMnum / 2) - (fullMnum % 2)) {
    d += fullMnum;
  }
  return static_cast<int32_t>(d);
}

void SlipCheck::reset() {
  count_ = 0;
  ref_[0] = ref_[1] = 0;
  mad_[0] = mad_[1] = 0;
}

SlipResult SlipCheck::check(int index, int32_t leftMnum, int32_t rightMnum,
                            int32_t fullMnum) const {
  SlipResult r{};
  const int32_t d[2] = {dialDiff(leftMnum, ref_[0], fullMnum),
                        dialDiff(rightMnum, ref_[1], fullMnum)};
  bool up = true;
  bool down = true;
  for (int s = 0; s < 2; ++s) {
    const int32_t lim = limitFor(mad_[s]);
    r.refMnum[s] = ref_[s];
    r.limitMnum[s] = lim;
    up = up && d[s] > lim;
    down = down && d[s] < -lim;
  }
  if (up || down) {
    r.slipped = true;
    r.leftMnum = d[0];
    r.rightMnum = d[1];
    r.shiftMnum = static_cast<int32_t>((static_cast<int64_t>(d[0]) + d[1]) / 2);
    r.index = index;
  }
  return r;
}

SlipResult SlipCheck::add(int32_t leftMnum, int32_t rightMnum, int32_t fullMnum,
                          int32_t floorMnum) {
  SAFECRACKER_ASSERT(fullMnum > 0);
  SAFECRACKER_ASSERT(floorMnum >= 0);
  const int index = count_;
  // A run reads a few hundred positions; the count stops well short of
  // overflow.
  count_ = count_ < 1000000 ? count_ + 1 : count_;
  if (index > kSlipRefPositions - 1) {
    return check(index, leftMnum, rightMnum, fullMnum);
  }
  first_[0][index] = leftMnum;
  first_[1][index] = rightMnum;
  if (index < kSlipRefPositions - 1) {
    return SlipResult{};
  }
  // The reference: each side's median and median absolute deviation, taken
  // as distances from its first value so that a side across 0 on the dial
  // is not split.
  for (int s = 0; s < 2; ++s) {
    int32_t rel[kSlipRefPositions];
    for (int i = 0; i < kSlipRefPositions; ++i) {
      rel[i] = dialDiff(first_[s][i], first_[s][0], fullMnum);
    }
    const int32_t med = medianOf(rel, kSlipRefPositions);
    int32_t dev[kSlipRefPositions];
    for (int i = 0; i < kSlipRefPositions; ++i) {
      const int64_t x = static_cast<int64_t>(rel[i]) - med;
      dev[i] = static_cast<int32_t>(x < 0 ? -x : x);
    }
    ref_[s] = wrapTo(static_cast<int64_t>(first_[s][0]) + med, fullMnum);
    // The floor is a scatter; as a MAD it is 0.6745 of it.
    const int32_t madFloor = static_cast<int32_t>(
        (static_cast<int64_t>(floorMnum) * 6745 + 9999) / 10000);
    const int32_t mad = medianOf(dev, kSlipRefPositions);
    mad_[s] = mad > madFloor ? mad : madFloor;
  }
  // A slip among the positions that set the reference shows as the few of
  // them on the other side of it: check them all, first first.
  for (int i = 0; i < kSlipRefPositions; ++i) {
    const SlipResult r = check(i, first_[0][i], first_[1][i], fullMnum);
    if (r.slipped) {
      return r;
    }
  }
  return SlipResult{};
}

}  // namespace safecracker
