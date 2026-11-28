// Simulated MB85RS FRAM chip and a store whose power can be cut after any
// byte. Behaviour follows datasheet DS501-00032-6v1-E (MB85RS2MTA):
// - a byte is written once its 8 bits are in, so a WRITE cut short leaves
//   every byte either new or old (p. 8);
// - writes need the write enable latch, which power-on resets (p. 5);
// - block protect makes WRITE skip the protected part (p. 11).
// A power loss that breaks the power-off sequence (chip select not held
// high, p. 17) is not covered by the datasheet; `garbleCutByte` models it
// as a byte of random value at the cut.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <random>
#include <vector>

#include "safecracker/devices/fram.h"

namespace fram_sim {

// Power cut after `limit` more bytes reach the memory array. A negative
// limit never cuts.
class Cutter {
 public:
  void arm(int64_t limit, bool garble = false, uint32_t seed = 1) {
    limit_ = limit;
    garble_ = garble;
    rng_.seed(seed);
  }
  void disarm() { limit_ = -1; }
  bool powered() const { return powered_; }
  void powerOn() { powered_ = true; }
  int64_t written() const { return written_; }
  // Writes one byte, or cuts the power instead. False once the power is off.
  bool put(uint8_t& cell, uint8_t value) {
    if (!powered_) {
      return false;
    }
    if (limit_ == 0) {
      powered_ = false;
      if (garble_) {
        cell = static_cast<uint8_t>(rng_());
      }
      return false;
    }
    if (limit_ > 0) {
      --limit_;
    }
    cell = value;
    ++written_;
    return true;
  }

 private:
  int64_t limit_ = -1;
  bool garble_ = false;
  bool powered_ = true;
  int64_t written_ = 0;
  std::mt19937 rng_;
};

class SimFram : public safecracker::FramBus {
 public:
  // Product ID 0x48 0x03 is the MB85RS2MTA (p. 9).
  explicit SimFram(uint8_t product1 = 0x48, uint8_t product2 = 0x03,
                   uint8_t manufacturer = 0x04, uint8_t continuation = 0x7F)
      : id_{manufacturer, continuation, product1, product2},
        mem_(safecracker::FramChip::bytesForDensity(product1 & 0x1F) <=
                     (1u << 20)
                 ? safecracker::FramChip::bytesForDensity(product1 & 0x1F)
                 : 0,
             0x5A) {}

  safecracker::Status write(const uint8_t* head, size_t headLen,
                            const uint8_t* data, size_t dataLen) override {
    ++transactions;
    if (!cut.powered() || headLen == 0) {
      return safecracker::Status::IoError;
    }
    switch (head[0]) {
      case safecracker::fram::kWren:
        wel_ = true;
        return safecracker::Status::Ok;
      case safecracker::fram::kWrdi:
        wel_ = false;
        return safecracker::Status::Ok;
      case safecracker::fram::kWrsr:
        if (wel_ && dataLen >= 1) {
          sr_ = static_cast<uint8_t>(data[0] & 0x8C);
        }
        return safecracker::Status::Ok;
      case safecracker::fram::kWrite:
        return writeArray(head, headLen, data, dataLen);
      default:
        return safecracker::Status::Ok;  // ignored, as an unknown op-code
    }
  }

  safecracker::Status read(const uint8_t* head, size_t headLen, uint8_t* out,
                           size_t len) override {
    ++transactions;
    if (!cut.powered() || headLen == 0) {
      return safecracker::Status::IoError;
    }
    if (head[0] == safecracker::fram::kRdid) {
      for (size_t i = 0; i < len; ++i) {
        out[i] = i < 4 ? id_[i] : id_[3];
      }
    } else if (head[0] == safecracker::fram::kRdsr) {
      for (size_t i = 0; i < len; ++i) {
        out[i] = static_cast<uint8_t>(sr_ | (wel_ ? 0x02 : 0));
      }
    } else if (head[0] == safecracker::fram::kRead && headLen == 4) {
      uint32_t a = addr(head);
      for (size_t i = 0; i < len; ++i) {
        out[i] = mem_[a];
        a = (a + 1) % mem_.size();
      }
    }
    return safecracker::Status::Ok;
  }

  // Power returns: the write enable latch is reset (p. 5).
  void powerOn() {
    cut.powerOn();
    wel_ = false;
  }
  std::vector<uint8_t>& memory() { return mem_; }
  void setStatusRegister(uint8_t sr) { sr_ = sr; }
  uint8_t statusRegister() const { return sr_; }

  Cutter cut;
  int writesWithoutWel = 0;
  int transactions = 0;

 private:
  uint32_t addr(const uint8_t* head) const {
    // The upper 6 address bits are ignored (p. 8); the size masks them.
    const uint32_t a = (static_cast<uint32_t>(head[1]) << 16) |
                       (static_cast<uint32_t>(head[2]) << 8) | head[3];
    return a % static_cast<uint32_t>(mem_.size());
  }
  bool isProtected(uint32_t a) const {
    const uint32_t n = static_cast<uint32_t>(mem_.size());
    switch (sr_ & 0x0C) {
      case 0x04:
        return a >= n - n / 4;
      case 0x08:
        return a >= n / 2;
      case 0x0C:
        return true;
      default:
        return false;
    }
  }
  safecracker::Status writeArray(const uint8_t* head, size_t headLen,
                                 const uint8_t* data, size_t dataLen) {
    if (headLen != 4 || mem_.empty()) {
      return safecracker::Status::Ok;
    }
    if (!wel_) {
      ++writesWithoutWel;
      return safecracker::Status::Ok;
    }
    uint32_t a = addr(head);
    for (size_t i = 0; i < dataLen; ++i) {
      uint8_t scratch = mem_[a];
      if (!cut.put(isProtected(a) ? scratch : mem_[a], data[i])) {
        return safecracker::Status::IoError;
      }
      a = (a + 1) % static_cast<uint32_t>(mem_.size());
    }
    return safecracker::Status::Ok;
  }

  uint8_t id_[4];
  std::vector<uint8_t> mem_;
  bool wel_ = false;
  uint8_t sr_ = 0;
};

// A memory store with the same power cut, for tests of the ring alone.
class CutStore : public safecracker::RingStore {
 public:
  explicit CutStore(uint32_t size) : mem_(size, 0xA5) {}
  uint32_t sizeBytes() const override {
    return static_cast<uint32_t>(mem_.size());
  }
  safecracker::Status read(uint32_t addr, uint8_t* out, size_t len) override {
    if (!cut.powered() || addr + len > mem_.size()) {
      return safecracker::Status::IoError;
    }
    for (size_t i = 0; i < len; ++i) {
      out[i] = mem_[addr + i];
    }
    return safecracker::Status::Ok;
  }
  safecracker::Status write(uint32_t addr, const uint8_t* data,
                            size_t len) override {
    if (addr + len > mem_.size()) {
      return safecracker::Status::Invalid;
    }
    for (size_t i = 0; i < len; ++i) {
      if (!cut.put(mem_[addr + i], data[i])) {
        return safecracker::Status::IoError;
      }
    }
    return safecracker::Status::Ok;
  }
  std::vector<uint8_t>& memory() { return mem_; }
  Cutter cut;

 private:
  std::vector<uint8_t> mem_;
};

class NoLock : public safecracker::Lockable {
 public:
  void lock() override { ++depth; }
  void unlock() override { --depth; }
  int depth = 0;
};

}  // namespace fram_sim
