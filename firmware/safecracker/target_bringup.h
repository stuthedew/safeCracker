// Target layer for the bring-up step: "the board runs, reports its firmware
// version, and answers over USB and then over Wi-Fi"
// (docs/firmware-architecture.md, Next steps, step 2). The clock and the
// settings store here are real, and target_net.h holds the USB port and the
// network. The sensors and the motor driver are stand-ins that report "not
// fitted", so the self-test fails and the state machine stays in Aborted
// with the driver disabled. Their real drivers and the FreeRTOS tasks come
// in the next steps.
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <SafecrackerCore.h>
#include <esp_system.h>
#include <esp_timer.h>

#include "board_nano_carrier.h"

namespace target {

class EspClock : public safecracker::Clock {
 public:
  int64_t nowUs() const override { return esp_timer_get_time(); }
};

class NoLock : public safecracker::Lockable {
 public:
  void lock() override {}
  void unlock() override {}
};

// Robot settings in non-volatile storage, through the Preferences library.
class NvsStore : public safecracker::SettingsStore {
 public:
  bool begin() { return prefs_.begin("robot", false); }
  bool get(const char* key, int32_t& value) override {
    if (!prefs_.isKey(key)) {
      return false;
    }
    value = prefs_.getInt(key, 0);
    return true;
  }
  safecracker::Status put(const char* key, int32_t value) override {
    return prefs_.putInt(key, value) == sizeof(int32_t)
               ? safecracker::Status::Ok
               : safecracker::Status::IoError;
  }
  safecracker::Status remove(const char* key) override {
    return (!prefs_.isKey(key) || prefs_.remove(key))
               ? safecracker::Status::Ok
               : safecracker::Status::IoError;
  }

 private:
  Preferences prefs_;
};

class NoAngleSensor : public safecracker::AngleSensor {
 public:
  const char* name() const override { return "none"; }
  uint32_t countsPerRev() const override { return 4096; }
  safecracker::Status configure(int32_t) override {
    return safecracker::Status::IoError;
  }
  safecracker::Status read(uint16_t&) override {
    return safecracker::Status::IoError;
  }
  safecracker::Status selfTest() override {
    return safecracker::Status::IoError;
  }
};

class NoLoadCell : public safecracker::LoadCellAdc {
 public:
  const char* name() const override { return "none"; }
  safecracker::Status read(int32_t&) override {
    return safecracker::Status::IoError;
  }
  safecracker::Status selfTest() override {
    return safecracker::Status::IoError;
  }
};

// Holds the driver disabled. It refuses every enable and every move.
class NoStepper : public safecracker::StepperDriver {
 public:
  // Until this runs the pin is an input, and the board's 4.7 kOhm pull-up
  // holds the EN line at the disabled level. The Espressif core ignores a
  // digitalWrite to a pin that is not yet an output (esp32-hal-gpio.c), so
  // the level is written straight after pinMode.
  void begin() {
    pinMode(board::kPinEnableCommand, OUTPUT);
    digitalWrite(board::kPinEnableCommand, HIGH);
    pinMode(board::kPinEnableSense, INPUT);
  }

 protected:
  safecracker::Status doConfigure(const safecracker::DriverConfig&) override {
    return safecracker::Status::IoError;
  }
  safecracker::Status doEnable() override {
    return safecracker::Status::Refused;
  }
  void doDisable() override { digitalWrite(board::kPinEnableCommand, HIGH); }
  safecracker::Status doSetSpeed(uint32_t) override {
    return safecracker::Status::Refused;
  }
  safecracker::Status doSetAcceleration(uint32_t) override {
    return safecracker::Status::Refused;
  }
  safecracker::Status doMove(int32_t) override {
    return safecracker::Status::Refused;
  }
  safecracker::Status doRun(bool) override {
    return safecracker::Status::Refused;
  }
  void doStopMove() override {}
  void doForceStop() override {}
  bool doIsRunning() const override { return false; }
  int32_t doPulsePosition() const override { return 0; }
  safecracker::Status doReadStatus(safecracker::DriverStatus&) override {
    return safecracker::Status::IoError;
  }
  bool doStopButtonPressed() override { return false; }
};

// Drives the driver's enable line to its disabled level with nothing in
// between. For the failed-assertion handler, which must not rely on any
// object's state.
inline void disableDriverNow() { digitalWrite(board::kPinEnableCommand, HIGH); }

inline safecracker::ResetReason resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return safecracker::ResetReason::PowerOn;
    case ESP_RST_SW:
      return safecracker::ResetReason::Software;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return safecracker::ResetReason::Watchdog;
    case ESP_RST_PANIC:
      return safecracker::ResetReason::Panic;
    case ESP_RST_BROWNOUT:
      return safecracker::ResetReason::Brownout;
    default:
      return safecracker::ResetReason::Other;
  }
}

}  // namespace target
