// One reading: the measurement of one contact point from the samples of one
// move toward it. Design: docs/firmware-architecture.md, "One reading" and
// "What ends a reading".
//
// The state machine commands the move and passes every good sample of it
// here. This class keeps the samples for the fit, finds the reading's
// baseline, says when the move must stop, and gives the outcome. It knows
// nothing of motion, so its tests need no motor.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/fit.h"
#include "safecracker/hal.h"

namespace safecracker {

// A reading ends when the load has risen by the stop setting above that
// reading's own baseline: the mean load over the first degree of dial travel
// after the reversal zone. Klipper's load cell probe does the same ("When a
// homing move starts the endstop tares itself with the current reading ...
// trigger_force is measured from that tare value") and averages its tare over
// whole mains cycles (tare_time). One degree at 1 number/s is 22 samples and
// 17 cycles of 60 Hz; the mean's noise is 0.11 / sqrt(22) = 0.023 mN.m.
// Source and calculation: docs/firmware-architecture.md, "One reading".
constexpr int32_t kBaselineMdeg = 1000;

class Reading {
 public:
  // A new reading. `stopCounts` is the rise of the load above the baseline,
  // in load cell counts, that ends it. At least 1.
  void begin(int32_t stopCounts);
  // The move is being stopped for another reason: later samples are not part
  // of the reading.
  void cancel() { collecting_ = false; }
  bool collecting() const { return collecting_; }
  // One sample of the move, past the reversal zone, while collecting(). It
  // goes to the fit. True when the load has risen by the stop setting: the
  // move must stop now. Until the baseline is known, and always, the torque
  // limit protects the lock.
  bool sample(const Sample& s);
  // The load rose by the stop setting: a contact point was met.
  bool triggered() const { return triggered_; }
  // The outcome, once the move has ended: the fit's status name,
  // "no_contact" or "too_long". `ok` is true when `r` holds a contact point.
  const char* result(FitResult& r, bool& ok) const;

 private:
  FitPoint points_[kFitMaxPoints];
  size_t n_ = 0;
  int32_t stopCounts_ = 0;
  bool collecting_ = false;
  bool overflow_ = false;   // more samples than the fit can hold
  bool triggered_ = false;  // the load rose by the stop setting
  bool baseSet_ = false;    // the baseline is known
  int32_t baseStartMdeg_ = 0;
  int32_t baseN_ = 0;
  int64_t baseSum_ = 0;
  int32_t baseCounts_ = 0;
};

}  // namespace safecracker
