// Target layer: firmware update over Wi-Fi, and the confirmation of a new
// image (docs/firmware-architecture.md, "Firmware update").
//
// The image is received by the ArduinoOTA library of the Arduino core. The
// decisions are in the Core, where they are tested on the host: UpdateGuard
// decides whether a new image is kept, and the Machine decides when an
// update may begin. The image is received on the Communication task; every
// call to the Machine runs on the Procedure task (MachineCalls). Nothing in
// this file has run on a board; firmware/README.md lists the on-target
// checks.
#pragma once

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <SafecrackerCore.h>
#include <Update.h>
#include <esp_ota_ops.h>

#include "target_net.h"

// The public half of the key that signs update images. tools/build.sh
// writes the header from the key on the building computer.
#if __has_include("update_public_key.h")
#include "update_public_key.h"
#else
#define SAFECRACKER_UPDATE_KEY 0
#endif
#if SAFECRACKER_UPDATE_KEY && !defined(UPDATE_SIGN)
#error \
    "Build with firmware/tools/build.sh, or the image signature is not checked"
#endif

namespace target {

// A new image starts as pending verification: the bootloader goes back to
// the previous firmware unless this one confirms itself (ESP-IDF, "App
// rollback").
inline bool imagePendingVerify() {
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) ==
             ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

// The bootloader marks an image that restarted before it confirmed itself,
// and an image that sent the robot back itself, as invalid. ESP-IDF "Returns
// last partition with invalid state (ESP_OTA_IMG_INVALID or
// ESP_OTA_IMG_ABORTED)" (esp_ota_ops.h). The record stays until the next
// update is written over that image.
inline bool otherImageInvalid() {
  return esp_ota_get_last_invalid_partition() != nullptr;
}

inline const char* otaErrorName(ota_error_t e) {
  switch (e) {
    case OTA_AUTH_ERROR:
      return "auth";
    case OTA_BEGIN_ERROR:
      return "begin";
    case OTA_CONNECT_ERROR:
      return "connect";
    case OTA_RECEIVE_ERROR:
      return "receive";
    case OTA_END_ERROR:
      // The signature is checked when the last byte is in. A failed check
      // leaves the running firmware as the one that starts (Updater.cpp).
      return Update.getError() == UPDATE_ERROR_SIGN ? "signature" : "end";
  }
  return "unknown";
}

class OtaUpdate {
 public:
  OtaUpdate(MachineCalls& machine, safecracker::UpdateGuard& guard,
            safecracker::Lockable& flashMutex)
      : machine_(machine), guard_(guard), flashMutex_(flashMutex) {}

  // At start-up, after Machine::begin(). `settingsReadable`: the settings
  // store opened.
  void begin(bool settingsReadable) {
    settingsReadable_ = settingsReadable;
    machine_.setUpdateKey(keyId());
    guard_.begin(imagePendingVerify(), otherImageInvalid());
    if (guard_.pending()) {
      // Confirming writes flash, so the driver stays disabled until then.
      machine_.holdStart("update_pending");
    }
    machine_.onUpdateResult(guard_.result());
    // Only the firmware's own code announces the robot on the network.
    ArduinoOTA.setMdnsEnabled(false);
#if SAFECRACKER_UPDATE_KEY
    // Only an image signed with the private half of this key is installed.
    // The verifier is made here and not at static start-up, because it
    // parses the key with mbed TLS.
    static UpdaterECDSAVerifier verifier(kUpdatePublicKey,
                                         sizeof(kUpdatePublicKey), HASH_SHA256);
    ArduinoOTA.setSignature(&verifier);
#endif
    // No update password is set: the signature decides what is installed
    // (design, "Update signature"). onPrepare runs "before the updater
    // begins receiving data" (ArduinoOTA.h), so before the first flash
    // write.
    //
    // The state machine can leave Idle between the last look at
    // updateAllowed() and this call, on its own task. It then refuses, and
    // the update is called off in onStart, which runs after the updater's
    // begin() and before any byte is received. After abort() the updater
    // has no size left and counts as finished (Update.h, isFinished():
    // "_progress == _size"), so ArduinoOTA's receive loop does not run and
    // nothing is written. Its end() then fails, and ArduinoOTA reports an
    // end error (ArduinoOTA.cpp, _runUpdate).
    ArduinoOTA.onPrepare([this]() { begun_ = machine_.updateBegin(); });
    ArduinoOTA.onStart([this]() {
      if (!begun_) {
        Update.abort();
      }
    });
    ArduinoOTA.onProgress([this](unsigned int done, unsigned int total) {
      machine_.updateProgress(done, total);
    });
    ArduinoOTA.onEnd([this]() {
      // Step 4. The flash mutex is still held from updateBegin(). Without
      // the mark the new image is confirmed without the Wi-Fi check.
      if (guard_.imageWrittenOverWifi() != safecracker::Status::Ok) {
        log_e("update: the Wi-Fi mark was not stored");
      }
      machine_.updateEnd(true, nullptr);  // ArduinoOTA restarts the chip next
    });
    ArduinoOTA.onError(
        [this](ota_error_t e) { machine_.updateEnd(false, otaErrorName(e)); });
  }

  // The fingerprint of the update key, or nullptr without one.
  static const char* keyId() {
#if SAFECRACKER_UPDATE_KEY
    return SAFECRACKER_UPDATE_KEY_ID;
#else
    return nullptr;
#endif
  }
  const char* resultName() const {
    return safecracker::updateResultName(guard_.result());
  }

  // On every pass of the Communication task. While an image is received
  // this call does not return and no host line is read; the Procedure task
  // carries on, and the `update` lines are sent from the callbacks
  // (MachineCalls).
  // `updateAllowed` is the Machine's updateAllowed() as the Procedure task
  // last saw it, and `tasksRan` says that the Procedure, Encoder and Load
  // cell tasks have each made a full pass.
  void service(bool wifiOnline, bool updateAllowed, bool tasksRan) {
    confirmOrRollBack(wifiOnline, tasksRan);
    // The update service exists only while an update may begin. Outside
    // Idle, Stopped and Aborted its port is closed, so an invitation is not
    // kept for later.
    if (SAFECRACKER_UPDATE_KEY == 0 || !wifiOnline || !updateAllowed) {
      stop();  // a firmware built without the key takes no update over Wi-Fi
      return;
    }
    if (!running_) {
      ArduinoOTA.begin();
      running_ = true;
    }
    ArduinoOTA.handle();
  }

 private:
  void stop() {
    if (running_) {
      ArduinoOTA.end();
      running_ = false;
    }
  }

  void confirmOrRollBack(bool wifiOnline, bool tasksRan) {
    // "Every task has run": this call is the Communication task running,
    // and the Procedure task reports its first full pass. The Encoder and
    // Load cell tasks will report in when they exist.
    const safecracker::UpdateChecks checks{settingsReadable_, tasksRan,
                                           wifiOnline};
    const safecracker::UpdateVerdict verdict = guard_.tick(checks);
    if (verdict == safecracker::UpdateVerdict::Confirm) {
      flashMutex_.lock();
      const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
      if (err == ESP_OK) {
        guard_.confirmed();
      }
      flashMutex_.unlock();
      if (err == ESP_OK) {
        machine_.holdStart(nullptr);
        machine_.onUpdateResult(guard_.result());
        setDiscoveryUpdate(resultName());
      }
    } else if (verdict == safecracker::UpdateVerdict::RollBack &&
               !rollBackFailed_) {
      log_e("update: not confirmed in time, back to the previous firmware");
      // Returns only if it failed, for example with no other valid image.
      // The firmware then carries on, still not confirmed.
      (void)esp_ota_mark_app_invalid_rollback_and_reboot();
      rollBackFailed_ = true;
    }
  }

  MachineCalls& machine_;
  safecracker::UpdateGuard& guard_;
  safecracker::Lockable& flashMutex_;
  bool settingsReadable_ = false;
  bool running_ = false;
  bool begun_ = false;
  bool rollBackFailed_ = false;
};

}  // namespace target
