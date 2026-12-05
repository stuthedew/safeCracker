#include "safecracker/devices/as5600.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {
constexpr size_t kMaxRead = 3;  // STATUS and the two RAW ANGLE bytes
}  // namespace

// Sets the address pointer, then reads `n` registers from it in the same
// transaction. The pointer advances after each byte, so sequential reads are
// possible (p. 13, "Reading").
Status As5600::readRegs(uint8_t reg, uint8_t* out, size_t n) {
  SAFECRACKER_ASSERT(out != nullptr && n > 0 && n <= kMaxRead);
  size_t got = 0;
  const Status s = bus_.transfer(&reg, 1, out, n, got);
  if (s != Status::Ok) {
    return s;
  }
  return got == n ? Status::Ok : Status::IoError;  // short read
}

// Both CONF bytes in one page write (p. 13, "Writing").
Status As5600::writeConf(uint8_t high, uint8_t low) {
  const uint8_t w[3] = {as5600::kRegConfHigh, high, low};
  // OTP burns are permanent and limited (p. 20); this driver never sends one.
  SAFECRACKER_ASSERT(w[0] != as5600::kRegBurn);
  size_t got = 0;
  return bus_.transfer(w, sizeof w, nullptr, 0, got);
}

// MD clear means no magnet; ML and MH mean the gain control ran out of range
// (p. 20, Figure 23). Any of the three is an encoder fault (design, Faults).
Status As5600::judgeMagnet(uint8_t status) {
  Magnet m = Magnet::Ok;
  if ((status & as5600::kStatusMd) == 0) {
    m = Magnet::Missing;
  } else if ((status & as5600::kStatusMl) != 0) {
    m = Magnet::TooWeak;
  } else if ((status & as5600::kStatusMh) != 0) {
    m = Magnet::TooStrong;
  }
  magnet_.store(m);
  return m == Magnet::Ok ? Status::Ok : Status::Invalid;
}

// "To change a configuration, read out the register, modify only the desired
// bits and write the new configuration" (p. 18, note 1). The low power modes
// poll every 5 to 100 ms (p. 5) and the watchdog switches to the slowest of
// them after a minute at rest (p. 31), so both are switched off: the design
// reads the angle every 1 ms.
Status As5600::configure(int32_t filter) {
  if (filter < -1 || filter > as5600::kFilterMax) {
    return Status::Invalid;
  }
  uint8_t conf[2] = {0, 0};
  Status s = readRegs(as5600::kRegConfHigh, conf, 2);
  noteBus(s);
  if (s != Status::Ok) {
    return s;
  }
  uint8_t high = conf[0] & static_cast<uint8_t>(~as5600::kConfHighWd);
  if (filter >= 0) {
    high = (high & static_cast<uint8_t>(~as5600::kConfHighFilter)) |
           static_cast<uint8_t>(filter);
  }
  const uint8_t low = conf[1] & static_cast<uint8_t>(~as5600::kConfLowPm);
  s = writeConf(high, low);
  if (s == Status::Ok) {
    s = readRegs(as5600::kRegConfHigh, conf, 2);
  }
  noteBus(s);
  if (s != Status::Ok) {
    return s;
  }
  constexpr uint8_t kHighMine = as5600::kConfHighFilter | as5600::kConfHighWd;
  const bool took = (conf[0] & kHighMine) == (high & kHighMine) &&
                    (conf[1] & as5600::kConfLowPm) == 0;
  if (!took) {
    busProblem_.store("write_failed");  // it answers but kept its old CONF
    return Status::IoError;
  }
  return Status::Ok;
}

// STATUS (0x0B) is followed by RAW ANGLE (0x0C, 0x0D), so one 3-byte read
// returns both. RAW ANGLE is "the unscaled and unmodified angle" (p. 19).
Status As5600::read(uint16_t& counts) {
  uint8_t b[kMaxRead] = {0, 0, 0};
  const Status s = readRegs(as5600::kRegStatus, b, kMaxRead);
  noteBus(s);
  if (s != Status::Ok) {
    return s;
  }
  counts = static_cast<uint16_t>(((b[1] & 0x0F) << 8) | b[2]);
  return judgeMagnet(b[0]);
}

Status As5600::selfTest() {
  uint8_t status = 0;
  const Status s = readRegs(as5600::kRegStatus, &status, 1);
  noteBus(s);
  if (s != Status::Ok) {
    return s;
  }
  return judgeMagnet(status);
}

// The bus driver reports a failed read only as a short count (target bus),
// so the chip's address is sent alone to tell a missing chip from a bus
// that is held low. ESP-IDF's i2c_master_probe() returns ESP_ERR_NOT_FOUND
// for a NACK and ESP_ERR_TIMEOUT when the bus is busy, "usually caused by
// pull-up resistors not be connected properly" (i2c_master.h, v5.5).
void As5600::noteBus(Status s) {
  if (s == Status::Ok) {
    busProblem_.store(nullptr);
    return;
  }
  switch (bus_.probe()) {
    case Status::Ok:
      busProblem_.store("read_failed");
      break;
    case Status::Timeout:
      busProblem_.store("bus_stuck");
      break;
    default:
      busProblem_.store("no_answer");
      break;
  }
}

const char* As5600::problem() const {
  const char* bus = busProblem_.load();
  if (bus != nullptr) {
    return bus;
  }
  switch (magnet_.load()) {
    case Magnet::Missing:
      return "no_magnet";
    case Magnet::TooWeak:
      return "magnet_weak";
    case Magnet::TooStrong:
      return "magnet_strong";
    case Magnet::Unknown:
    case Magnet::Ok:
      return nullptr;
  }
  return nullptr;
}

Status As5600::readAgc(uint8_t& agc) {
  return readRegs(as5600::kRegAgc, &agc, 1);
}

}  // namespace safecracker
