// safeCracker robot firmware for the Arduino Nano ESP32.
// Design: docs/firmware-architecture.md. Build: firmware/README.md.
//
// This sketch is the Target layer. The logic is in the SafecrackerCore
// library, which also builds for the host. At this bring-up step everything
// runs in the Arduino loop task; the Encoder, Load cell, Procedure,
// Communication and Storage tasks arrive with the device drivers.
#include <SafecrackerCore.h>
#include <sc/ramlog.h>

#include "target_bringup.h"

#if __has_include("fw_version.h")
#include "fw_version.h"  // written by tools/build.sh from `git describe`
#else
#define SC_FW_VERSION "unversioned"
#endif

namespace {

constexpr uint32_t kLogSamples = 512;

target::EspClock espClock;
target::NoLock spinlock;
target::NoLock flashMutex;
target::NvsStore store;
target::UsbLink usb;
target::NoAngleSensor angleSensor;
target::NoLoadCell loadCell;
target::NoStepper stepper;
sc::Sample logBuffer[kLogSamples];
sc::RamLog sampleLog(logBuffer, kLogSamples);
sc::Sampler sampler(stepper, angleSensor, sampleLog, spinlock);
sc::Machine machine(sc::Machine::Deps{espClock, stepper, angleSensor, loadCell,
                                      sampleLog, store, usb, sampler,
                                      flashMutex},
                    sc::MachineConfig{board::kStepsPerRev, SC_FW_VERSION,
                                      false});

}  // namespace

// Target layer: a failed assertion is a panic (sc/assert.h). abort() runs the
// ESP-IDF panic handler, which restarts the chip; the firmware then starts in
// Aborted because the reset reason is a panic.
namespace sc {
void assertFailed(const char* file, int line) {
  log_e("assertion failed: %s:%d", file, line);
  abort();
}
}  // namespace sc

void setup() {
  stepper.begin();  // F10: the driver is disabled before anything else
  Serial.begin(115200);
  (void)store.begin();  // without it every setting reads as not set
  machine.begin(target::resetReason());
}

void loop() {
  const char* line = nullptr;
  size_t len = 0;
  while (usb.readLine(line, len)) {
    machine.handleLine(line, len);
  }
  machine.tick();
  delay(1);
}
