// Simulated HX711 on its two pins, for the driver's host tests. It follows
// the serial interface of the datasheet (Avia HX711 V2.0, p. 4, Fig. 2):
// DOUT low when a conversion is ready, each PD_SCK pulse shifts out one bit
// MSB first, and the 25th pulse pulls DOUT high. Faults are switched on by
// the test.
#pragma once
#include <stdint.h>

#include "safecracker/devices/hx711.h"

namespace sim {

class SimHx711 : public safecracker::Hx711Pins {
 public:
  // A new conversion: DOUT goes low.
  void convert(uint32_t raw24) {
    raw = raw24 & 0xFFFFFFu;
    seen = 0;
    ready = true;
  }

  bool doutHigh() override {
    if (stuckLow) {
      return false;
    }
    return stuckHigh || !ready;
  }

  bool pulse() override {
    ++pulses;
    const int ours = pulses;
    if (ours == missPulse) {
      return doutHigh();  // the chip did not see this edge
    }
    chipPulse();
    if (ours == extraPulse) {
      chipPulse();  // a glitch: the chip saw two edges
    }
    if (stuckLow) {
      return false;
    }
    return doutHigh() ? true : level;
  }

  int64_t nowUs() override { return now; }
  bool excitationLost() override { return noExcitation; }

  int64_t now = 0;  // microseconds, moved on by the test
  uint32_t raw = 0;
  bool ready = false;
  int seen = 0;    // pulses the chip has seen in this conversion
  int pulses = 0;  // pulses the driver has sent, all conversions
  bool level = false;
  // Faults.
  bool stuckHigh = false;     // no chip, or DOUT held high: never ready
  bool stuckLow = false;      // DOUT held low
  int missPulse = 0;          // number (1-based, of `pulses`) the chip misses
  int extraPulse = 0;         // number the chip sees twice
  bool noExcitation = false;  // a broken E+ or E- wire, seen by the board

 private:
  void chipPulse() {
    ++seen;
    if (seen <= safecracker::hx711::kDataBits) {
      level = ((raw >> (safecracker::hx711::kDataBits - seen)) & 1u) != 0;
    } else {
      ready = false;  // pulse 25 and later: DOUT back high
      level = true;
    }
  }
};

}  // namespace sim
