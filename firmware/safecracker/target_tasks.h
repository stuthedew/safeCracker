// Target layer: the FreeRTOS tasks and what passes between them
// (docs/firmware-architecture.md, "Tasks and cores").
//
// The Procedure task owns the state machine. It runs on core 1, above the
// network tasks, and never calls a network function. The Communication task
// runs on core 0 and does everything that can wait for a host: the USB
// port, the TCP server, Wi-Fi setup, service discovery and the update
// service. The Encoder task and the Load cell task (target_sensors.h) run
// on core 1 above both. Whatever reaches the Procedure task also wakes it
// through its task notification, so it runs on each event and at least once
// a tick. Four things pass between the tasks:
//
// - Calls. The Communication task hands the Procedure task one call at a
//   time and waits until it has run (ProcedureCalls, MachineCalls). lwIP,
//   the network stack under this firmware, reaches its own thread the same
//   way: tcpip_callback_wait() "Sends a message to TCPIP thread to call a
//   function. Caller thread blocks until the function returns" (lwIP,
//   src/api/tcpip.c). Only the low-priority caller waits. The Procedure
//   task takes at most one call between two ticks.
// - Lines for the host. The state machine writes them into a queue without
//   waiting, and the Communication task sends them (OutboundLines). When
//   the queue is full the line is dropped and counted, which is what
//   ArduPilot does with a telemetry message that does not fit its transmit
//   space (GCS.h, HAVE_PAYLOAD_SPACE and out_of_space_to_send_count) and
//   ESPHome with a message it logs as "dropped, TCP buffer full"
//   (api_connection.cpp, log_dropped_message). The host fills a gap in the
//   samples with `resend` (firmware/README.md, "Host protocol").
// - Samples. The Load cell task puts each paired sample in a queue for the
//   state machine (SampleQueue). The sample is in the sample ring by then.
// - Faults. The task that finds a fault has already stopped the motor. It
//   sets the fault's bit in the Procedure task's notification value
//   (FaultNotifier): bits set this way are "a faster and lighter-weight
//   alternative to an event group" (FreeRTOS kernel book, chapter 10), a
//   fault never waits behind samples, and it is not lost when a queue is
//   full (design, "Fault reaction", step 4).
//
// Nothing in this file has run on a board. firmware/README.md lists the
// on-target checks.
#pragma once

#include <Arduino.h>
#include <SafecrackerCore.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/message_buffer.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <type_traits>

namespace target {

// Cores and priorities are the design's ("Tasks").
constexpr BaseType_t kProcedureCore = 1;
constexpr UBaseType_t kProcedurePriority = 10;
constexpr BaseType_t kCommunicationCore = 0;
constexpr UBaseType_t kCommunicationPriority = 5;
constexpr BaseType_t kSensorCore = 1;
constexpr BaseType_t kStorageCore = 0;
constexpr UBaseType_t kStoragePriority = 3;
constexpr UBaseType_t kEncoderPriority = 21;
constexpr UBaseType_t kLoadCellPriority = 20;
// The Procedure and Communication tasks run code that ran in the Arduino
// loop task before, so each gets that task's stack:
// CONFIG_ARDUINO_LOOP_STACK_SIZE is 8192 bytes in the Nano ESP32's
// sdkconfig.h. ESP-IDF counts a task's stack in bytes. The two sensor tasks
// get the same until the on-target check has recorded what they use.
constexpr uint32_t kTaskStackBytes = 8192;

// The task watchdog (design, "Watchdogs and timeouts"). The Arduino build
// starts it with a timeout of 5 s and a panic when it runs out
// (CONFIG_ESP_TASK_WDT_INIT, CONFIG_ESP_TASK_WDT_TIMEOUT_S and
// CONFIG_ESP_TASK_WDT_PANIC in the Nano ESP32's sdkconfig.h). "Any task can
// subscribe to be watched by the TWDT", and "once subscribed,
// esp_task_wdt_reset() should be called from the task to feed the TWDT"
// (ESP-IDF, Watchdogs). The Encoder, Load cell and Procedure tasks call
// watchThisTask() once and feedWatchdog() on every pass.
inline void watchThisTask() {
  const esp_err_t err = esp_task_wdt_add(nullptr);
  if (err != ESP_OK) {
    log_e("the task watchdog does not watch %s: %s", pcTaskGetName(nullptr),
          esp_err_to_name(err));
  }
}
inline void feedWatchdog() { (void)esp_task_wdt_reset(); }

// Bits of the Procedure task's notification value. A fault uses its own bit
// (faults.h, faultBit), so the two wake bits sit above every fault's.
constexpr uint32_t kWakeCall = 1u << 31;
constexpr uint32_t kWakeSample = 1u << 30;
static_assert(static_cast<uint32_t>(safecracker::Fault::Count) <= 30,
              "every fault needs its own notification bit");

// A spinlock, for the Sampler: the Encoder task and the Load cell task
// share the newest encoder samples for a few instructions at a time. On a
// two-core chip a critical section takes a spinlock and masks interrupts
// on its own core (ESP-IDF FreeRTOS, "Critical sections").
class SpinLock : public safecracker::Lockable {
 public:
  void lock() override { portENTER_CRITICAL(&mux_); }
  void unlock() override { portEXIT_CRITICAL(&mux_); }

 private:
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};

// A FreeRTOS mutex, for the flash mutex. It has priority inheritance and is
// not recursive (semphr.h, xSemaphoreCreateMutex); the task that locks it
// unlocks it.
class Mutex : public safecracker::Lockable {
 public:
  void begin() { handle_ = xSemaphoreCreateMutexStatic(&buffer_); }
  void lock() override {
    SAFECRACKER_ASSERT(handle_ != nullptr);
    (void)xSemaphoreTake(handle_, portMAX_DELAY);
  }
  void unlock() override { (void)xSemaphoreGive(handle_); }

 private:
  StaticSemaphore_t buffer_;
  SemaphoreHandle_t handle_ = nullptr;
};

// Runs calls from other tasks on the Procedure task, one at a time.
class ProcedureCalls {
 public:
  using Function = void (*)(void* context);

  void begin() {
    queue_ = xQueueCreateStatic(1, sizeof(Call), queueStorage_, &queueBuffer_);
    done_ = xSemaphoreCreateBinaryStatic(&doneBuffer_);
    callers_ = xSemaphoreCreateMutexStatic(&callersBuffer_);
  }
  // The Procedure task exists from here on. Until then the caller runs the
  // function itself: setup() has the state machine to itself.
  void attach(TaskHandle_t procedureTask) { owner_.store(procedureTask); }

  // Runs function(context) on the Procedure task and returns when it has
  // run. From any task but an interrupt handler.
  void call(Function function, void* context) {
    const TaskHandle_t owner = owner_.load();
    if (owner == nullptr || owner == xTaskGetCurrentTaskHandle()) {
      function(context);
      return;
    }
    (void)xSemaphoreTake(callers_, portMAX_DELAY);  // one caller at a time
    const Call c{function, context};
    (void)xQueueSend(queue_, &c, portMAX_DELAY);
    (void)xTaskNotify(owner, kWakeCall, eSetBits);
    (void)xSemaphoreTake(done_, portMAX_DELAY);
    (void)xSemaphoreGive(callers_);
  }

  // On the Procedure task: waits up to `wait` ticks for a call, a sample
  // or a fault, then runs the call that waits, if there is one. One call a
  // pass, so that a tick of the state machine follows every call.
  // The wait is on the task's own notification, so nothing the Procedure
  // task calls may wait on that notification too.
  void serve(TickType_t wait) {
    uint32_t bits = 0;
    (void)xTaskNotifyWait(0, UINT32_MAX, &bits, wait);
    Call c{};
    if (xQueueReceive(queue_, &c, 0) == pdTRUE) {
      c.function(c.context);
      (void)xSemaphoreGive(done_);
    }
  }

 private:
  struct Call {
    Function function;
    void* context;
  };
  StaticQueue_t queueBuffer_;
  uint8_t queueStorage_[sizeof(Call)];
  StaticSemaphore_t doneBuffer_;
  StaticSemaphore_t callersBuffer_;
  QueueHandle_t queue_ = nullptr;
  SemaphoreHandle_t done_ = nullptr;
  SemaphoreHandle_t callers_ = nullptr;
  std::atomic<TaskHandle_t> owner_{nullptr};
};

// Paired samples from the Load cell task to the state machine. A sample
// that finds the queue full is counted and left out of the live stream; it
// is already in the sample ring (Sampler::service).
//
// The length is judgment: one second of samples. The Procedure task takes
// samples on every pass, so the queue fills only while one call holds that
// task: a save to flash at standstill is the longest, and its time is not
// measured yet (docs/firmware/run-storage.md, on-target check 1).
constexpr size_t kSampleQueueLength = 80;

class SampleQueue {
 public:
  void begin() {
    queue_ = xQueueCreateStatic(kSampleQueueLength, sizeof(safecracker::Sample),
                                storage_, &buffer_);
  }
  void attach(TaskHandle_t procedureTask) { owner_.store(procedureTask); }

  // Load cell task. Never waits.
  void post(const safecracker::Sample& s) {
    if (xQueueSend(queue_, &s, 0) != pdTRUE) {
      dropped_.fetch_add(1);
      return;
    }
    const TaskHandle_t owner = owner_.load();
    if (owner != nullptr) {
      (void)xTaskNotify(owner, kWakeSample, eSetBits);
    }
  }
  // Procedure task.
  bool take(safecracker::Sample& s) {
    return xQueueReceive(queue_, &s, 0) == pdTRUE;
  }
  uint32_t dropped() const { return dropped_.load(); }

 private:
  static_assert(std::is_trivially_copyable_v<safecracker::Sample>,
                "a queue copies its items byte by byte");
  StaticQueue_t buffer_;
  uint8_t storage_[kSampleQueueLength * sizeof(safecracker::Sample)];
  QueueHandle_t queue_ = nullptr;
  std::atomic<TaskHandle_t> owner_{nullptr};
  std::atomic<uint32_t> dropped_{0};
};

// Passes a fault from the task that found it to the state machine, and
// wakes the Procedure task with the fault's bit.
class FaultNotifier : public safecracker::FaultSink {
 public:
  explicit FaultNotifier(safecracker::FaultSink& machine) : machine_(machine) {}
  void attach(TaskHandle_t procedureTask) { owner_.store(procedureTask); }
  void faultRaised(safecracker::Fault f) override {
    machine_.faultRaised(f);
    const TaskHandle_t owner = owner_.load();
    if (owner != nullptr) {
      (void)xTaskNotify(owner, safecracker::faultBit(f), eSetBits);
    }
  }

 private:
  safecracker::FaultSink& machine_;
  std::atomic<TaskHandle_t> owner_{nullptr};
};

// Wakes the Storage task when the state machine has asked it for a job
// (safecracker/storage.h), with a direct-to-task notification (design,
// "Tasks", Rules). setup() attaches the task before the Procedure task
// exists, so no request can come before the task can be woken.
class StorageWake : public safecracker::StorageWaker {
 public:
  void attach(TaskHandle_t storageTask) { task_.store(storageTask); }
  void wake() override {
    const TaskHandle_t task = task_.load();
    SAFECRACKER_ASSERT(task != nullptr);
    (void)xTaskNotifyGive(task);
  }
  // The Storage task sleeps here until wake().
  static void wait() { (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }

 private:
  std::atomic<TaskHandle_t> task_{nullptr};
};

// Lines from the state machine to the host links. The state machine's task
// is the only writer and the Communication task the only reader, which is
// what a FreeRTOS message buffer asks for: it "assumes there is only one
// task or interrupt that will write to the buffer (the writer), and only
// one task or interrupt that will read from the buffer (the reader)"
// (message_buffer.h). setup() writes before either task exists.
class OutboundLines {
 public:
  void begin() {
    buffer_ = xMessageBufferCreateStatic(sizeof(storage_), storage_, &static_);
  }

  // Puts `real` behind the queue and adds the queued side to the switch.
  // Returns the link's number in the switch.
  size_t add(safecracker::LinkSwitch& links, safecracker::HostLink& real) {
    SAFECRACKER_ASSERT(count_ < safecracker::kMaxLinks);
    real_[count_] = &real;
    queued_[count_].bind(*this, static_cast<uint8_t>(count_));
    const size_t number = links.add(queued_[count_]);
    SAFECRACKER_ASSERT(number == count_);  // one switch, filled only here
    return count_++;
  }

  // Writer: never waits. "The calling task will never block if xTicksToWait
  // is zero", and "zero is returned" when the message does not fit
  // (message_buffer.h).
  void put(uint8_t link, const char* line, size_t len) {
    SAFECRACKER_ASSERT(buffer_ != nullptr && len <= safecracker::kMaxLine);
    uint8_t message[1 + safecracker::kMaxLine];
    message[0] = link;
    memcpy(message + 1, line, len);
    if (xMessageBufferSend(buffer_, message, 1 + len, 0) == 0) {
      dropped_.fetch_add(1);
    }
    const size_t used =
        sizeof(storage_) - 1 - xMessageBufferSpacesAvailable(buffer_);
    if (used > highWater_.load()) {
      highWater_.store(used);
    }
  }

  // Reader: sends what waits to the links. One pass sends at most what the
  // queue can hold, so a writer that keeps up with the reader cannot keep
  // it here for ever.
  void drain() {
    uint8_t message[1 + safecracker::kMaxLine];
    size_t budget = safecracker::kOutboundQueueBytes;
    while (budget > 0) {
      const size_t n =
          xMessageBufferReceive(buffer_, message, sizeof(message), 0);
      if (n == 0) {
        return;
      }
      SAFECRACKER_ASSERT(message[0] < count_);
      real_[message[0]]->writeLine(reinterpret_cast<const char*>(message + 1),
                                   n - 1);
      const size_t cost = n + safecracker::kQueuedLineOverhead - 1;
      budget -= cost < budget ? cost : budget;
    }
  }

  // Bytes free in the queue now. Only the writer's task may ask, as with
  // any call on a message buffer's writing side.
  size_t room() const { return xMessageBufferSpacesAvailable(buffer_); }

  // Lines that did not fit, and the most bytes that ever waited. For the
  // on-target check and the health record.
  uint32_t dropped() const { return dropped_.load(); }
  size_t highWater() const { return highWater_.load(); }

 private:
  class QueuedLink : public safecracker::HostLink {
   public:
    void bind(OutboundLines& out, uint8_t link) {
      out_ = &out;
      link_ = link;
    }
    void writeLine(const char* line, size_t len) override {
      out_->put(link_, line, len);
    }
    size_t room() const override { return out_->room(); }

   private:
    OutboundLines* out_ = nullptr;
    uint8_t link_ = 0;
  };

  // The space for messages "will actually be one less than" the storage
  // (message_buffer.h, xMessageBufferCreateStatic).
  uint8_t storage_[safecracker::kOutboundQueueBytes + 1];
  StaticMessageBuffer_t static_;
  MessageBufferHandle_t buffer_ = nullptr;
  safecracker::HostLink* real_[safecracker::kMaxLinks] = {};
  QueuedLink queued_[safecracker::kMaxLinks];
  size_t count_ = 0;
  std::atomic<uint32_t> dropped_{0};
  std::atomic<size_t> highWater_{0};
};

// The state machine as the Communication task reaches it: every call runs
// on the Procedure task. Arguments stay valid because the caller waits.
// After a line from the host the answer is sent at once, so two lines that
// arrive together do not put two answers in the queue.
class MachineCalls {
 public:
  MachineCalls(safecracker::Machine& machine, ProcedureCalls& calls,
               OutboundLines& out)
      : machine_(machine), calls_(calls), out_(out) {}

  void handleLine(const char* line, size_t len, size_t link) {
    run([&] { machine_.handleLine(line, len, link); });
    out_.drain();
  }
  void onNetwork(const safecracker::NetworkInfo& n) {
    run([&] { machine_.onNetwork(n); });
  }
  void onImageUnconfirmed() {
    run([&] { machine_.onImageUnconfirmed(); });
  }
  void onImageConfirmed() {
    run([&] { machine_.onImageConfirmed(); });
  }
  bool updateAllowed() {
    bool allowed = false;
    run([&] { allowed = machine_.updateAllowed(); });
    return allowed;
  }
  // updateBegin(), updateProgress() and updateEnd() are called by the update
  // library's callbacks on the Communication task, inside ArduinoOTA's
  // receive loop, which does not return until the image is in. The lines
  // they queue are sent here, as after a host line. Otherwise they would
  // wait until the transfer ends, and after `written` the chip restarts with
  // them still queued. ArduinoOTA waits 100 ms after onEnd "to let
  // serial/network finish tasks that might be given in _end_callback"
  // (ArduinoOTA.cpp).
  bool updateBegin() {
    bool begun = false;
    run([&] { begun = machine_.updateBegin(); });
    out_.drain();
    return begun;
  }
  void updateProgress(uint32_t done, uint32_t total) {
    run([&] { machine_.updateProgress(done, total); });
    out_.drain();
  }
  void updateEnd(bool ok, const char* why) {
    run([&] { machine_.updateEnd(ok, why); });
    out_.drain();
  }
  void onUpdateResult(safecracker::UpdateResult r) {
    run([&] { machine_.onUpdateResult(r); });
  }
  void setUpdateKey(const char* keyId) {
    run([&] { machine_.setUpdateKey(keyId); });
  }

 private:
  template <class F>
  void run(F&& f) {
    calls_.call(
        [](void* context) {
          (*static_cast<std::remove_reference_t<F>*>(context))();
        },
        &f);
  }

  safecracker::Machine& machine_;
  ProcedureCalls& calls_;
  OutboundLines& out_;
};

// Creates a task on one core with its stack and control block in static
// memory, so nothing is allocated after initialization.
inline TaskHandle_t startTask(TaskFunction_t function, const char* name,
                              UBaseType_t priority, BaseType_t core,
                              StackType_t* stack, StaticTask_t* control) {
  const TaskHandle_t task = xTaskCreateStaticPinnedToCore(
      function, name, kTaskStackBytes, nullptr, priority, stack, control, core);
  SAFECRACKER_ASSERT(task != nullptr);
  return task;
}

}  // namespace target
