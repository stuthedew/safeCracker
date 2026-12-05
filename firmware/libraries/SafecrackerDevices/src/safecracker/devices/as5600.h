// AS5600 dial angle sensor: a 12-bit magnetic rotary position sensor read
// over I2C. Register facts are from the ams AS5600 datasheet v1-02
// (2015-11-13); page numbers below are that document's. Design:
// docs/firmware-architecture.md, "Numbers", "Faults" (encoder row) and
// "Watchdogs and timeouts" (I2C row); decisions in docs/firmware/sensors.md.
// This driver has not run on a board.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/hal.h"

namespace safecracker {

// The I2C bus as the AS5600 driver sees it. The Target layer implements it
// with the Arduino Wire library (safecracker/target_as5600.h), the host
// tests with a simulated chip.
class As5600Bus {
 public:
  virtual ~As5600Bus() = default;
  // One transaction with the chip at as5600::kAddress: writes `wlen` bytes,
  // then reads `rlen` bytes after a repeated START. Either length may be 0.
  // `got` returns the number of bytes read. Returns Status::IoError when the
  // chip does not acknowledge, Status::Timeout when the bus times out.
  virtual Status transfer(const uint8_t* w, size_t wlen, uint8_t* r,
                          size_t rlen, size_t& got) = 0;
  // The chip's address alone, after a transaction that failed, to tell why:
  // Ok when the chip acknowledges, IoError when no chip does (NACK),
  // Timeout when the bus lines do not go high. A bus that cannot tell
  // answers IoError.
  virtual Status probe() { return Status::IoError; }
};

namespace as5600 {

constexpr uint8_t kAddress = 0x36;  // 7-bit slave address, p. 10
// Register map, p. 18 (Figure 21).
constexpr uint8_t kRegConfHigh = 0x07;  // WD, FTH(2:0), SF(1:0): CONF(13:8)
constexpr uint8_t kRegConfLow = 0x08;   // PWMF, OUTS, HYST, PM: CONF(7:0)
constexpr uint8_t kRegStatus = 0x0B;
constexpr uint8_t kRegRawAngle = 0x0C;  // RAW ANGLE(11:8); 0x0D holds (7:0)
constexpr uint8_t kRegAgc = 0x1A;
constexpr uint8_t kRegBurn = 0xFF;  // OTP burn commands: never written
// STATUS bits, p. 20 (Figure 23), at the positions of Figure 21.
constexpr uint8_t kStatusMh = 0x08;  // magnet too strong
constexpr uint8_t kStatusMl = 0x10;  // magnet too weak
constexpr uint8_t kStatusMd = 0x20;  // magnet detected
// CONF fields in the two register bytes, p. 19 (Figure 22).
constexpr uint8_t kConfHighFilter = 0x1F;  // FTH(2:0) and SF(1:0)
constexpr uint8_t kConfHighWd = 0x20;      // watchdog: 1 = on
constexpr uint8_t kConfLowPm = 0x03;       // power mode: 00 = NOM
constexpr uint32_t kCountsPerRev = 4096;   // 12 bits
// The filter setting is CONF bits 12 to 8 as one number: SF in bits 1:0
// (00 = 16x, the slowest), FTH in bits 4:2 (000 = slow filter only).
constexpr int32_t kFilterMax = 31;

}  // namespace as5600

// What the last STATUS read said about the magnet.
enum class Magnet : uint8_t { Unknown, Ok, Missing, TooWeak, TooStrong };

class As5600 : public AngleSensor {
 public:
  explicit As5600(As5600Bus& bus) : bus_(bus) {}

  const char* name() const override { return "AS5600"; }
  uint32_t countsPerRev() const override { return as5600::kCountsPerRev; }
  // Sets power mode NOM and the watchdog off, and with filter 0 to 31 the
  // SF and FTH fields. -1 keeps the chip's own filter. Each write is read
  // back. Status::Invalid for a filter outside -1 to 31.
  Status configure(int32_t filter) override;
  // STATUS and RAW ANGLE in one transfer. Status::Invalid when the magnet is
  // missing or out of range; `counts` holds the angle the chip gave.
  Status read(uint16_t& counts) override;
  // STATUS alone. Status::Invalid when the magnet is missing or out of range.
  Status selfTest() override;

  Magnet magnet() const { return magnet_.load(); }
  // After a failed transaction, what probe() found: "no_answer" (NACK),
  // "bus_stuck" (bus timeout) or "read_failed" (the chip answers its
  // address but the read failed). Else the magnet's state from the last
  // read or self-test; nullptr when it was fine.
  const char* problem() const override;
  // Automatic gain control value, for setting the magnet's distance: "the
  // gain value should be in the center of its range", 0 to 128 at 3.3 V
  // (p. 20). Not used while the robot runs.
  Status readAgc(uint8_t& agc);

 private:
  Status readRegs(uint8_t reg, uint8_t* out, size_t n);
  Status writeConf(uint8_t high, uint8_t low);
  Status judgeMagnet(uint8_t status);

  As5600Bus& bus_;
  // Written by the Encoder task, read by others.
  std::atomic<Magnet> magnet_{Magnet::Unknown};
  // The bus problem of the last transaction, nullptr when it worked.
  std::atomic<const char*> busProblem_{nullptr};
  void noteBus(Status s);
};

}  // namespace safecracker
