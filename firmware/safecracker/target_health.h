// The robot's own measurements for the health record: lowest free memory,
// processor load, lines and connections lost
// (docs/firmware-architecture.md, "The health record as built").
#pragma once

#include <Arduino.h>
#include <SafecrackerCore.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

namespace target {

// Read by the Procedure task only.
//
// Memory: the least internal memory that was ever free, the figure the
// Arduino core's ESP.getMinFreeHeap() gives. Memory in PSRAM is left out:
// stacks and the Wi-Fi buffers come from internal memory.
//
// Load: 100% less the share of the time each core's idle task ran. The idle
// task's counter and the clock are both the low 32 bits of
// esp_timer_get_time() (portGET_RUN_TIME_COUNTER_VALUE with
// CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U32), so they wrap after 71.6
// minutes. The differences below stay right as long as two reads are closer
// than that; the state machine reads at least once a minute during a run
// (kHealthPeriodUs).
class HealthMonitor : public safecracker::SystemMonitor {
 public:
  using Count = uint32_t (*)();
  HealthMonitor(Count linesDropped, Count linkDrops)
      : linesDropped_(linesDropped), linkDrops_(linkDrops) {}

  void read(safecracker::SystemHealth& out) override {
    out.minFreeBytes = static_cast<uint32_t>(
        heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
    const uint32_t wall = now - lastUs_;
    for (int core = 0; core < kCores; ++core) {
      const uint32_t idle = ulTaskGetIdleRunTimeCounterForCore(core);
      const uint32_t idled = idle - lastIdle_[core];
      lastIdle_[core] = idle;
      out.loadPercent[core] = read_ ? loadPercent(idled, wall) : -1;
    }
    lastUs_ = now;
    read_ = true;
    out.linesDropped = linesDropped_();
    out.linkDrops = linkDrops_();
  }

 private:
  static constexpr int kCores = 2;
  static_assert(kCores == configNUMBER_OF_CORES,
                "one load figure for each core");

  static int8_t loadPercent(uint32_t idled, uint32_t wall) {
    if (wall == 0) {
      return -1;
    }
    const uint64_t idlePercent = static_cast<uint64_t>(idled) * 100 / wall;
    return idlePercent >= 100 ? 0 : static_cast<int8_t>(100 - idlePercent);
  }

  Count linesDropped_;
  Count linkDrops_;
  uint32_t lastUs_ = 0;
  uint32_t lastIdle_[kCores] = {};
  bool read_ = false;
};

}  // namespace target
