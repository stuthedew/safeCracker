// Assertions (Power of Ten, rule 5: https://spinroot.com/gerard/pdf/P10.pdf).
// An assertion states something that is true whenever the code is correct.
// It is not a check of outside input: a bad command or a bad sensor value is
// refused or raised as a fault, never asserted.
//
// A failed assertion is a panic. On the robot the panic handler restarts the
// firmware, and the initial state after a panic is Aborted with the driver
// disabled (docs/firmware-architecture.md, "Coding rules" and "Initial
// state"). Each layer supplies assertFailed: the Target layer calls abort(),
// the Simulation layer prints the place and ends the program.
#pragma once

namespace safecracker {

[[noreturn]] void assertFailed(const char* file, int line);

}  // namespace safecracker

#define SAFECRACKER_ASSERT(cond) \
  ((cond) ? static_cast<void>(0) \
          : ::safecracker::assertFailed(__FILE__, __LINE__))
