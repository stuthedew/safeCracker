#include "target_as5600.h"

#include "board_nano_carrier.h"

namespace target {

bool WireAs5600Bus::begin() {
  return wire_.begin(board::kPinI2cSda, board::kPinI2cScl, board::kI2cClockHz);
}

// endTransmission() returns 0 on success, 2 for a NACK and 5 for a timeout
// (arduino-esp32 3.3.13, libraries/Wire/src/Wire.cpp). With sendStop false
// the write is held and sent together with the read that follows, after a
// repeated START (same file, requestFrom and i2cWriteReadNonStop).
// requestFrom() returns the number of bytes read and nothing else, so a
// failed read shows only as a short count: the driver calls that IoError.
safecracker::Status WireAs5600Bus::transfer(const uint8_t* w, size_t wlen,
                                            uint8_t* r, size_t rlen,
                                            size_t& got) {
  got = 0;
  if (wlen > 0) {
    wire_.beginTransmission(safecracker::as5600::kAddress);
    wire_.write(w, wlen);
    const uint8_t e = wire_.endTransmission(rlen == 0);
    if (e == 5) {
      return safecracker::Status::Timeout;
    }
    if (e != 0) {
      return safecracker::Status::IoError;
    }
  }
  if (rlen == 0) {
    return safecracker::Status::Ok;
  }
  const size_t n = wire_.requestFrom(safecracker::as5600::kAddress, rlen);
  for (size_t i = 0; i < n && i < rlen; ++i) {
    r[i] = static_cast<uint8_t>(wire_.read());
  }
  got = n < rlen ? n : rlen;
  return safecracker::Status::Ok;
}

// The address alone, with a STOP: Wire sends a write of no bytes as
// i2c_master_probe() (esp32-hal-i2c-ng.c, i2cWrite, "Probe device"), and
// endTransmission() returns 2 for ESP_ERR_NOT_FOUND (NACK) and 5 for
// ESP_ERR_TIMEOUT (Wire.cpp, arduino-esp32 3.3.13).
safecracker::Status WireAs5600Bus::probe() {
  wire_.beginTransmission(safecracker::as5600::kAddress);
  const uint8_t e = wire_.endTransmission(true);
  if (e == 0) {
    return safecracker::Status::Ok;
  }
  return e == 5 ? safecracker::Status::Timeout : safecracker::Status::IoError;
}

}  // namespace target
