// safeCracker robot firmware for the Arduino Nano ESP32.
// Design: docs/firmware-architecture.md. Build: firmware/README.md.
//
// This sketch is the Target layer. The logic is in the SafecrackerCore
// library, which also builds for the host. At this bring-up step everything
// runs in the Arduino loop task, the network included; the Encoder, Load
// cell, Procedure, Communication and Storage tasks arrive with the device
// drivers. Until then a stalled TCP client can hold the loop for seconds
// (NetworkClient::write retries), which is acceptable only because no motor
// driver is fitted to this build.
#include <SafecrackerCore.h>
#include <SafecrackerDevices.h>
#include <safecracker/devices/sample_ring.h>
#include <safecracker/devices/tmc2209.h>

#include "target_bringup.h"
#include "target_net.h"
#include "target_ota.h"

#if __has_include("fw_version.h")
#include "fw_version.h"  // written by tools/build.sh from `git describe`
#else
#define SAFECRACKER_FW_VERSION "unversioned"
#endif

namespace {

// The sample ring in RAM, 512 slots, until the FRAM chip is connected with
// the FreeRTOS tasks (docs/firmware/sample-log.md).
constexpr uint32_t kLogSlots = 512;

target::EspClock espClock;
target::NoLock spinlock;
target::NoLock flashMutex;
target::NoLock logLock;
target::NvsStore store;
target::NvsCredentials credentials;
target::HostNames names;
target::UsbPort usb;
target::EspWifi wifi;
target::TcpServer tcp;
target::NetworkWatch network;
target::NoAngleSensor angleSensor;
target::NoLoadCell loadCell;
target::NoStepper stepper;
safecracker::LinkSwitch links;
uint8_t logBuffer[safecracker::kRingBase + kLogSlots * safecracker::kSlotBytes];
safecracker::MemoryStore logStore(logBuffer, sizeof(logBuffer));
safecracker::SampleRing sampleLog(logStore, logLock, "ram", false);
safecracker::Sampler sampler(stepper, angleSensor, sampleLog, spinlock);
safecracker::Machine machine(
    safecracker::Machine::Deps{espClock, stepper, angleSensor, loadCell,
                               sampleLog, store, links, sampler, flashMutex},
    safecracker::MachineConfig{
        board::kStepsPerRev, SAFECRACKER_FW_VERSION, false, board::kMotor,
        safecracker::tmc2209::maxRunCurrentMa(board::kDriverSenseMilliohm)});
safecracker::HostName hostName(safecracker::HostName::Deps{
    names, names, stepper, flashMutex});
safecracker::ImprovSerial wifiSetup(
    safecracker::ImprovSerial::Deps{espClock, wifi, credentials, usb, stepper,
                                    flashMutex, hostName},
    safecracker::DeviceInfo{"safeCracker", SAFECRACKER_FW_VERSION,
                            "Arduino Nano ESP32", hostName.name()});
safecracker::UpdateGuard updateGuard(espClock, store);
target::OtaUpdate otaUpdate(machine, updateGuard, flashMutex);
size_t usbLink = 0;

}  // namespace

// The place of a failed assertion. __NOINIT_ATTR memory is "not ... initialized
// at startup and should keep its value after software restart" (ESP-IDF,
// memory types). After a power-on it holds anything, so it is read only
// through assertPlace(), which checks it.
__NOINIT_ATTR safecracker::AssertRecord assertRecord;

// Target layer: what a failed assertion does (docs/firmware-architecture.md,
// "Assertions"). In order: the driver's enable line goes to disabled, the
// place is stored for the next start, and abort() runs the ESP-IDF panic
// handler, which prints, saves a core dump and restarts the chip. The
// firmware then starts in Aborted because the reset reason is a panic.
namespace safecracker {
void assertFailed(const char* file, int line) {
  target::disableDriverNow();
  recordAssert(assertRecord, file, line);
  log_e("assertion failed: %s:%d", file, line);
  abort();
}
}  // namespace safecracker

// The Arduino core confirms a new image by itself at start-up unless this
// returns true: "delay verification and handle it manually later"
// (esp32-hal-misc.c). The firmware confirms it in OtaUpdate::service().
extern "C" bool verifyRollbackLater() { return true; }

void setup() {
  stepper.begin();  // F10: the driver is disabled before anything else
  Serial.begin(115200);
  // Without the store every setting reads as not set.
  const bool settingsReadable = store.begin();
  usbLink = links.add(usb);  // the first link is the active one until a hello
  tcp.addTo(links);
  // A failed assertion is reported once, after the restart it caused.
  char place[safecracker::kAssertPlaceMax];
  const safecracker::ResetReason reason = target::resetReason();
  const bool asserted =
      reason == safecracker::ResetReason::Panic &&
      safecracker::assertPlace(assertRecord, place, sizeof(place));
  safecracker::clearAssert(assertRecord);
  safecracker::RecoveryReport logReport{};
  if (sampleLog.open(logReport) != safecracker::Status::Ok) {
    log_e("the sample ring did not open");  // every append is then refused
  }
  machine.begin(reason, asserted ? place : nullptr);
  otaUpdate.begin(settingsReadable);
  // A robot that cannot start Wi-Fi still answers over USB (F11: USB is the
  // backup link).
  // The stored host name, or the default for a robot that was never named.
  (void)names.begin();
  hostName.begin();
  if (wifi.begin(hostName.name())) {
    (void)credentials.begin();
    if (target::startDiscovery(hostName.name(), SAFECRACKER_FW_VERSION,
                               target::OtaUpdate::keyId(),
                               otaUpdate.resultName())) {
      names.watch();
    }
    wifiSetup.begin();  // joins the stored network, if there is one
  }
}

void loop() {
  usb.service(wifiSetup, machine, usbLink);
  tcp.service(machine, links);
  wifiSetup.tick();
  (void)hostName.tick();
  network.service(wifi, tcp, machine, hostName.name());
  otaUpdate.service(wifi.online());
  machine.tick();
  delay(1);
}
