// Target layer: the clock, the settings store, the reset reason and what a
// failed assertion does to the driver's enable line
// (docs/firmware-architecture.md, "Firmware parts"). target_net.h holds the
// USB port and the network, target_tmc2209.h the motor driver.
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <SafecrackerCore.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <esp_timer.h>

#include "board_nano_carrier.h"

namespace target {

class EspClock : public safecracker::Clock {
 public:
  int64_t nowUs() const override { return esp_timer_get_time(); }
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

// Drives the driver's enable line to its disabled level with nothing in
// between. For the failed-assertion handler, which must not rely on any
// object's state.
inline void disableDriverNow() { digitalWrite(board::kPinEnableCommand, HIGH); }

// The same from an interrupt service routine: one register write and no
// log line.
inline void disableDriverFromIsr() {
  (void)gpio_set_level(
      static_cast<gpio_num_t>(digitalPinToGPIONumber(board::kPinEnableCommand)),
      1);
}

// The restart the host asked for (`restart`). The Communication task calls
// it after it has given the queued lines to the links. The state machine
// accepts the command only with the driver disabled, and the enable line is
// driven to disabled here once more. The wait is the Arduino core's own
// before the restart that ends an update over Wi-Fi: "let serial/network
// finish tasks", delay(100) (ArduinoOTA.cpp, core 3.3.13).
[[noreturn]] inline void restartForHost() {
  disableDriverNow();
  log_i("restart on the host's command");
  delay(100);
  ESP.restart();
  for (;;) {
  }
}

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

// The chip's own reset reason, finer than ResetReason, as the reset_reason
// fault's `why`. The names follow esp_reset_reason_t (ESP-IDF v5.5,
// esp_system.h): ESP_RST_INT_WDT "interrupt watchdog", ESP_RST_TASK_WDT
// "task watchdog", ESP_RST_WDT "other watchdogs", ESP_RST_EXT "external
// pin", ESP_RST_USB "USB peripheral", ESP_RST_PWR_GLITCH "power glitch
// detected", ESP_RST_CPU_LOCKUP "CPU lock up (double exception)".
inline const char* resetDetail() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return "power_on";
    case ESP_RST_EXT:
      return "reset_pin";
    case ESP_RST_SW:
      return "software";
    case ESP_RST_PANIC:
      return "panic";
    case ESP_RST_INT_WDT:
      return "interrupt_watchdog";
    case ESP_RST_TASK_WDT:
      return "task_watchdog";
    case ESP_RST_WDT:
      return "other_watchdog";
    case ESP_RST_DEEPSLEEP:
      return "deep_sleep";
    case ESP_RST_BROWNOUT:
      return "brownout";
    case ESP_RST_SDIO:
      return "sdio";
    case ESP_RST_USB:
      return "usb";
    case ESP_RST_JTAG:
      return "jtag";
    case ESP_RST_EFUSE:
      return "efuse_error";
    case ESP_RST_PWR_GLITCH:
      return "power_glitch";
    case ESP_RST_CPU_LOCKUP:
      return "cpu_lockup";
    default:
      return "unknown";
  }
}

}  // namespace target
