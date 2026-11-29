#include "safecracker/faults.h"

#include "safecracker/assert.h"

namespace safecracker {

const char* faultCode(Fault f) {
  SAFECRACKER_ASSERT(f < Fault::Count);
  switch (f) {
    case Fault::None:
      return "none";
    case Fault::TorqueLimit:
      return "torque_limit";
    case Fault::FollowingError:
      return "following_error";
    case Fault::LoadCellData:
      return "load_cell_data";
    case Fault::Encoder:
      return "encoder";
    case Fault::Driver:
      return "driver";
    case Fault::DriverComm:
      return "driver_comm";
    case Fault::SampleLog:
      return "sample_log";
    case Fault::MotionTimeout:
      return "motion_timeout";
    case Fault::StopButton:
      return "stop_button";
    case Fault::ResetReason:
      return "reset_reason";
    case Fault::SelfTest:
      return "self_test";
    case Fault::Tare:
      return "tare";
    case Fault::DriverSettings:
      return "driver_settings";
    case Fault::StepGenerator:
      return "step_generator";
    case Fault::LcNoise:
      return "lc_noise";
    case Fault::RunStore:
      return "run_store";
    case Fault::Count:
      break;
  }
  return "?";
}

}  // namespace safecracker
