// Target layer: the Encoder task, the Load cell task and the sample ring
// they write to (docs/firmware-architecture.md, "Tasks and cores", "Reading
// the load cell amplifier" and "Fault reaction"; docs/firmware/sensors.md
// and sample-log.md, "What the tasks must do").
//
// Nothing in this file has run on a board. firmware/README.md lists the
// on-target checks.
#pragma once

#include <Arduino.h>
#include <SafecrackerCore.h>
#include <SafecrackerDevices.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <safecracker/devices/hx711.h>
#include <safecracker/devices/hx711_reader.h>
#include <safecracker/devices/sample_ring.h>

#include <atomic>
#include <optional>

#include "board_nano_carrier.h"
#include "target_tasks.h"

namespace target {

// The AS5600 needs 10 ms after power-up before its first read ("Power-up
// time ... 10 ms", datasheet p. 7; docs/firmware/driver-review.md, AS5600,
// item 1). The processor's timer starts after the 3.3 V supply is up, so
// waiting until it reads 10 ms is on the long side.
constexpr int64_t kSensorPowerUpUs = 10000;
inline void waitForSensorPowerUp() {
  while (esp_timer_get_time() < kSensorPowerUpUs) {
    delay(1);
  }
}

// The memory of the ring in RAM, which the robot uses when no FRAM chip
// answers or the chip is one the driver does not know (a breadboard with no
// FRAM, or with a smaller part). It is as large as the board's 2 Mbit chip
// and shared in the same way between the ring and the fault window
// (sample_window.h), so the ring holds as much and the rule that saves at
// 75% full acts as often. It sits in the Nano ESP32's PSRAM (design, "Firmware
// parts", SampleLog), allocated once at initialization (Power of Ten, rule 3).
// If the PSRAM gives no block, a small block of internal RAM is used: 512
// slots, 6.4 s of samples.
constexpr uint32_t kRamRingBytes = 256 * 1024;
constexpr uint32_t kSmallRingSlots = 512;
constexpr uint32_t kSmallRingBytes =
    safecracker::kRingBase + kSmallRingSlots * safecracker::kSlotBytes;

class RamRingStore : public safecracker::RingStore {
 public:
  // Call once, at initialization, and only when the ring in RAM is needed.
  void begin() {
    auto* block = static_cast<uint8_t*>(ps_malloc(kRamRingBytes));
    inPsram_ = block != nullptr;
    if (inPsram_) {
      store_.emplace(block, kRamRingBytes);
      return;
    }
    block = static_cast<uint8_t*>(
        heap_caps_malloc(kSmallRingBytes, MALLOC_CAP_INTERNAL));
    if (block != nullptr) {
      store_.emplace(block, kSmallRingBytes);
    }  // with no block at all the ring does not open
  }
  bool inPsram() const { return inPsram_; }

  uint32_t sizeBytes() const override {
    return store_ ? store_->sizeBytes() : 0;
  }
  safecracker::Status read(uint32_t addr, uint8_t* out, size_t len) override {
    return store_ ? store_->read(addr, out, len) : safecracker::Status::IoError;
  }
  safecracker::Status write(uint32_t addr, const uint8_t* data,
                            size_t len) override {
    return store_ ? store_->write(addr, data, len)
                  : safecracker::Status::IoError;
  }

 private:
  std::optional<safecracker::MemoryStore> store_;
  bool inPsram_ = false;
};

// The robot's sample log: the ring on the FRAM chip, or the ring in RAM.
// setup() chooses once, before any task exists, and nothing changes it
// afterwards.
class LogSwitch : public safecracker::SampleLog {
 public:
  explicit LogSwitch(safecracker::SampleLog& first) : log_(&first) {}
  void use(safecracker::SampleLog& log) { log_ = &log; }

  const char* name() const override { return log_->name(); }
  safecracker::RecoveryReport recovery() const override {
    return log_->recovery();
  }
  bool survivesPowerLoss() const override { return log_->survivesPowerLoss(); }
  uint32_t capacity() const override { return log_->capacity(); }
  uint32_t unsavedCount() const override { return log_->unsavedCount(); }
  safecracker::Status append(const safecracker::Sample& s) override {
    return log_->append(s);
  }
  safecracker::Status appendLine(uint8_t source, int64_t tUs, const char* text,
                                 size_t len) override {
    return log_->appendLine(source, tUs, text, len);
  }
  safecracker::Status read(uint32_t seq,
                           safecracker::Sample& out) const override {
    return log_->read(seq, out);
  }
  uint32_t nextSeq() const override { return log_->nextSeq(); }
  uint32_t oldestNumber() const override { return log_->oldestNumber(); }
  uint32_t headNumber() const override { return log_->headNumber(); }
  uint32_t savedThrough() const override { return log_->savedThrough(); }
  safecracker::Status readRecord(uint32_t number,
                                 safecracker::Record& out) const override {
    return log_->readRecord(number, out);
  }
  safecracker::Status readRecords(uint32_t first, safecracker::Record* out,
                                  size_t max, size_t& count) override {
    return log_->readRecords(first, out, max, count);
  }
  uint32_t ringId() const override { return log_->ringId(); }
  safecracker::Status markSavedThrough(uint32_t lastSlot) override {
    return log_->markSavedThrough(lastSlot);
  }
  safecracker::Status markSaved(uint32_t lastSavedSeq) override {
    return log_->markSaved(lastSavedSeq);
  }

 private:
  safecracker::SampleLog* log_;
};

// The Encoder task: reads the dial angle every tick, 1 ms, and gives it to
// the Sampler with the time just before the read. The Sampler runs the
// following-error check on it (design, "Stall detection").
class EncoderTask {
 public:
  EncoderTask(safecracker::AngleSensor& angle, safecracker::Sampler& sampler)
      : angle_(angle), sampler_(sampler) {}

  [[noreturn]] void run() {
    watchThisTask();
    TickType_t last = xTaskGetTickCount();
    for (;;) {
      feedWatchdog();
      // xTaskDelayUntil() returns "pdFALSE otherwise", that is when the
      // task was not delayed because the wake time had passed (task.h). A
      // read that waits for the I2C timeout takes 50 ms. The period then
      // starts again from now, so that the reads it missed do not follow
      // in one burst that keeps the Load cell task waiting.
      if (xTaskDelayUntil(&last, 1) == pdFALSE) {
        last = xTaskGetTickCount();
      }
      uint16_t counts = 0;
      const int64_t tUs = esp_timer_get_time();
      const safecracker::Status st = angle_.read(counts);
      sampler_.onEncoder(tUs, st, counts);
      ran_.store(true);
      if (st != safecracker::Status::Ok) {
        // A failed read has already raised the encoder fault if the motor
        // was enabled (Sampler::onEncoder), and the fault disables it, so
        // reading every 1 ms after it gains nothing. In a build with the
        // core's log on, each failed read also prints a line, and at one a
        // millisecond the Encoder task never waits: on a board with no
        // AS5600 the task watchdog restarted it every 7 s (on-target run,
        // 29 Nov 2026).
        vTaskDelay(pdMS_TO_TICKS(kFailedReadPauseMs));
        last = xTaskGetTickCount();
      }
    }
  }
  // The task has made a full pass.
  bool ran() const { return ran_.load(); }

 private:
  // The pause after a failed read. Judgment: it keeps a missing sensor's
  // log to ten lines a second, and it is short beside anything an operator
  // does before the next Start (firmware/README.md, "Values that are
  // judgment, not sourced").
  static constexpr uint32_t kFailedReadPauseMs = 100;
  safecracker::AngleSensor& angle_;
  safecracker::Sampler& sampler_;
  std::atomic<bool> ran_{false};
};

// The Load cell task: reads each sample the HX711 signals, gives it to the
// Sampler, which checks the torque limit at once, and passes each paired
// sample on to the state machine. The order of the read is in
// safecracker/devices/hx711_reader.h, which the host tests run; this class
// supplies the pin interrupt, the wait and the time (design, "Reading the
// load cell amplifier").
class LoadCellTask : private safecracker::Hx711Ready,
                     private safecracker::Hx711Sink {
 public:
  LoadCellTask(safecracker::Hx711& adc, safecracker::Sampler& sampler,
               SampleQueue& queue)
      : reader_(adc, *this, *this), sampler_(sampler), queue_(queue) {}

  [[noreturn]] void run() {
    task_ = xTaskGetCurrentTaskHandle();
    gpio_ = static_cast<gpio_num_t>(digitalPinToGPIONumber(board::kPinHxDout));
    // Attached here and not in setup(): the first attachInterrupt() of a
    // program installs the pin interrupt service, and an interrupt "will
    // always be allocated on the core that runs this function"
    // (esp_intr_alloc.h). This task runs on core 1, away from Wi-Fi.
    attachInterruptArg(board::kPinHxDout, onDataReady, this, FALLING);
    watchThisTask();
    for (;;) {
      feedWatchdog();
      if (reader_.pass() > 0) {
        // The encoder sample that this one is paired with comes within the
        // Encoder task's period, one tick. The wait also limits this task
        // to Hx711Reader::kMaxReadsPerPass reads a tick, whatever the DOUT
        // pin does: this task outranks the Procedure task on the same
        // core.
        vTaskDelay(1);
      }
      safecracker::Sample s{};
      if (sampler_.service(s)) {
        queue_.post(s);
      }
      ran_.store(true);
    }
  }
  // The task has made a full pass.
  bool ran() const { return ran_.load(); }
  // For the on-target check: the core the data-ready interrupt ran on, or
  // -1 before the first one.
  int interruptCore() const { return isrCore_.load(); }

 private:
  // Step 2. The time goes to the task in the notification value, as the low
  // 32 bits of esp_timer_get_time(); takeEdge() adds the upper bits.
  static void ARDUINO_ISR_ATTR onDataReady(void* self) {
    auto* t = static_cast<LoadCellTask*>(self);
    const auto stamp = static_cast<uint32_t>(esp_timer_get_time());
    (void)gpio_intr_disable(t->gpio_);
    t->isrCore_.store(static_cast<int>(xPortGetCoreID()));
    BaseType_t woken = pdFALSE;
    (void)xTaskNotifyFromISR(t->task_, stamp, eSetValueWithOverwrite, &woken);
    if (woken == pdTRUE) {
      portYIELD_FROM_ISR();
    }
  }

  // Hx711Ready. The wait is one tick, so that pairing is tried again every
  // 1 ms while no sample comes.
  bool takeEdge(bool wait, int64_t& tUs) override {
    uint32_t stamp = 0;
    if (xTaskNotifyWait(0, UINT32_MAX, &stamp, wait ? 1 : 0) != pdTRUE) {
      return false;
    }
    // The interrupt was at most 2^32 us, 71 minutes, ago.
    const int64_t now = esp_timer_get_time();
    tUs = now - static_cast<uint32_t>(static_cast<uint32_t>(now) - stamp);
    return true;
  }
  void interruptOff() override { (void)gpio_intr_disable(gpio_); }
  // Turning the interrupt on clears what the pin collected while it was
  // off (ESP-IDF, gpio_hal_intr_enable_on_core() calls
  // gpio_ll_clear_intr_status() first), which is what Hx711Ready asks for.
  void interruptOn() override {
    (void)xTaskNotifyStateClear(nullptr);
    (void)gpio_intr_enable(gpio_);
  }
  int64_t nowUs() override { return esp_timer_get_time(); }

  // Hx711Sink
  void onLoadCell(int64_t tUs, safecracker::Status st, int32_t counts,
                  bool late) override {
    sampler_.onLoadCell(tUs, st, counts, late);
  }

  safecracker::Hx711Reader reader_;
  safecracker::Sampler& sampler_;
  SampleQueue& queue_;
  TaskHandle_t task_ = nullptr;
  gpio_num_t gpio_ = GPIO_NUM_NC;
  std::atomic<bool> ran_{false};
  std::atomic<int> isrCore_{-1};
};

}  // namespace target
