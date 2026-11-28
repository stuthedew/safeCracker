// Target layer of the motor driver package: the TMC2209's UART, the enable
// line, the motor-supply and DIAG inputs, and step pulses from
// FastAccelStepper on the RMT peripheral. The logic is in
// <safecracker/devices/tmc2209.h>; this file only reaches the hardware.
// Decisions and sources: docs/firmware/motor-driver.md. Compiles; has not
// run on a board. The Integration thread connects it to the sketch.
#pragma once
#include <Arduino.h>
#include <FastAccelStepper.h>
#include <SafecrackerCore.h>
#include <driver/pulse_cnt.h>
#include <safecracker/devices/tmc2209.h>

namespace target {

// UART1 on D0 and D1. UART0 is the ESP-IDF console's port, so its output
// cannot reach the driver's line once these pins belong to UART1.
class Tmc2209Uart : public safecracker::Tmc2209Port {
 public:
  // Marlin talks to TMC drivers on a hardware serial port at 115200 baud
  // (Marlin/src/module/stepper/trinamic.cpp, TMC_BAUD_RATE).
  static constexpr uint32_t kBaud = 115200;
  void begin();
  void discardInput() override;
  void waitIdle() override;
  void send(const uint8_t* data, size_t len) override;
  size_t receive(uint8_t* out, size_t len, uint32_t timeoutUs) override;
  void setEnable(bool enabled) override;
  bool enableLineHigh() override;
  int32_t supplySenseMv() override;
  bool diagHigh() override;

 private:
  int enableGpio_ = -1;
};

// FastAccelStepper with the RMT driver, asked for by name and checked
// (docs/firmware-architecture.md, "Step pulse generation"). The enable pin
// is not given to the library. The steps that left the pin are counted by
// an ESP-IDF pulse counter unit: FastAccelStepper 2.0.1 removes its own
// attachToPulseCounter() on ESP-IDF 5.5 and later (pd_config_idf5.h), and
// Arduino core 3.3.13 is built on ESP-IDF 5.5.
class FasStepGenerator : public safecracker::StepGenerator {
 public:
  // False if the library did not give the RMT driver or the pulse counter
  // did not start.
  bool begin();
  bool ready() const override {
    return stepper_ != nullptr && pcnt_ != nullptr;
  }
  safecracker::Status setSpeedInMilliHz(uint32_t mHz) override;
  safecracker::Status setAcceleration(uint32_t stepsPerS2) override;
  safecracker::Status move(int32_t steps) override;
  safecracker::Status run(bool forward) override;
  void stopMove() override;
  void forceStop() override;
  bool isRunning() const override;
  int32_t pulseCount() const override;

 private:
  bool startPulseCounter(int stepGpio, int dirGpio);
  void applyIfMoving();
  FastAccelStepperEngine engine_;
  FastAccelStepper* stepper_ = nullptr;
  pcnt_unit_handle_t pcnt_ = nullptr;
};

// The driver module with its hardware.
class MotorDriver {
 public:
  MotorDriver();
  // Pins, UART and step generator. False if the step generator is not
  // ready; the driver then refuses to enable.
  bool begin();
  safecracker::Tmc2209& driver() { return driver_; }

 private:
  Tmc2209Uart uart_;
  FasStepGenerator steps_;
  safecracker::Tmc2209 driver_;
};

}  // namespace target
