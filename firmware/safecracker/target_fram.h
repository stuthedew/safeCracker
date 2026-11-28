// Target layer of the sample log: the FRAM chip's SPI transactions with the
// Arduino SPI library. The driver and the ring are plain C++ in the
// SafecrackerDevices library (safecracker/devices/fram.h and
// sample_ring.h). This has NOT run on a board yet; the checks to run on the
// first board are in docs/firmware/sample-log.md.
//
// Use, at initialization and before the tasks start:
//   target::SpiFramBus framBus;  framBus.begin();
//   safecracker::FramChip chip(framBus);
//   if (chip.begin() == Ok) { FramLog log(chip, lock); log.open(report); }
//   otherwise the ring in RAM.
#pragma once
#include <SafecrackerDevices.h>
#include <safecracker/devices/fram.h>

namespace target {

class SpiFramBus : public safecracker::FramBus {
 public:
  // Starts the SPI bus on its default pins and sets chip select high.
  void begin();
  // The Arduino SPI library reports no errors, so both return Ok. A chip
  // that does not answer shows up as a device ID of all ones, and a write
  // that does not stick as a failed read-back in the ring.
  safecracker::Status write(const uint8_t* head, size_t headLen,
                            const uint8_t* data, size_t dataLen) override;
  safecracker::Status read(const uint8_t* head, size_t headLen, uint8_t* out,
                           size_t len) override;
};

}  // namespace target
