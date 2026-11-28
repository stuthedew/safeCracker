// Target layer: the FreeRTOS tasks and what passes between them
// (docs/firmware-architecture.md, "Tasks and cores").
//
// The Procedure task owns the state machine. It runs on core 1, above the
// network tasks, and never calls a network function. The Communication task
// runs on core 0 and does everything that can wait for a host: the USB
// port, the TCP server, Wi-Fi setup, service discovery and the update
// service. Two things pass between them:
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
//
// Nothing in this file has run on a board. firmware/README.md lists the
// on-target checks.
#pragma once

#include <Arduino.h>
#include <SafecrackerCore.h>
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
// Both tasks run code that ran in the Arduino loop task until now, so each
// gets that task's stack: CONFIG_ARDUINO_LOOP_STACK_SIZE is 8192 bytes in
// the Nano ESP32's sdkconfig.h. ESP-IDF counts a task's stack in bytes.
constexpr uint32_t kTaskStackBytes = 8192;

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
    (void)xSemaphoreTake(done_, portMAX_DELAY);
    (void)xSemaphoreGive(callers_);
  }

  // On the Procedure task: runs the call that waits, or the one that
  // arrives within `wait` ticks. One call a pass, so that a tick of the
  // state machine follows every call.
  void serve(TickType_t wait) {
    Call c{};
    if (xQueueReceive(queue_, &c, wait) == pdTRUE) {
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
  void holdStart(const char* why) {
    run([&] { machine_.holdStart(why); });
  }
  bool updateAllowed() {
    bool allowed = false;
    run([&] { allowed = machine_.updateAllowed(); });
    return allowed;
  }
  bool updateBegin() {
    bool begun = false;
    run([&] { begun = machine_.updateBegin(); });
    return begun;
  }
  void updateProgress(uint32_t done, uint32_t total) {
    run([&] { machine_.updateProgress(done, total); });
  }
  void updateEnd(bool ok, const char* why) {
    run([&] { machine_.updateEnd(ok, why); });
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
