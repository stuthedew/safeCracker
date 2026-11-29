// Which wheel a gate number belongs to (phase 6, Wheel identification).
// Rules and sources: docs/firmware/dialing-procedure.md, "6. Wheel
// identification".
//
// "In each test combination, we dial the low point on two of the wheels but
// some number other than the low point on the wheel under test. We should
// measure a higher relative fence depth with the test combination that moves
// the largest wheel away from the discovered low point" (Blaze 2004,
// pp. 28-29). The Sparrows manual reads the same test as low or high: "If the
// contact points still read low then it is the first wheel that is
// indicating #82. If it is high it will be the second wheel" (p. 10).
#pragma once
#include <stdint.h>

#include "safecracker/moves.h"

namespace safecracker {

struct WheelIdResult {
  // True: exactly one tested wheel no longer shows the low point.
  bool clear = false;
  int wheel = 0;     // that wheel, 1 to the wheel count, when clear
  int32_t half = 0;  // the level that divides low from high
};

// Sorts the test of each wheel into low or high.
//  - `width[i]` is the contact region width of the test of wheel i + 1, and
//    `tested[i]` whether that wheel was tested; `n` is the wheel count.
//  - `high` is the Mapping's high level and `lowest` the narrowest width of
//    the Narrowing that gave the gate number.
//  - A test whose width is at or below the level halfway between the two
//    still shows the low point; above it, the test reads high. Halfway is
//    the Bayes decision between two known levels with the same normal
//    noise, equal priors and equal costs: decide the upper one when
//    y > sigma^2 ln(eta) / mu + mu / 2 with eta = 1 (S. H. Chan, Purdue
//    ECE 645 lecture 1, Example 3). Moore (US 4,803,860) judges the same
//    test against the low reading and the reference one.
//  - The gate belongs to the one tested wheel whose test reads high. None,
//    or more than one, is not a clear result.
WheelIdResult identifyWheel(const int32_t* width, const bool* tested, int n,
                            int32_t high, int32_t lowest);

}  // namespace safecracker
