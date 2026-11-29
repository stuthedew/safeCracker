// Fault codes. One per row of the Faults table in
// docs/firmware-architecture.md, "Faults and stop", plus three that the
// state descriptions need (self-test, tare check, Clearing check). A new
// fault goes at the end, so the bits of the others stay as they are.
#pragma once
#include <stdint.h>

#include "safecracker/assert.h"

namespace safecracker {

enum class Fault : uint8_t {
  None = 0,
  TorqueLimit,  // sample further from the reference tare value than the limit
  FollowingError,  // pulse counter position minus encoder position over the
                   // limit
  LoadCellData,    // repeated bad samples, no data, or newest sample too old
  Encoder,         // magnet status, I2C error, or newest sample too old
  Driver,          // TMC2209 DRV_STATUS or GSTAT error flag
  DriverComm,      // register write or read not confirmed
  SampleLog,       // FRAM write failed its check
  MotionTimeout,   // a move ran longer than its expected time plus the margin
  StopButton,      // hardware Stop button: enable line and motor supply open
  ResetReason,     // watchdog reset, panic, brownout or unexplained restart
  SelfTest,        // self-test in Resetting or Unholding failed
  Tare,            // tare in Starting too far from the reference tare value
  DriverSettings,  // the driver refused its settings and wrote no register
  StepGenerator,   // the step pulse generator did not start, or refused a
                   // move or a speed
  LcNoise,         // load cell noise in Starting over its limit
  RunStore,        // the run's file could not be made in Starting
  Count
};

inline uint32_t faultBit(Fault f) {
  SAFECRACKER_ASSERT(f < Fault::Count);  // each fault has its own bit
  return 1u << static_cast<uint8_t>(f);
}

// Text code used in `evt` messages.
const char* faultCode(Fault f);

// Receives a fault from the task that detected it. Called from any task, so
// an implementation must be safe to call concurrently and must not block.
class FaultSink {
 public:
  virtual ~FaultSink() = default;
  virtual void faultRaised(Fault f) = 0;
};

}  // namespace safecracker
