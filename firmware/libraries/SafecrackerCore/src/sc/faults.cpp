#include "sc/faults.h"

#include "sc/assert.h"

namespace sc {

const char* faultCode(Fault f) {
  SC_ASSERT(f < Fault::Count);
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
    case Fault::Count:
      break;
  }
  return "?";
}

}  // namespace sc
