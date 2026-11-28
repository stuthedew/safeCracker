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
#include <sc/ramlog.h>

#include "target_bringup.h"
#include "target_net.h"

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
target::NvsCredentials credentials;
target::UsbPort usb;
target::EspWifi wifi;
target::TcpServer tcp;
target::NetworkWatch network;
target::NoAngleSensor angleSensor;
target::NoLoadCell loadCell;
target::NoStepper stepper;
sc::LinkSwitch links;
sc::Sample logBuffer[kLogSamples];
sc::RamLog sampleLog(logBuffer, kLogSamples);
sc::Sampler sampler(stepper, angleSensor, sampleLog, spinlock);
sc::Machine machine(sc::Machine::Deps{espClock, stepper, angleSensor, loadCell,
                                      sampleLog, store, links, sampler,
                                      flashMutex},
                    sc::MachineConfig{board::kStepsPerRev, SC_FW_VERSION,
                                      false});
sc::ImprovSerial wifiSetup(sc::ImprovSerial::Deps{espClock, wifi, credentials,
                                                  usb, stepper, flashMutex},
                           sc::DeviceInfo{"safeCracker", SC_FW_VERSION,
                                          "Arduino Nano ESP32",
                                          target::kHostName});
size_t usbLink = 0;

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
  (void)store.begin();       // without it every setting reads as not set
  usbLink = links.add(usb);  // the first link is the active one until a hello
  tcp.addTo(links);
  machine.begin(target::resetReason());
  // A robot that cannot start Wi-Fi still answers over USB (F11: USB is the
  // backup link).
  if (wifi.begin()) {
    (void)credentials.begin();
    (void)target::startDiscovery(SC_FW_VERSION);
    wifiSetup.begin();  // joins the stored network, if there is one
  }
}

void loop() {
  usb.service(wifiSetup, machine, usbLink);
  tcp.service(machine, links);
  wifiSetup.tick();
  network.service(wifi, tcp, machine);
  machine.tick();
  delay(1);
}
