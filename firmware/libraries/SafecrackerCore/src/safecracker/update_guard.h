// Decides whether a new firmware image is kept. Design: "Firmware update",
// steps 4 and 6 to 8.
//
// A new image starts as pending verification. Within the confirmation window
// it must pass the checks below and is then confirmed. If the window ends
// first, the robot goes back to the previous firmware. The calls that mark
// the image and restart the chip belong to the Target layer; this class only
// decides, so that every path is tested on the host.
#pragma once

#include <stdint.h>

#include "safecracker/hal.h"

namespace safecracker {

// ESPHome's default for the same decision: "The amount of time after which
// the boot is considered successful. Defaults to 1min" (ESPHome safe mode).
constexpr int64_t kUpdateConfirmUs = 60'000'000;

// Stored before the restart that follows an image written over Wi-Fi, and
// removed when that image is confirmed. It is not a setting: the host cannot
// read or write it.
inline constexpr char kUpdateMarkKey[] = "upd_wifi";

enum class UpdateVerdict : uint8_t {
  None,      // nothing to decide
  Waiting,   // inside the window, a check has not passed yet
  Confirm,   // mark the running image valid, then call confirmed()
  RollBack,  // mark it invalid and restart into the previous firmware
};

// What the host is told about the last update.
enum class UpdateResult : uint8_t { None, Pending, Confirmed, RolledBack };
const char* updateResultName(UpdateResult r);

// The firmware's diagnostics of itself. A missing sensor or motor supply is
// not among them: an upload on the bench must not send a good firmware back
// (design, "Update sequence").
struct UpdateChecks {
  bool settingsReadable;  // the settings store answered at start-up
  bool tasksRunning;      // every task has run since start-up
  bool wifiOnline;        // counted only for an image that arrived over Wi-Fi
};

class UpdateGuard {
 public:
  UpdateGuard(Clock& clock, SettingsStore& store);

  // At start-up, before the motor driver can be enabled (it may write the
  // store). `pendingVerify`: the running image awaits confirmation.
  // `otherImageInvalid`: the bootloader's record holds an image that did not
  // confirm itself, so the robot went back to this one. Espressif's OTA
  // example reads the same record to report that "The firmware has been
  // rolled back to the previous version" (native_ota_example.c).
  void begin(bool pendingVerify, bool otherImageInvalid);
  // Step 4: after an image has been written over Wi-Fi, before the restart.
  Status imageWrittenOverWifi();
  // On every pass of the main loop.
  UpdateVerdict tick(const UpdateChecks& checks);
  // After the Target layer has marked the image valid.
  void confirmed();

  // True from begin() until the image is confirmed. The motor driver stays
  // disabled meanwhile, because confirming writes flash.
  bool pending() const { return result_ == UpdateResult::Pending; }
  bool arrivedOverWifi() const { return overWifi_; }
  UpdateResult result() const { return result_; }

 private:
  Clock& clock_;
  SettingsStore& store_;
  int64_t startUs_ = 0;
  bool overWifi_ = false;
  UpdateResult result_ = UpdateResult::None;
};

}  // namespace safecracker
