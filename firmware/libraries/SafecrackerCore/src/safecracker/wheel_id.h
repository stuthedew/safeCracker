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
//    still shows the low point: that is the rule that puts a position in the
//    low area (low_point.h, IEEE Std 181's 50% reference level). Above it,
//    the test reads high.
//  - The gate belongs to the one tested wheel whose test reads high. None,
//    or more than one, is not a clear result.
WheelIdResult identifyWheel(const int32_t* width, const bool* tested, int n,
                            int32_t high, int32_t lowest);

}  // namespace safecracker
