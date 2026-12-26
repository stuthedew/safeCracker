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

// What the fit and the samples after the stop rise say about one reading:
// the inputs of the false-contact checks (procedure.h) and of the debug
// view. Slopes are in load cell counts per degree of dial angle.
struct ReadingShape {
  bool contact = false;     // the load rose by the stop rise
  uint32_t triggerSeq = 0;  // the sample that reached it
  int32_t baseCounts = 0;   // the reading's baseline
  bool fitted = false;      // the fit gave a contact point: the rest holds
  int32_t levelCounts = 0;  // the free-running line at the contact point
  int32_t riseCounts = 0;   // the rising line there
  int32_t slopeFree = 0;    // free-running line
  int32_t slopeRise = 0;    // rising line, fitted from the contact point
                            // to the stop rise
  uint16_t nFree = 0;       // samples on each line
  uint16_t nRise = 0;
  int32_t residualCounts = 0;  // RMS distance of the samples from the fit's
                               // two lines
  // The confirmation travel: samples taken after the stop rise, and their
  // RMS distance from the rising line carried on.
  uint16_t nConfirm = 0;
  int32_t confirmRmsCounts = 0;
};

class Reading {
 public:
  // A new reading. `stopCounts` is the rise of the load above the baseline,
  // in load cell counts, that the reading looks for. At least 1.
  // `confirmMdeg` is the confirmation travel: how far the dial goes on past
  // the sample that reached the stop rise, so that the samples of that
  // travel can be checked against the rising line. 0: the reading ends at
  // the stop rise.
  void begin(int32_t stopCounts, int32_t confirmMdeg = 0);
  // The move is being stopped for another reason: later samples are not part
  // of the reading.
  void cancel() { phase_ = triggered() ? Phase::Contact : Phase::Ended; }
  bool collecting() const {
    return phase_ == Phase::Baseline || phase_ == Phase::Rise ||
           phase_ == Phase::Confirm;
  }
  // One sample of the move, past the reversal zone, while collecting().
  // Samples up to the one that reaches the stop rise go to the fit; later
  // ones are the confirmation travel. True when the move must stop now: at
  // the stop rise, or at the end of the confirmation travel. Until the
  // baseline is known, and always, the torque limit is the safety stop.
  bool sample(const Sample& s);
  // The load rose by the stop setting: a contact point was met.
  bool triggered() const {
    return phase_ == Phase::Confirm || phase_ == Phase::Contact;
  }
  // The outcome, once the move has ended: the fit's status name,
  // "no_contact" or "too_long". `ok` is true when `r` holds a contact point.
  // `shape`, when given, gets what the checks and the debug view need.
  const char* result(FitResult& r, bool& ok,
                     ReadingShape* shape = nullptr) const;

 private:
  enum class Phase : uint8_t {
    Ended,     // takes no samples, and the stop rise was not reached
    Baseline,  // the first degree: the mean load is the baseline
    Rise,      // waits for the load to rise by the stop setting
    Confirm,   // the confirmation travel, past the stop rise
    Contact    // takes no samples, and the stop rise was reached
  };
  void baselineSample(const Sample& s);
  bool riseSample(const Sample& s);
  void shapeOf(const FitResult& r, ReadingShape& shape) const;

  // The samples of the fit, then those of the confirmation travel.
  FitPoint points_[kFitMaxPoints];
  size_t n_ = 0;
  size_t nFit_ = 0;  // samples up to the one that reached the stop rise
  int32_t stopCounts_ = 0;
  int32_t confirmMdeg_ = 0;
  int32_t triggerMdeg_ = 0;
  uint32_t triggerSeq_ = 0;
  Phase phase_ = Phase::Ended;
  bool overflow_ = false;  // more samples than the fit can hold
  int32_t baseStartMdeg_ = 0;
  int32_t baseN_ = 0;
  int64_t baseSum_ = 0;
  int32_t baseCounts_ = 0;
};

}  // namespace safecracker
