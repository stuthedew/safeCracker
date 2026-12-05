// safeCracker robot firmware for the Arduino Nano ESP32.
// Design: docs/firmware-architecture.md. Build: firmware/README.md.
//
// This sketch is the Target layer. The logic is in the SafecrackerCore
// library, which also builds for the host. Five FreeRTOS tasks run it
// (target_tasks.h, target_sensors.h): the Encoder task reads the dial angle
// every 1 ms, the Load cell task reads each load cell sample, the Procedure
// task owns the state machine, and the Communication task serves USB and
// Wi-Fi. A stalled TCP client can hold the Communication task for up to
// 10 s (NetworkClient::write retries 10 times with a 1 s wait each); the
// other tasks do not wait for it. The Storage task is the fifth: it does
// the work on the flash file system that the state machine asks for
// (safecracker/storage.h). FastAccelStepper adds a task of its own that
// refills the step commands (target_tmc2209.h).
#include <SafecrackerCore.h>
#include <SafecrackerDevices.h>
#include <Wire.h>
#include <safecracker/devices/as5600.h>
#include <safecracker/devices/fram.h>
#include <safecracker/devices/hx711.h>
#include <safecracker/devices/sample_ring.h>
#include <safecracker/devices/sample_window.h>
#include <safecracker/devices/tmc2209.h>

#include "target_as5600.h"
#include "target_bringup.h"
#include "target_fram.h"
#include "target_health.h"
#include "target_hx711.h"
#include "target_net.h"
#include "target_ota.h"
#include "target_run_store.h"
#include "target_sensors.h"
#include "target_tasks.h"
#include "target_tmc2209.h"

#if __has_include("fw_version.h")
#include "fw_version.h"  // written by tools/build.sh from `git describe`
#else
#define SAFECRACKER_FW_VERSION "unversioned"
#endif

namespace {

target::EspClock espClock;
target::SpinLock spinlock;  // the Sampler's
// The sample ring's write lock. Two tasks write: the Load cell task
// (samples) and the Procedure task (lines). A mutex and not a spinlock: an
// append holds it for a whole SPI transfer (docs/firmware/sample-log.md,
// "What the tasks must do").
target::Mutex logLock;
target::Mutex flashMutex;
target::ProcedureCalls procedureCalls;
target::OutboundLines outbound;
target::SampleQueue sampleQueue;
target::NvsStore store;
target::NvsCredentials credentials;
target::HostNames names;
target::UsbPort usb;
target::EspWifi wifi;
target::TcpServer tcp;
target::NetworkWatch network;
target::WireAs5600Bus angleBus(Wire);
safecracker::As5600 angleSensor(angleBus);
target::GpioHx711Pins loadCellPins;
safecracker::Hx711 loadCell(loadCellPins);
// The TMC2209 with its UART, its pins and the step pulse generator. Which
// task may call what: docs/firmware/motor-driver.md, "What the tasks must
// do". The state machine's calls come from the Procedure task; the Encoder
// and Load cell tasks call pulsePosition(), enabled() and faultReaction().
target::MotorDriver motor;
safecracker::Tmc2209& stepper = motor.driver();
safecracker::LinkSwitch links;
// The sample ring and the fault window: on the FRAM chip when one answers,
// in RAM otherwise. setup() chooses. The chip holds the ring first and the
// window after it (sample_window.h); the block in RAM is shared the same
// way.
target::SpiFramBus framBus;
safecracker::FramChip framChip(framBus);
safecracker::RegionStore framRingArea(framChip, 0, safecracker::kFramRingBytes);
safecracker::RegionStore framWindowArea(framChip, safecracker::kFramRingBytes,
                                        safecracker::kFramWindowBytes);
safecracker::SampleRing framLog(framRingArea, logLock, "fram", true,
                                target::ringId);
safecracker::SampleWindow framWindow(framWindowArea, logLock, true);
// The ring as firmware from before the fault window laid it out, over the
// whole chip. openFramRing() reads it once, when a chip still holds it.
safecracker::SampleRing wholeChipLog(framChip, logLock, "fram", true,
                                     target::ringId);
target::RamRingStore ramStore;
safecracker::RegionStore ramRingArea(ramStore, 0, safecracker::kFramRingBytes);
safecracker::RegionStore ramWindowArea(ramStore, safecracker::kFramRingBytes,
                                       safecracker::kFramWindowBytes);
// The ring in RAM is blank after a power cut, and its record numbers start
// again at 1. Its id must then be a new one, or a run that is resumed
// would store records under numbers its file already holds.
safecracker::SampleRing ramLog(ramRingArea, logLock, "ram", false,
                               target::ringId);
safecracker::SampleWindow ramWindow(ramWindowArea, logLock, false);
target::LogSwitch sampleLog(ramLog);
// What the firmware reads the dial angle from: the AS5600, or the step count
// when the robot setting angle_src is 1 (Machine::begin() chooses).
safecracker::StepAngle stepAngle(stepper, board::kStepsPerRev);
safecracker::AngleSource angleSource(angleSensor, stepAngle);
safecracker::Sampler sampler(stepper, angleSource, sampleLog, spinlock);
// Run storage (docs/firmware/run-storage.md): LittleFS on the data
// partition and the Storage task's logic. setup() mounts the file system
// and builds the run store and the checkpoint copies in PSRAM
// (target_run_store.h).
target::LittleFsFileSystem flashFs;
safecracker::Storage storage(safecracker::Storage::Deps{flashFs, flashMutex});
target::StorageWake storageWake;
safecracker::Machine machine(
    safecracker::Machine::Deps{espClock, stepper, angleSource, loadCell,
                               sampleLog, store, links, sampler, flashMutex,
                               storage},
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
// A fault that a sensor task finds reaches the state machine through this,
// which also wakes the Procedure task.
target::FaultNotifier faultNotifier(machine);
target::EncoderTask encoder(angleSource, sampler);
target::LoadCellTask loadCellReader(loadCell, sampler, sampleQueue);
target::MachineCalls machineCalls(machine, procedureCalls, outbound);
safecracker::UpdateGuard updateGuard(espClock, store);
target::OtaUpdate otaUpdate(machineCalls, updateGuard, flashMutex);
size_t usbLink = 0;
// The robot's own measurements for the health record (target_health.h).
target::HealthMonitor healthMonitor([] { return outbound.dropped(); },
                                    [] { return tcp.lost(); });

// What the Procedure task tells the Communication task without a call: it
// has made a full pass, and whether an update may begin now.
std::atomic<bool> procedureRan{false};
std::atomic<bool> updateAllowed{false};
// The host's `restart` was accepted (Procedure task writes, Communication
// task reads and restarts the chip).
std::atomic<bool> restartRequested{false};
// The Storage task has started and waits for work.
std::atomic<bool> storageStarted{false};

StackType_t procedureStack[target::kTaskStackBytes];
StackType_t communicationStack[target::kTaskStackBytes];
StackType_t encoderStack[target::kTaskStackBytes];
StackType_t loadCellStack[target::kTaskStackBytes];
StackType_t storageStack[target::kTaskStackBytes];
StaticTask_t procedureControl;
StaticTask_t communicationControl;
StaticTask_t encoderControl;
StaticTask_t loadCellControl;
StaticTask_t storageControl;
// Set before the Communication task exists, which reads them.
TaskHandle_t procedureHandle = nullptr;
TaskHandle_t encoderHandle = nullptr;
TaskHandle_t loadCellHandle = nullptr;
TaskHandle_t storageHandle = nullptr;

// For the on-target check of the tasks (firmware/README.md). In a build
// with the core's debug level at Info it logs, every 10 s, the least stack
// each task has had free, in bytes (portSTACK_TYPE is uint8_t here), how
// full the queue of lines for the host has been, how many samples found the
// queue to the state machine full, the core the load cell's data-ready
// interrupt runs on (-1 before the first one), and the motor supply from
// the last Stop button reading, in mV. An ordinary build compiles it to
// nothing.
void logTaskMargins() {
#if ARDUHAL_LOG_LEVEL >= ARDUHAL_LOG_LEVEL_INFO
  static int64_t nextUs = 10000000;
  if (espClock.nowUs() < nextUs) {
    return;
  }
  nextUs += 10000000;
  log_i(
      "stack free: procedure %u, communication %u, encoder %u, load cell %u, "
      "storage %u; "
      "queue: most %u of %u bytes, %u lines dropped; samples dropped %u; "
      "data-ready interrupt on core %d; motor supply %d mV",
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(procedureHandle)),
      // nullptr is the calling task, the Communication task.
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(encoderHandle)),
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(loadCellHandle)),
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(storageHandle)),
      static_cast<unsigned>(outbound.highWater()),
      static_cast<unsigned>(safecracker::kOutboundQueueBytes),
      static_cast<unsigned>(outbound.dropped()),
      static_cast<unsigned>(sampleQueue.dropped()),
      loadCellReader.interruptCore(), static_cast<int>(stepper.supplyMv()));
#endif
}

// Owns the state machine. Each pass waits for a call, a sample or a fault,
// at most one tick of the scheduler, 1 ms (CONFIG_FREERTOS_HZ is 1000).
// Then it runs the call that waits, takes the samples that wait, and runs
// one tick of the state machine. tick() must run at least every 10 ms
// (machine.h). A pass takes at most as many samples as the queue holds, so
// a tick always follows.
void procedureTask(void*) {
  target::watchThisTask();
  for (;;) {
    target::feedWatchdog();
    procedureCalls.serve(1);
    safecracker::Sample s{};
    for (size_t n = 0; n < target::kSampleQueueLength && sampleQueue.take(s);
         ++n) {
      machine.onSample(s);
    }
    machine.tick();
    updateAllowed.store(machine.updateAllowed());
    restartRequested.store(machine.restartRequested());
    procedureRan.store(true);
  }
}

// The Storage task: it sleeps until the state machine asks for a job, runs
// it, and sleeps again. Every access to the flash file system after
// setup() happens here.
void storageTask(void*) {
  storageStarted.store(true);
  for (;;) {
    target::StorageWake::wait();
    while (storage.work()) {
    }
  }
}

// Mounts the flash file system and builds the run store, before any task
// exists. A partition that does not mount is left as it is, because
// formatting it deletes every stored run: the robot reports it (`storage`
// after each hello) and stores no runs. The same holds for a board whose
// PSRAM gave no block for the run store.
void openRunStorage(safecracker::FaultWindow* window) {
  const safecracker::FileSystemState found = flashFs.start();
  switch (found) {
    case safecracker::FileSystemState::Ready:
      break;
    case safecracker::FileSystemState::Formatted:
      log_w("the data partition held no file system: it was formatted");
      break;
    case safecracker::FileSystemState::Damaged:
      log_w(
          "the flash file system is there and did not mount: runs are not "
          "stored until the host formats it");
      break;
    case safecracker::FileSystemState::Failed:
      log_e("no flash file system: runs are not stored");
      break;
  }
  storage.setFileSystemState(found);
  storage.setWaker(&storageWake);
  target::RunStorage* built =
      target::RunStorage::build(flashFs, sampleLog, flashMutex, stepper);
  if (built != nullptr) {
    built->runs.setFaultWindow(window);
    storage.attach(built->runs, built->checkpoints);
  } else {
    log_w("no PSRAM block for the run store: runs are not stored");
  }
}

void encoderTask(void*) { encoder.run(); }
void loadCellTask(void*) { loadCellReader.run(); }

// Opens the ring and the window on the FRAM chip. A chip formatted by
// firmware from before the fault window holds one ring over the whole chip.
// When all its records are saved, the chip is laid out afresh. When some
// are not, that ring is used this time, without a window, so that the next
// run files them; the start after that lays the chip out afresh. A firmware
// update is refused while the ring holds unsaved records (Machine), so only
// a flash over USB can meet the second case.
safecracker::Status openFramRing(safecracker::RecoveryReport& report,
                                 safecracker::FaultWindow*& window) {
  safecracker::Status ring = framLog.open(report);
  safecracker::RecoveryReport old{};
  if (ring == safecracker::Status::Refused && report.otherLayout &&
      wholeChipLog.open(old) == safecracker::Status::Ok) {
    if (old.unsaved > 0) {
      log_w("the FRAM ring of the earlier layout holds %u unsaved records",
            static_cast<unsigned>(old.unsaved));
      report = old;
      sampleLog.use(wholeChipLog);
      return safecracker::Status::Ok;
    }
    ring = framLog.erase();
    report = safecracker::RecoveryReport{};
    if (ring == safecracker::Status::Ok) {
      ring = framLog.open(report);
      report.formatted = true;
    }
  }
  if (ring == safecracker::Status::Ok) {
    sampleLog.use(framLog);
    if (framWindow.open() == safecracker::Status::Ok) {
      window = &framWindow;
    }
  }
  return ring;
}

// Chooses the sample ring and the fault window, before any task exists:
// the FRAM chip's when the chip answers and its ring opens, the ring in RAM
// otherwise. A chip whose ring has another layout, not the one before the
// fault window, is left as it is, because its records may not be saved yet
// (docs/firmware/sample-log.md, Decisions). Returns the window, nullptr
// when there is none: the small ring in internal RAM has none.
// Why the FRAM chip is not used, from FramChip::begin()'s status: IoError
// when every ID byte read 00h or FFh (no chip drives the data line),
// Invalid when the ID is not a RAMXEED chip of 1 to 4 Mbit (RDID, datasheet
// p. 9), Refused when block protect stayed set (status register BP0 and
// BP1, p. 11). Ok means the chip answered and its ring did not open.
const char* framProblem(safecracker::Status chip) {
  switch (chip) {
    case safecracker::Status::Ok:
      return "ring_failed";
    case safecracker::Status::Invalid:
      return "wrong_chip";
    case safecracker::Status::Refused:
      return "write_protected";
    default:
      return "no_answer";
  }
}

safecracker::FaultWindow* openSampleLog() {
  safecracker::RecoveryReport report{};
  safecracker::FaultWindow* window = nullptr;
  framBus.begin();
  const safecracker::Status chip = framChip.begin();
  const safecracker::Status ring = chip == safecracker::Status::Ok
                                       ? openFramRing(report, window)
                                       : safecracker::Status::IoError;
  if (ring != safecracker::Status::Ok) {
    log_w("no FRAM ring (chip status %d, ring status %d): the ring is in RAM",
          static_cast<int>(chip), static_cast<int>(ring));
    machine.setFramProblem(framProblem(chip));
    report = safecracker::RecoveryReport{};
    ramStore.begin();
    if (!ramStore.inPsram()) {
      log_w("no PSRAM block: the ring in RAM holds %u slots",
            static_cast<unsigned>(target::kSmallRingSlots));
    }
    if (ramLog.open(report) != safecracker::Status::Ok) {
      log_e("the sample ring did not open");  // every append is then refused
    }
    if (ramWindow.open() == safecracker::Status::Ok) {
      window = &ramWindow;
    }
  }
  log_i("sample ring %s: %u slots, %u records, %u unsaved, formatted %d",
        sampleLog.name(), static_cast<unsigned>(sampleLog.capacity()),
        static_cast<unsigned>(report.records),
        static_cast<unsigned>(report.unsaved),
        static_cast<int>(report.formatted));
  log_i("fault window: %u samples",
        static_cast<unsigned>(window != nullptr ? window->capacity() : 0));
  return window;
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
    // A new image is confirmed only when every task of this firmware has
    // made a full pass (design, "Firmware update", step 6).
    otaUpdate.service(wifi.online(), updateAllowed.load(),
                      procedureRan.load() && encoder.ran() &&
                          loadCellReader.ran() && storageStarted.load());
    outbound.drain();
    if (restartRequested.load()) {
      // The acknowledgement was queued before the flag was set.
      outbound.drain();
      target::restartForHost();
    }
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

// Target layer: what the task watchdog does when a watched task has not
// made a pass in time. ESP-IDF's watchdog interrupt calls this function
// before it panics: "It can be defined in user code to handle TWDT events"
// and "has the same limitations as the interrupt function"
// (esp_task_wdt.h). The first step is the one of a failed assertion: the
// driver's enable line goes to disabled. A stuck Procedure task no longer
// ends a jog, and FastAccelStepper's own task would go on sending the
// jog's step pulses until the restart. The panic then saves a core
// dump and restarts the chip, and the firmware starts in Aborted because
// the reset reason is a watchdog.
extern "C" void esp_task_wdt_isr_user_handler(void) {
  target::disableDriverFromIsr();
}

// The Arduino core confirms a new image by itself at start-up unless this
// returns true: "delay verification and handle it manually later"
// (esp32-hal-misc.c). The firmware confirms it in OtaUpdate::service().
extern "C" bool verifyRollbackLater() { return true; }

void setup() {
  // F10: the driver is disabled before anything else. begin() drives the
  // enable line to its disabled level first, then starts the driver's UART
  // and the step pulse generator.
  const bool stepsReady = motor.begin();
  Serial.begin(115200);
#if ARDUHAL_LOG_LEVEL > ARDUHAL_LOG_LEVEL_NONE
  // A build with the core's log on (build.code_debug above 0) sends the log
  // to the USB port. Left alone, the core writes it to UART0
  // (s_uart_debug_nr is 0 in esp32-hal-uart.c), whose pins D0 and D1 belong
  // to the driver's UART1 here, and log_printfv() waits until UART0 has
  // sent each message at 115,200 baud. A board with no AS5600 logs two
  // failed reads a millisecond, so the Encoder task never waited and the
  // task watchdog restarted the board (on-target run, 29 Nov 2026).
  // setDebugOutput(true) calls uartSetDebug(NULL), which ends that wait, and
  // hands each character to tud_cdc_n_write_char(), which drops it rather
  // than wait when the USB buffer is full (USBCDC.cpp, arduino-esp32
  // 3.3.13). Log text then shares the port with the JSON lines.
  Serial.setDebugOutput(true);
#endif
  // Without the store every setting reads as not set.
  flashMutex.begin();
  logLock.begin();
  procedureCalls.begin();
  outbound.begin();
  sampleQueue.begin();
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
  safecracker::FaultWindow* window = openSampleLog();
  machine.setFaultWindow(window);
  openRunStorage(window);  // before machine.begin(), which reads the checkpoint
  // The sensors. Their tasks start at the end of setup().
  target::waitForSensorPowerUp();
  if (!angleBus.begin()) {
    log_e("the I2C bus did not start");  // every angle read then fails
  }
  loadCellPins.begin();
  loadCell.restart();
  machine.setSystemMonitor(&healthMonitor);
  // In place of the state machine itself, which its constructor put there.
  sampler.setFaultSink(&faultNotifier);
  // A panic that a failed assertion caused is named as one; its place is
  // in the boot record.
  machine.begin(reason, asserted ? place : nullptr,
                asserted ? "assertion" : target::resetDetail());
  if (!stepsReady) {
    // No RMT channel or no pulse counter. The driver refuses every enable,
    // and Start would report this fault. It is raised now, so that the
    // robot shows it when it starts and not at the first Start
    // (docs/firmware/motor-driver.md, "What the tasks must do", item 1).
    log_e("the step pulse generator did not start");
    machine.faultRaised(safecracker::Fault::StepGenerator);
  }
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
  // The Storage task exists before the task that asks it for work.
  storageHandle =
      target::startTask(storageTask, "storage", target::kStoragePriority,
                        target::kStorageCore, storageStack, &storageControl);
  storageWake.attach(storageHandle);
  // From here on the state machine belongs to the Procedure task.
  procedureHandle = target::startTask(
      procedureTask, "procedure", target::kProcedurePriority,
      target::kProcedureCore, procedureStack, &procedureControl);
  procedureCalls.attach(procedureHandle);
  sampleQueue.attach(procedureHandle);
  faultNotifier.attach(procedureHandle);
  encoderHandle =
      target::startTask(encoderTask, "encoder", target::kEncoderPriority,
                        target::kSensorCore, encoderStack, &encoderControl);
  loadCellHandle =
      target::startTask(loadCellTask, "load cell", target::kLoadCellPriority,
                        target::kSensorCore, loadCellStack, &loadCellControl);
  (void)target::startTask(
      communicationTask, "communication", target::kCommunicationPriority,
      target::kCommunicationCore, communicationStack, &communicationControl);
}

// The Arduino loop task has created the tasks and has nothing more to do
// (design, "Tasks").
void loop() { vTaskDelay(portMAX_DELAY); }
