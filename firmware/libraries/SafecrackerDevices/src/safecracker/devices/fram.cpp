// FRAM chip driver. Datasheet: RAMXEED MB85RS2MTA, DS501-00032-6v1-E.
#include "safecracker/devices/fram.h"

#include "safecracker/assert.h"

namespace safecracker {

void FramChip::address(uint8_t* head, uint8_t op, uint32_t addr) {
  // Op-code, then a 24-bit address, most significant byte first (p. 8).
  head[0] = op;
  head[1] = static_cast<uint8_t>(addr >> 16);
  head[2] = static_cast<uint8_t>(addr >> 8);
  head[3] = static_cast<uint8_t>(addr);
}

Status FramChip::command(uint8_t op) { return bus_.write(&op, 1, nullptr, 0); }

Status FramChip::readStatus(uint8_t& sr) {
  const uint8_t op = fram::kRdsr;
  return bus_.read(&op, 1, &sr, 1);
}

Status FramChip::begin() {
  size_ = 0;
  const uint8_t op = fram::kRdid;
  uint8_t b[4] = {};
  Status st = bus_.read(&op, 1, b, sizeof(b));
  if (st != Status::Ok) {
    return st;
  }
  id_ = FramId{b[0], b[1], b[2], b[3]};
  const bool allZero = (b[0] | b[1] | b[2] | b[3]) == 0;
  const bool allOne = (b[0] & b[1] & b[2] & b[3]) == 0xFF;
  if (allZero || allOne) {
    return Status::IoError;  // no chip drives the data line
  }
  const uint8_t density = b[2] & fram::kDensityMask;
  if (b[0] != fram::kManufacturer || b[1] != fram::kContinuation ||
      density < fram::kDensityMin || density > fram::kDensityMax) {
    return Status::Invalid;
  }
  // Block protect makes the chip ignore writes to part of the array
  // (p. 11). The WP pin is tied high on the board, so WRSR is allowed.
  uint8_t sr = 0;
  st = readStatus(sr);
  if (st == Status::Ok &&
      (sr & (fram::kSrBp1 | fram::kSrBp0 | fram::kSrWpen))) {
    const uint8_t clear = 0;
    st = command(fram::kWren);
    if (st == Status::Ok) {
      st = bus_.write(&fram::kWrsr, 1, &clear, 1);
    }
    if (st == Status::Ok) {
      st = readStatus(sr);
    }
  }
  if (st != Status::Ok) {
    return st;
  }
  if ((sr & (fram::kSrBp1 | fram::kSrBp0)) != 0) {
    return Status::Refused;  // still protected
  }
  size_ = bytesForDensity(density);
  return Status::Ok;
}

Status FramChip::rangeOk(uint32_t addr, size_t len) const {
  if (size_ == 0) {
    return Status::NotReady;
  }
  // The address counter rolls over at the top (p. 8); the ring never
  // relies on that, so a transfer past the end is refused.
  return addr <= size_ && len <= size_ - addr ? Status::Ok : Status::Invalid;
}

Status FramChip::read(uint32_t addr, uint8_t* out, size_t len) {
  const Status st = rangeOk(addr, len);
  if (st != Status::Ok) {
    return st;
  }
  uint8_t head[4];
  address(head, fram::kRead, addr);
  return bus_.read(head, sizeof(head), out, len);
}

Status FramChip::write(uint32_t addr, const uint8_t* data, size_t len) {
  Status st = rangeOk(addr, len);
  if (st != Status::Ok) {
    return st;
  }
  SAFECRACKER_ASSERT(data != nullptr || len == 0);
  st = command(fram::kWren);
  if (st != Status::Ok) {
    return st;
  }
  uint8_t head[4];
  address(head, fram::kWrite, addr);
  return bus_.write(head, sizeof(head), data, len);
}

}  // namespace safecracker
