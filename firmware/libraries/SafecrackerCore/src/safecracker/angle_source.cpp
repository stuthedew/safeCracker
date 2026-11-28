#include "safecracker/angle_source.h"

#include "safecracker/assert.h"

namespace safecracker {

StepAngle::StepAngle(StepperDriver& stepper, int32_t stepsPerRev)
    : stepper_(stepper), stepsPerRev_(stepsPerRev) {
  // read() gives a count below stepsPerRev in 16 bits.
  SAFECRACKER_ASSERT(stepsPerRev > 0 && stepsPerRev <= 65535);
}

Status StepAngle::read(uint16_t& counts) {
  SAFECRACKER_ASSERT(stepsPerRev_ > 0);  // divisor
  const int32_t inTurn = stepper_.pulsePosition() % stepsPerRev_;
  counts = static_cast<uint16_t>(inTurn < 0 ? inTurn + stepsPerRev_ : inTurn);
  SAFECRACKER_ASSERT(counts < stepsPerRev_);
  return Status::Ok;
}

}  // namespace safecracker
