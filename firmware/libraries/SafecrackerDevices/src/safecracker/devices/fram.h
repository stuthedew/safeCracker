// FRAM chip driver: RAMXEED (formerly Fujitsu) MB85RS SPI FRAM with 24-bit
// addresses, such as the MB85RS2MTA (2 Mbit, 256 KB). On circuit v2 the FRAM
// board is optional (docs/breadboard-wiring.md, "FRAM (optional)").
// Every command is from datasheet DS501-00032-6v1-E (MB85RS2MTA), pp. 5-9.
// Decisions and on-target checks: docs/firmware/sample-log.md.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/devices/sample_ring.h"
#include "safecracker/hal.h"

namespace safecracker {

// One SPI transaction per call, SPI mode 0, most significant bit first.
// The Target layer implements it with the Arduino SPI library
// (safecracker/target_fram.h); the host tests with a simulated chip.
class FramBus {
 public:
  virtual ~FramBus() = default;
  // Chip select low, `head` out, then `data` out, chip select high.
  virtual Status write(const uint8_t* head, size_t headLen, const uint8_t* data,
                       size_t dataLen) = 0;
  // Chip select low, `head` out, then `len` bytes in, chip select high.
  virtual Status read(const uint8_t* head, size_t headLen, uint8_t* out,
                      size_t len) = 0;
};

// Op-codes (datasheet p. 5).
namespace fram {
constexpr uint8_t kWren = 0x06;  // set the write enable latch
constexpr uint8_t kWrdi = 0x04;  // reset the write enable latch
constexpr uint8_t kRdsr = 0x05;  // read the status register
constexpr uint8_t kWrsr = 0x01;  // write the status register
constexpr uint8_t kRead = 0x03;
constexpr uint8_t kWrite = 0x02;
constexpr uint8_t kRdid = 0x9F;  // read device ID

// Status register bits (p. 5).
constexpr uint8_t kSrWpen = 0x80;  // status register write protect
constexpr uint8_t kSrBp1 = 0x08;   // block protect
constexpr uint8_t kSrBp0 = 0x04;
constexpr uint8_t kSrWel = 0x02;  // write enable latch

// Device ID (p. 9): manufacturer 04h (RAMXEED), continuation code 7Fh, and
// the low five bits of the first product ID byte are the density code.
constexpr uint8_t kManufacturer = 0x04;
constexpr uint8_t kContinuation = 0x7F;
constexpr uint8_t kDensityMask = 0x1F;
// Density codes taken: 7 (1 Mbit) to 9 (4 Mbit). Each has 24-bit
// addresses; parts of 512 Kbit and less take 16-bit addresses (Adafruit
// FRAM SPI library, which sets 3 address bytes above 64 KB).
constexpr uint8_t kDensityMin = 7;
constexpr uint8_t kDensityMax = 9;
}  // namespace fram

struct FramId {
  uint8_t manufacturer;
  uint8_t continuation;
  uint8_t product1;
  uint8_t product2;
};

class FramChip : public RingStore {
 public:
  explicit FramChip(FramBus& bus) : bus_(bus) {}

  // Reads the device ID, sizes the chip from its density code and clears
  // the block protect bits if a previous owner set them. Status::IoError:
  // nothing answers (the ID reads all zeros or all ones). Status::Invalid:
  // a chip answers that this driver does not know. The caller then falls
  // back to the ring in RAM (docs/firmware-architecture.md, "Firmware
  // parts").
  Status begin();
  const FramId& id() const { return id_; }

  // RingStore. sizeBytes() is 0 until begin() succeeds.
  uint32_t sizeBytes() const override { return size_; }
  Status read(uint32_t addr, uint8_t* out, size_t len) override;
  // Sends WREN before every WRITE: the write enable latch is reset at power
  // on (p. 5), so a chip that restarted on its own would ignore the write.
  Status write(uint32_t addr, const uint8_t* data, size_t len) override;

  // Density code to size in bytes: 1 KB shifted left by the code. Matches
  // every RAMXEED entry of the Adafruit FRAM SPI library's device table.
  static uint32_t bytesForDensity(uint8_t density) {
    return uint32_t{1024} << density;
  }

 private:
  Status readStatus(uint8_t& sr);
  Status command(uint8_t op);
  Status rangeOk(uint32_t addr, size_t len) const;
  static void address(uint8_t* head, uint8_t op, uint32_t addr);

  FramBus& bus_;
  FramId id_{};
  uint32_t size_ = 0;
};

// The robot's SampleLog: the sample ring on the FRAM chip.
class FramLog : public SampleRing {
 public:
  // `newId` gives the ring id for a blank chip (sample_ring.h, ringId()).
  FramLog(FramChip& chip, Lockable& writeLock, uint32_t (*newId)() = nullptr)
      : SampleRing(chip, writeLock, "fram", true, newId) {}
};

}  // namespace safecracker
