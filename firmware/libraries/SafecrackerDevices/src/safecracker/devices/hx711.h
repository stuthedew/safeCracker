// HX711 load cell amplifier: a 24-bit ADC with a two-wire serial interface
// (DOUT, PD_SCK). Facts are from the Avia Semiconductor HX711 datasheet
// V2.0; page numbers below are that document's. Design:
// docs/firmware-architecture.md, "Reading the load cell amplifier" and
// "Faults" (load cell row); decisions in docs/firmware/sensors.md.
// This driver has not run on a board.
#pragma once
#include <stdint.h>

#include <atomic>

#include "safecracker/hal.h"

namespace safecracker {

// The two pins as the HX711 driver sees them. The Target layer implements
// them with the Arduino core (safecracker/target_hx711.h), the host tests
// with a simulated chip.
class Hx711Pins {
 public:
  virtual ~Hx711Pins() = default;
  // DOUT level. Low means a conversion is ready (p. 4).
  virtual bool doutHigh() = 0;
  // One PD_SCK pulse: high for 0.2 to 50 us with interrupts off, then low
  // (p. 5, T3 and T4). Returns the DOUT level read after the falling edge.
  virtual bool pulse() = 0;
  // Microseconds since start (esp_timer_get_time() on the robot), for the
  // settling time.
  virtual int64_t nowUs() = 0;
  // True when the board measures the load cell's excitation current and
  // finds it stopped, as a broken E+ or E- wire leaves it. A broken signal
  // wire is found by saturation instead, through the board's pull
  // resistors. False on a board that does not measure it
  // (docs/breadboard-wiring.md, "Load cell amplifier").
  virtual bool excitationLost() { return false; }
};

namespace hx711 {

constexpr int kDataBits = 24;  // MSB first (p. 4)
// 25 pulses: channel A, gain 128 for the next conversion (p. 4, Table 3).
constexpr int kPulses = 25;
// Two's complement, saturated at 800000h and 7FFFFFh outside the range
// (pp. 3, 4).
constexpr uint32_t kRawMin = 0x800000;
constexpr uint32_t kRawMax = 0x7FFFFF;
// Output settling time at 80 samples/s, the board's rate (RATE high): 50 ms
// "from power up, reset, input channel change and gain change" (p. 3,
// Table 2). Counted as time, because the datasheet does not say when the
// first sample after a reset comes (docs/firmware/driver-review.md).
constexpr int64_t kSettlingUs = 50000;

// The 24-bit value as a signed 32-bit number.
constexpr int32_t signExtend(uint32_t raw) {
  return (raw & 0x800000u) != 0
             ? static_cast<int32_t>(raw & 0xFFFFFFu) - 0x1000000
             : static_cast<int32_t>(raw & 0xFFFFFFu);
}

}  // namespace hx711

class Hx711 : public LoadCellAdc {
 public:
  explicit Hx711(Hx711Pins& pins) : pins_(pins) {}

  const char* name() const override { return "HX711"; }
  // Load cell task, after the data-ready signal. Ok: a good sample.
  // NotReady: DOUT was not low, so nothing was read, or the sample came less
  // than 50 ms after restart() and is discarded. Invalid: a bad sample
  // (DOUT not high after pulse 25, or a value at either end of the range);
  // `counts` still holds it. IoError: a bad sample taken while the board
  // found no excitation current (Hx711Pins::excitationLost()).
  Status read(int32_t& counts) override;
  // Ok when at least one good sample and no bad one arrived since the last
  // self-test. Timeout: no sample. Invalid: a bad sample.
  Status selfTest() override;

  // Call after power-up or after the chip was reset through PD_SCK: samples
  // for the next 50 ms are discarded. Until the first call, the first read
  // counts as the restart.
  void restart() {
    restartUs_ = pins_.nowUs();
    restarted_ = true;
  }
  // DOUT low: the next sample is ready. The Load cell task asks after it
  // turns the data-ready interrupt back on (design, step 5).
  bool dataReady() { return !pins_.doutHigh(); }

 private:
  Hx711Pins& pins_;
  int64_t restartUs_ = 0;  // when restart() ran
  bool restarted_ = false;
  // Counted by the Load cell task, read and cleared by the self-test.
  std::atomic<uint32_t> good_{0};
  std::atomic<uint32_t> bad_{0};
};

}  // namespace safecracker
