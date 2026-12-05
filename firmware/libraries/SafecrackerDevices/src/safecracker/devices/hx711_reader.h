// What the Load cell task does with the HX711's data-ready signal: steps 2
// to 6 of "Reading the load cell amplifier" in
// docs/firmware-architecture.md, without the processor's own parts. The
// Target layer supplies the pin interrupt and the task's wait
// (safecracker/target_sensors.h); the host tests supply a simulated chip.
#pragma once
#include <stdint.h>

#include "safecracker/devices/hx711.h"
#include "safecracker/hal.h"

namespace safecracker {

// The data-ready signal: the falling edge on DOUT. The interrupt on that
// edge stores the time, turns itself off and wakes the task (step 2). It
// turns itself off because DOUT is also the data line, and the bits of the
// read would otherwise raise it again.
class Hx711Ready {
 public:
  virtual ~Hx711Ready() = default;
  // True when an edge was reported, with its time; the report is then
  // used up. `wait`: waits up to one period of the task for it, otherwise
  // returns at once.
  virtual bool takeEdge(bool wait, int64_t& tUs) = 0;
  virtual void interruptOff() = 0;
  // Forgets a report that still waits, then turns the interrupt on. An
  // edge that came while it was off is not reported afterwards.
  virtual void interruptOn() = 0;
  virtual int64_t nowUs() = 0;
};

// Where the samples go: Sampler::onLoadCell() on the robot.
class Hx711Sink {
 public:
  virtual ~Hx711Sink() = default;
  // `st` other than Ok marks a bad sample: Invalid from the driver
  // (saturated, or DOUT not high after pulse 25), Timeout when the next
  // sample became ready before the read ended. `late` marks a time that
  // was taken at the read and not at the edge.
  virtual void onLoadCell(int64_t tUs, Status st, int32_t counts,
                          bool late) = 0;
};

class Hx711Reader {
 public:
  // A sample, plus the one that became ready during its read. The limit
  // also bounds the task's share of the processor when DOUT carries
  // anything but a HX711's signal.
  static constexpr int kMaxReadsPerPass = 2;

  Hx711Reader(Hx711& adc, Hx711Ready& ready, Hx711Sink& sink)
      : adc_(adc), ready_(ready), sink_(sink) {}

  // One pass of the Load cell task. Waits up to one period for a sample,
  // reads it, and reads the next one at once if it is ready by then.
  // Returns the number of reads, 0 to kMaxReadsPerPass.
  int pass();

 private:
  // DOUT is low and no edge was reported: the sample became ready while
  // the interrupt was off. It is read with the time of the read.
  void takeMissed();

  Hx711& adc_;
  Hx711Ready& ready_;
  Hx711Sink& sink_;
  // The sample to read next, if one waits. Kept between passes.
  bool waits_ = false;
  bool late_ = false;
  int64_t tUs_ = 0;
};

}  // namespace safecracker
