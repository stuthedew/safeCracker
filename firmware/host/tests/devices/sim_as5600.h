// Simulated AS5600 on its I2C bus, for the driver's host tests. It keeps a
// register file and an address pointer as the datasheet describes them
// (ams AS5600 datasheet v1-02, p. 13: the pointer is loaded by the first
// byte of a write and advances after each byte read or written). Faults are
// switched on by the test.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <array>

#include "safecracker/devices/as5600.h"

namespace sim {

class SimAs5600 : public safecracker::As5600Bus {
 public:
  SimAs5600() { setMagnet(safecracker::Magnet::Ok); }

  safecracker::Status transfer(const uint8_t* w, size_t wlen, uint8_t* r,
                               size_t rlen, size_t& got) override {
    ++transfers;
    got = 0;
    if (noAnswer) {
      return safecracker::Status::IoError;
    }
    if (timeout) {
      return safecracker::Status::Timeout;
    }
    write(w, wlen);
    const size_t n = rlen > shortBy ? rlen - shortBy : 0;
    for (size_t i = 0; i < n; ++i) {
      r[i] = regs[ptr];
      ptr = static_cast<uint8_t>(ptr + 1);
    }
    got = n;
    lastWrite = wlen > 0 ? w[0] : lastWrite;
    lastReadLen = rlen;
    return safecracker::Status::Ok;
  }

  void setAngle(uint16_t counts) {
    regs[0x0C] = static_cast<uint8_t>((counts >> 8) & 0x0F);
    regs[0x0D] = static_cast<uint8_t>(counts & 0xFF);
  }
  void setMagnet(safecracker::Magnet m) {
    using safecracker::Magnet;
    uint8_t s = 0x20;  // MD
    if (m == Magnet::Missing) {
      s = 0x10;  // field below the minimum: AGC at maximum gain, MD clear
    } else if (m == Magnet::TooWeak) {
      s = 0x30;
    } else if (m == Magnet::TooStrong) {
      s = 0x28;
    }
    regs[0x0B] = s;
  }

  std::array<uint8_t, 256> regs{};
  uint8_t ptr = 0;
  // Faults.
  // The chip's address alone (the driver sends it after a failure).
  safecracker::Status probe() override {
    ++probes;
    if (noAnswer) {
      return safecracker::Status::IoError;
    }
    return timeout ? safecracker::Status::Timeout : safecracker::Status::Ok;
  }
  int probes = 0;
  bool noAnswer = false;  // no acknowledge
  bool timeout = false;
  size_t shortBy = 0;         // bytes missing from each read
  bool ignoreWrites = false;  // writes are acknowledged but not stored
  // What happened.
  int transfers = 0;
  int burns = 0;  // writes to the BURN register 0xFF
  uint8_t lastWrite = 0;
  size_t lastReadLen = 0;

 private:
  // CONF and the start/stop registers are writable (p. 18, Figure 21).
  static bool writable(uint8_t reg) { return reg >= 0x01 && reg <= 0x08; }

  void write(const uint8_t* w, size_t wlen) {
    if (wlen == 0) {
      return;
    }
    ptr = w[0];
    for (size_t i = 1; i < wlen; ++i) {
      if (ptr == 0xFF) {
        ++burns;
      }
      if (writable(ptr) && !ignoreWrites) {
        regs[ptr] = w[i];
      }
      ptr = static_cast<uint8_t>(ptr + 1);
    }
  }
};

}  // namespace sim
