// Where the dial angle comes from: the angle sensor, or a stand-in that
// takes it from the step pulse counter (docs/firmware-architecture.md,
// "Dial angle from the step count").
#pragma once

#include <atomic>

#include "safecracker/hal.h"

namespace safecracker {

// Stand-in angle sensor for a robot without one: the angle is the count of
// step pulses that have left the step pin. LinuxCNC does the same for its
// stepper machines, where "the motors run open-loop (no feedback comes back
// from the motors)" (Stepper Configuration): the step generator "Captures
// position feedback value from the high speed code and makes it available
// on a pin" (stepgen, capture-position). The count shows where the motor was
// told to go, not where the dial is: a stalled motor or a slipping gripper
// does not show.
//
// One count is one microstep, and the count rises with forward steps.
class StepAngle : public AngleSensor {
 public:
  StepAngle(StepperDriver& stepper, int32_t stepsPerRev);

  const char* name() const override { return "steps"; }
  uint32_t countsPerRev() const override {
    return static_cast<uint32_t>(stepsPerRev_);
  }
  Status configure(int32_t filter) override {
    (void)filter;
    return Status::Ok;
  }
  Status read(uint16_t& counts) override;
  Status selfTest() override { return Status::Ok; }
  bool fromSteps() const override { return true; }

 private:
  StepperDriver& stepper_;
  int32_t stepsPerRev_;
};

// The angle sensor the firmware uses: the real one, or the stand-in when
// the robot setting angle_src says so. Chosen once, when the state machine
// begins and before any task reads it. A missing sensor never switches the
// robot to the stand-in by itself.
class AngleSource : public AngleSensor {
 public:
  AngleSource(AngleSensor& sensor, AngleSensor& steps)
      : sensor_(sensor), steps_(steps) {}

  void useSteps(bool on) { useSteps_.store(on); }

  const char* name() const override { return now().name(); }
  uint32_t countsPerRev() const override { return now().countsPerRev(); }
  Status configure(int32_t filter) override { return now().configure(filter); }
  Status read(uint16_t& counts) override { return now().read(counts); }
  Status selfTest() override { return now().selfTest(); }
  const char* problem() const override { return now().problem(); }
  bool fromSteps() const override { return useSteps_.load(); }

 private:
  AngleSensor& now() const { return useSteps_.load() ? steps_ : sensor_; }

  AngleSensor& sensor_;
  AngleSensor& steps_;
  std::atomic<bool> useSteps_{false};
};

}  // namespace safecracker
