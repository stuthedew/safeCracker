// Target layer for the HX711 load cell amplifier: the driver's two pins,
// implemented with the Arduino core. The driver itself is
// <safecracker/devices/hx711.h>. The data-ready interrupt belongs to the
// Load cell task and is not here. This code compiles but has not run on a
// board (docs/firmware/sensors.md, On-target checks).
#pragma once
#include <Arduino.h>
#include <esp_timer.h>
#include <safecracker/devices/hx711.h>

namespace target {

class GpioHx711Pins : public safecracker::Hx711Pins {
 public:
  // Sets the pins, selects 80 samples/s, and resets the chip through
  // PD_SCK. Call driver.restart() afterwards.
  void begin();
  bool doutHigh() override;
  bool pulse() override;
  int64_t nowUs() override;
  bool excitationLost() override;

 private:
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};

}  // namespace target
