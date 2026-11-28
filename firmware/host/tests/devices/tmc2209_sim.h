// Simulated TMC2209 on its single-wire UART, with the board's enable line,
// motor-supply sense and DIAG, plus a simulated step generator. Register
// model from the TMC2209 datasheet rev 1.09 (cited as DS p. n): IFCNT counts
// accepted writes (p. 18), GSTAT flags clear on a written 1 (p. 24), every
// register goes back to its reset value when the supply returns (p. 23,
// "Reset default"), and the chip neither answers nor counts without motor
// supply (Klipper's TMC driver guide: the driver "generally needs motor power
// before it can communicate"). After a datagram it rejects, the chip ignores
// the line until it has been idle for 12 bit times (p. 18); waitIdle() is
// that idle time here.
#pragma once
#include <stdint.h>
#include <string.h>

#include <deque>
#include <map>
#include <vector>

#include "safecracker/devices/tmc2209.h"

namespace simtmc {

namespace t = safecracker::tmc2209;

class Chip : public safecracker::Tmc2209Port {
 public:
  // otp: the value of OTP_READ. 0 = factory state apart from the clock trim.
  explicit Chip(uint8_t address = 3, uint32_t otp = 0)
      : address_(address), otp_(otp) {
    powerOn();
  }

  // ---- what the tests change
  void powerOff() { powered_ = false; }
  void powerOn() {
    powered_ = true;
    regs_.clear();
    // GCONF: I_scale_analog=1, multistep_filt=1, the OTP bits 0 (p. 23).
    regs_[t::kGconf] = 0x101 | (((otp_ >> 23) & 1u) << 2);
    regs_[t::kGstat] = t::kGstatReset;
    regs_[t::kIfcnt] = 0;
    regs_[t::kOtpRead] = otp_;
    // IRUN=31, IHOLD and IHOLDDELAY from OTP (p. 28).
    regs_[t::kIholdIrun] = 31u << 8 | 16u | 1u << 16;
    regs_[t::kChopconf] = 0x10000053;
    regs_[t::kDrvStatus] = 0;
  }
  void setDrvStatus(uint32_t v) { regs_[t::kDrvStatus] = v; }
  void setGstatBits(uint32_t bits) { regs_[t::kGstat] |= bits; }
  uint32_t reg(uint8_t r) { return regs_[r]; }
  bool hasWritten(uint8_t r) const { return written_.count(r) != 0; }
  int writes(uint8_t r) const {
    const auto it = written_.find(r);
    return it == written_.end() ? 0 : it->second;
  }
  // Failures to inject, each for the next `n` datagrams.
  int badCrcReplies = 0;  // replies with a wrong checksum
  int lostWrites = 0;     // writes the chip does not accept (seen as errors)
  int shortReplies = 0;   // replies cut after 3 bytes
  bool echo = true;       // false: the TX path is broken
  uint32_t version = t::kVersion;  // IOIN bits 31..24
  bool spreadPin = false;          // the SPREAD pin's level, IOIN bit 8
  int idleWaits = 0;

  // ---- board pins
  bool enabled = false;
  bool enableLineOpen = false;  // the Stop button's EN contact is open
  int32_t pinMv = 1045;         // 11.5 V / 11
  bool diag = false;
  int datagrams = 0;

  // ---- Tmc2209Port
  void discardInput() override { rx_.clear(); }
  void waitIdle() override {
    ++idleWaits;
    recovering_ = false;
  }
  void send(const uint8_t* data, size_t len) override {
    ++datagrams;
    if (echo) {
      rx_.insert(rx_.end(), data, data + len);
    }
    handle(std::vector<uint8_t>(data, data + len));
  }
  size_t receive(uint8_t* out, size_t len, uint32_t) override {
    size_t n = 0;
    while (n < len && !rx_.empty()) {
      out[n++] = rx_.front();
      rx_.pop_front();
    }
    return n;
  }
  void setEnable(bool on) override { enabled = on; }
  bool enableLineHigh() override { return !enabled || enableLineOpen; }
  int32_t supplySenseMv() override { return pinMv; }
  bool diagHigh() override { return diag; }

 private:
  void handle(const std::vector<uint8_t>& d) {
    if (!powered_ || recovering_ || d.size() < 4 || d[0] != t::kSync ||
        d[1] != address_ || t::crc8(d.data(), d.size() - 1) != d.back()) {
      return;
    }
    const uint8_t reg = d[2] & 0x7F;
    if ((d[2] & t::kWriteBit) != 0) {
      if (d.size() == t::kWriteLength) {
        write(reg, static_cast<uint32_t>(d[3]) << 24 | d[4] << 16 | d[5] << 8 |
                       d[6]);
      }
    } else if (d.size() == t::kReadLength) {
      reply(reg);
    }
  }
  void write(uint8_t reg, uint32_t v) {
    if (lostWrites > 0) {
      --lostWrites;
      recovering_ = true;
      return;
    }
    regs_[t::kIfcnt] = (regs_[t::kIfcnt] + 1) & 0xFF;
    ++written_[reg];
    if (reg == t::kGstat) {
      regs_[reg] &= ~v;  // write 1 to clear
    } else {
      regs_[reg] = v;
    }
  }
  void reply(uint8_t reg) {
    uint32_t v = regs_[reg];
    if (reg == t::kIoin) {
      // MS1 (bit 2) and MS2 (bit 3) give the node address (p. 15).
      v = version << t::kIoinVersionShift | (spreadPin ? t::kIoinSpread : 0u) |
          (address_ & 1u) << 2 | (address_ >> 1 & 1u) << 3;
    }
    uint8_t out[t::kReplyLength] = {t::kSync,
                                    t::kMasterAddress,
                                    reg,
                                    static_cast<uint8_t>(v >> 24),
                                    static_cast<uint8_t>(v >> 16),
                                    static_cast<uint8_t>(v >> 8),
                                    static_cast<uint8_t>(v),
                                    0};
    out[7] = t::crc8(out, 7);
    if (badCrcReplies > 0) {
      --badCrcReplies;
      out[7] ^= 0xFF;
    }
    size_t len = t::kReplyLength;
    if (shortReplies > 0) {
      --shortReplies;
      len = 3;
    }
    rx_.insert(rx_.end(), out, out + len);
  }

  uint8_t address_;
  uint32_t otp_;
  bool powered_ = true;
  bool recovering_ = false;
  std::map<uint8_t, uint32_t> regs_;
  std::map<uint8_t, int> written_;
  std::deque<uint8_t> rx_;
};

class Steps : public safecracker::StepGenerator {
 public:
  bool isReady = true;
  uint32_t speed = 0;
  uint32_t accel = 0;
  int32_t lastMove = 0;
  int runs = 0;
  bool forward = false;
  bool running = false;
  bool forced = false;
  int32_t counter = 0;

  bool ready() const override { return isReady; }
  safecracker::Status setSpeedInMilliHz(uint32_t mHz) override {
    speed = mHz;
    return safecracker::Status::Ok;
  }
  safecracker::Status setAcceleration(uint32_t a) override {
    accel = a;
    return safecracker::Status::Ok;
  }
  safecracker::Status move(int32_t steps) override {
    lastMove = steps;
    running = steps != 0;
    return safecracker::Status::Ok;
  }
  safecracker::Status run(bool fwd) override {
    ++runs;
    forward = fwd;
    running = true;
    return safecracker::Status::Ok;
  }
  void stopMove() override { running = false; }
  void forceStop() override {
    forced = true;
    running = false;
  }
  bool isRunning() const override { return running; }
  int32_t pulseCount() const override { return counter; }
};

}  // namespace simtmc
