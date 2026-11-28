// safeCracker robot firmware for the Arduino Nano ESP32.
// Design: docs/firmware-architecture.md. Build: firmware/README.md.
//
// This sketch is the Target layer. The logic is in the SafecrackerCore
// library, which also builds for the host. Two FreeRTOS tasks run it
// (target_tasks.h): the Procedure task owns the state machine, and the
// Communication task serves USB and Wi-Fi. A stalled TCP client can hold
// the Communication task for up to 10 s (NetworkClient::write retries 10
// times with a 1 s wait each); the Procedure task does not wait for it. The
// Encoder, Load cell and Storage tasks arrive with the device drivers.
#include <SafecrackerCore.h>
#include <SafecrackerDevices.h>
#include <safecracker/devices/sample_ring.h>
#include <safecracker/devices/tmc2209.h>

#include "target_bringup.h"
#include "target_net.h"
#include "target_ota.h"
#include "target_tasks.h"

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
target::NoLock spinlock;  // the Sampler's: one task uses it until the sensor
target::NoLock logLock;   // tasks exist, and so with the ring's lock
target::Mutex flashMutex;
target::ProcedureCalls procedureCalls;
target::OutboundLines outbound;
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
target::MachineCalls machineCalls(machine, procedureCalls, outbound);
safecracker::UpdateGuard updateGuard(espClock, store);
target::OtaUpdate otaUpdate(machineCalls, updateGuard, flashMutex);
size_t usbLink = 0;

// What the Procedure task tells the Communication task without a call: it
// has made a full pass, and whether an update may begin now.
std::atomic<bool> procedureRan{false};
std::atomic<bool> updateAllowed{false};

StackType_t procedureStack[target::kTaskStackBytes];
StackType_t communicationStack[target::kTaskStackBytes];
StaticTask_t procedureControl;
StaticTask_t communicationControl;
TaskHandle_t procedureHandle = nullptr;  // set before the other task exists

// For the on-target check of the tasks (firmware/README.md). In a build
// with the core's debug level at Info it logs, every 10 s, the least stack
// each task has had free, in bytes (portSTACK_TYPE is uint8_t here), and
// how full the queue of lines for the host has been. An ordinary build
// compiles it to nothing.
void logTaskMargins() {
#if ARDUHAL_LOG_LEVEL >= ARDUHAL_LOG_LEVEL_INFO
  static int64_t nextUs = 10000000;
  if (espClock.nowUs() < nextUs) {
    return;
  }
  nextUs += 10000000;
  log_i(
      "stack free: procedure %u, communication %u; queue: most %u of %u "
      "bytes, %u lines dropped",
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(procedureHandle)),
      // nullptr is the calling task, the Communication task.
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
      static_cast<unsigned>(outbound.highWater()),
      static_cast<unsigned>(safecracker::kOutboundQueueBytes),
      static_cast<unsigned>(outbound.dropped()));
#endif
}

// Owns the state machine: runs one call from another task, then one tick.
// tick() must run at least every 10 ms (machine.h); it runs every tick of
// the scheduler, 1 ms (CONFIG_FREERTOS_HZ is 1000), as it ran every 1 ms in
// the loop before the tasks existed.
void procedureTask(void*) {
  for (;;) {
    procedureCalls.serve(1);
    machine.tick();
    updateAllowed.store(machine.updateAllowed());
    procedureRan.store(true);
  }
}

// Everything that can wait for a host. vTaskDelay(1) lets the idle task of
// core 0 run, which the task watchdog expects.
void communicationTask(void*) {
  for (;;) {
    usb.service(wifiSetup, machineCalls, usbLink);
    tcp.service(machineCalls, links);
    wifiSetup.tick();
    (void)hostName.tick();
    network.service(wifi, tcp, machineCalls, hostName.name());
    otaUpdate.service(wifi.online(), updateAllowed.load(), procedureRan.load());
    outbound.drain();
    logTaskMargins();
    vTaskDelay(1);
  }
}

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
  flashMutex.begin();
  procedureCalls.begin();
  outbound.begin();
  const bool settingsReadable = store.begin();
  // Every link sits behind the queue of lines for the host. The first link
  // is the active one until a hello.
  usbLink = outbound.add(links, usb);
  tcp.addTo(
      [](safecracker::HostLink& link) { return outbound.add(links, link); });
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
  // From here on the state machine belongs to the Procedure task.
  procedureHandle = target::startTask(
      procedureTask, "procedure", target::kProcedurePriority,
      target::kProcedureCore, procedureStack, &procedureControl);
  procedureCalls.attach(procedureHandle);
  (void)target::startTask(
      communicationTask, "communication", target::kCommunicationPriority,
      target::kCommunicationCore, communicationStack, &communicationControl);
}

// The Arduino loop task has created the tasks and has nothing more to do
// (design, "Tasks").
void loop() { vTaskDelay(portMAX_DELAY); }
