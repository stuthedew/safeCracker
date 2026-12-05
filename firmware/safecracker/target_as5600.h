// Target layer for the AS5600 dial angle sensor: the driver's I2C bus,
// implemented with the Arduino core's Wire library. The driver itself is
// <safecracker/devices/as5600.h>. This code compiles but has not run on a
// board (docs/firmware/sensors.md, On-target checks).
#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <safecracker/devices/as5600.h>

namespace target {

class WireAs5600Bus : public safecracker::As5600Bus {
 public:
  explicit WireAs5600Bus(TwoWire& wire) : wire_(wire) {}
  // Starts the bus on the board's pins and clock. False if the core refuses.
  bool begin();
  safecracker::Status transfer(const uint8_t* w, size_t wlen, uint8_t* r,
                               size_t rlen, size_t& got) override;
  safecracker::Status probe() override;

 private:
  TwoWire& wire_;
};

}  // namespace target
