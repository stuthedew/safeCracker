#include "safecracker/wheel_count.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

constexpr int32_t kTurnMdeg = 360000;
constexpr int32_t kBinMdeg = kTurnMdeg / kCountBins;

}  // namespace

void WheelCount::begin(int32_t refTareCounts, int32_t minRiseCounts) {
  SAFECRACKER_ASSERT(minRiseCounts >= 1);
  refTare_ = refTareCounts;
  minRise_ = minRiseCounts;
  turn_ = 0;
  for (int b = 0; b < kCountBins; ++b) {
    sum_[b] = 0;
    n_[b] = 0;
  }
  for (int t = 0; t < kCountTurns; ++t) {
    hasMean_[t] = false;
    mean_[t] = 0;
  }
}

// The turn being filled has ended: keeps the mean of each bin and the mean
// of all its samples.
void WheelCount::closeTurn() {
  SAFECRACKER_ASSERT(turn_ >= 0 && turn_ < kCountTurns);
  int64_t sum = 0;
  int64_t n = 0;
  for (int b = 0; b < kCountBins; ++b) {
    bin_[turn_][b] = n_[b] > 0 ? static_cast<int32_t>(sum_[b] / n_[b]) : kEmpty;
    sum += sum_[b];
    n += n_[b];
    sum_[b] = 0;
    n_[b] = 0;
  }
  hasMean_[turn_] = n > 0;
  mean_[turn_] = n > 0 ? static_cast<int32_t>(sum / n) : 0;
  ++turn_;
}

void WheelCount::sample(int32_t travelMdeg, int32_t raw) {
  SAFECRACKER_ASSERT(travelMdeg >= 0);
  SAFECRACKER_ASSERT(turn_ >= 0 && turn_ <= kCountTurns);
  const int turn = travelMdeg / kTurnMdeg;
  while (turn_ < kCountTurns && turn_ < turn) {
    closeTurn();
  }
  if (turn_ >= kCountTurns) {
    return;  // past the six turns
  }
  const int b = (travelMdeg % kTurnMdeg) / kBinMdeg;
  sum_[b] += static_cast<int64_t>(raw) - refTare_;
  if (n_[b] < UINT16_MAX) {
    ++n_[b];
  }
}

// What repeats every turn at one dial angle, taken from the last turn: no
// wheel is picked up in it, so its shape is the drag ripple alone. Comparing
// turns at the same angle of rotation is the practice for a rotating
// machine: "Synchronously averaging periodic signals to increase the
// signal-to-noise ratio is a common practice" (Mosher, Pryor and Huff, NASA
// Ames, "Evaluation of standard gear metrics in helicopter flight
// operation").
int32_t WheelCount::ripple(int bin) const {
  SAFECRACKER_ASSERT(bin >= 0 && bin < kCountBins);
  const int32_t v = bin_[kCountTurns - 1][bin];
  return v == kEmpty ? kEmpty : v - mean_[kCountTurns - 1];
}

// Where pickup `pickup` (1 is the first) came. Its transition is searched
// half a turn either side of the parked number, and its place is the first
// crossing of the level halfway between the turn before and the turn after:
// IEEE Std 181 puts a transition at "the first 50% reference level instant
// ... on the transition of a step-like waveform" (Paulter, Larson and Blair,
// IEEE Trans. Instrum. Meas. 53(4), 2004, quoting the standard).
bool WheelCount::locate(int pickup, int32_t sign, const int32_t* level,
                        int8_t& cturn) const {
  SAFECRACKER_ASSERT(level != nullptr);
  SAFECRACKER_ASSERT(pickup >= 1 && pickup < kCountTurns - 1);
  const int64_t half =
      (static_cast<int64_t>(level[pickup - 1]) + level[pickup]) / 2;
  for (int k = 0; k < kCountBins; ++k) {
    const int t = k < kCountBins / 2 ? pickup - 1 : pickup;
    const int b = (k + kCountBins / 2) % kCountBins;
    const int32_t r = ripple(b);
    if (bin_[t][b] == kEmpty || r == kEmpty) {
      continue;
    }
    // Bin and ripple are both measured from the reference tare value; the
    // sign turns their difference into the direction the load grows.
    if (static_cast<int64_t>(sign) * (bin_[t][b] - r) >= half) {
      cturn = static_cast<int8_t>(k - kCountBins / 2);
      return true;
    }
  }
  return false;
}

// Counts the rises of the turn means.
//  - The first turn carries no wheel; the pickup at its end shows as a rise
//    to the second turn, and so on. The count is the number of rises on
//    consecutive turns from the first.
//  - Every turn after them is level with the one before, and at least one
//    such turn exists: S&G's extra revolution.
//  - A fall, a rise after a level turn, or a count outside kMinWheels to
//    kMaxWheels is not a clear count.
WheelCountResult WheelCount::result() {
  while (turn_ < kCountTurns) {
    closeTurn();
  }
  WheelCountResult r{};
  for (int t = 0; t < kCountTurns; ++t) {
    if (!hasMean_[t]) {
      return r;  // a turn with no sample: the turns were cut short
    }
  }
  const int32_t sign = mean_[kCountTurns - 1] >= 0 ? 1 : -1;
  for (int t = 0; t < kCountTurns; ++t) {
    r.level[t] = sign * mean_[t];
  }
  int rises = 0;
  while (rises < kCountTurns - 1 &&
         r.level[rises + 1] - r.level[rises] >= minRise_) {
    ++rises;
  }
  bool level = true;
  for (int t = rises; t < kCountTurns - 1; ++t) {
    const int32_t d = r.level[t + 1] - r.level[t];
    level = level && d < minRise_ && d > -minRise_;
  }
  if (!level || rises < kMinWheels || rises > kMaxWheels) {
    return r;
  }
  r.clear = true;
  r.wheels = rises;
  for (int i = 1; i <= rises; ++i) {
    r.pickupFound[i - 1] = locate(i, sign, r.level, r.pickupCturn[i - 1]);
  }
  return r;
}

}  // namespace safecracker
