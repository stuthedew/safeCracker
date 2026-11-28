// RamLog: the sample ring kept in RAM. It is the fallback when no FRAM chip
// answers, and the log of the host build. It does not survive a power loss,
// so F9 does not hold while it is in use (docs/firmware-architecture.md,
// "Data logging").
#pragma once
#include "safecracker/hal.h"

namespace safecracker {

class RamLog : public SampleLog {
 public:
  // `buffer` is allocated once, at initialization (Power of Ten, rule 3).
  RamLog(Sample* buffer, uint32_t capacity) : buf_(buffer), cap_(capacity) {}

  const char* name() const override { return "ram"; }
  bool survivesPowerLoss() const override { return false; }
  uint32_t capacity() const override { return cap_; }
  uint32_t unsavedCount() const override { return unsaved_; }

  Status append(const Sample& s) override {
    if (buf_ == nullptr || cap_ == 0) {
      return Status::IoError;
    }
    buf_[s.seq % cap_] = s;
    if (count_ < cap_) {
      ++count_;
    }
    if (unsaved_ < cap_) {
      ++unsaved_;
    }
    newest_ = s.seq;
    return Status::Ok;
  }

  Status read(uint32_t seq, Sample& out) const override {
    if (count_ == 0 || seq > newest_ || newest_ - seq >= count_) {
      return Status::Invalid;
    }
    out = buf_[seq % cap_];
    return out.seq == seq ? Status::Ok : Status::Invalid;
  }

  void markSaved(uint32_t lastSavedSeq) override {
    unsaved_ =
        (count_ > 0 && lastSavedSeq < newest_) ? newest_ - lastSavedSeq : 0;
  }

 private:
  Sample* buf_;
  uint32_t cap_;
  uint32_t count_ = 0;
  uint32_t unsaved_ = 0;
  uint32_t newest_ = 0;
};

}  // namespace safecracker
