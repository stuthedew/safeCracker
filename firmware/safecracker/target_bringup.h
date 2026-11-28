// Target layer for the first bring-up step: "the board runs, reports its
// firmware version, and answers over USB" (docs/firmware-architecture.md,
// Next steps, step 2). The clock, the settings store and the USB link are
// real. The sensors and the motor driver are stand-ins that report "not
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

class EspClock : public sc::Clock {
 public:
  int64_t nowUs() const override { return esp_timer_get_time(); }
};

class NoLock : public sc::Lockable {
 public:
  void lock() override {}
  void unlock() override {}
};

// Robot settings in non-volatile storage, through the Preferences library.
class NvsStore : public sc::SettingsStore {
 public:
  bool begin() { return prefs_.begin("robot", false); }
  bool get(const char* key, int32_t& value) override {
    if (!prefs_.isKey(key)) {
      return false;
    }
    value = prefs_.getInt(key, 0);
    return true;
  }
  sc::Status put(const char* key, int32_t value) override {
    return prefs_.putInt(key, value) == sizeof(int32_t) ? sc::Status::Ok
                                                        : sc::Status::IoError;
  }
  sc::Status remove(const char* key) override {
    return (!prefs_.isKey(key) || prefs_.remove(key)) ? sc::Status::Ok
                                                      : sc::Status::IoError;
  }

 private:
  Preferences prefs_;
};

// JSON Lines on the USB serial port.
class UsbLink : public sc::HostLink {
 public:
  void writeLine(const char* line, size_t len) override {
    Serial.write(reinterpret_cast<const uint8_t*>(line), len);
    Serial.write('\n');
  }
  // Returns a complete line (without its newline) when one has arrived.
  bool readLine(const char*& line, size_t& len) {
    while (Serial.available() > 0) {
      const int c = Serial.read();
      if (c == '\n') {
        const bool ok = !overflow_;
        len = used_;
        used_ = 0;
        overflow_ = false;
        if (ok) {
          buf_[len] = '\0';
          line = buf_;
          return true;
        }
      } else if (used_ < sc::kMaxLine) {
        buf_[used_++] = static_cast<char>(c);
      } else {
        overflow_ = true;  // longer than 256 bytes: dropped up to the newline
      }
    }
    return false;
  }

 private:
  char buf_[sc::kMaxLine + 1];
  size_t used_ = 0;
  bool overflow_ = false;
};

class NoAngleSensor : public sc::AngleSensor {
 public:
  const char* name() const override { return "none"; }
  uint32_t countsPerRev() const override { return 4096; }
  sc::Status configure(int32_t) override { return sc::Status::IoError; }
  sc::Status read(uint16_t&) override { return sc::Status::IoError; }
  sc::Status selfTest() override { return sc::Status::IoError; }
};

class NoLoadCell : public sc::LoadCellAdc {
 public:
  const char* name() const override { return "none"; }
  sc::Status read(int32_t&) override { return sc::Status::IoError; }
  sc::Status selfTest() override { return sc::Status::IoError; }
};

// Holds the driver disabled. It refuses every enable and every move.
class NoStepper : public sc::StepperDriver {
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
  sc::Status doConfigure(const sc::DriverConfig&) override {
    return sc::Status::IoError;
  }
  sc::Status doEnable() override { return sc::Status::Refused; }
  void doDisable() override { digitalWrite(board::kPinEnableCommand, HIGH); }
  sc::Status doSetSpeed(uint32_t) override { return sc::Status::Refused; }
  sc::Status doSetAcceleration(uint32_t) override {
    return sc::Status::Refused;
  }
  sc::Status doMove(int32_t) override { return sc::Status::Refused; }
  sc::Status doRun(bool) override { return sc::Status::Refused; }
  void doStopMove() override {}
  void doForceStop() override {}
  bool doIsRunning() const override { return false; }
  int32_t doPulsePosition() const override { return 0; }
  sc::Status doReadStatus(sc::DriverStatus&) override {
    return sc::Status::IoError;
  }
  bool doStopButtonPressed() override { return false; }
};

inline sc::ResetReason resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return sc::ResetReason::PowerOn;
    case ESP_RST_SW:
      return sc::ResetReason::Software;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      return sc::ResetReason::Watchdog;
    case ESP_RST_PANIC:
      return sc::ResetReason::Panic;
    case ESP_RST_BROWNOUT:
      return sc::ResetReason::Brownout;
    default:
      return sc::ResetReason::Other;
  }
}

}  // namespace target
