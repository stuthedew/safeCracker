// The fault window (sample_window.h).
#include "safecracker/devices/sample_window.h"

#include <string.h>

#include "safecracker/assert.h"
#include "safecracker/crc32.h"

namespace safecracker {

namespace {

constexpr uint32_t kMagic = 0x57424353u;  // "SCBW" read as little-endian
constexpr uint8_t kVersion = 1;
constexpr uint32_t kStateAt = 16;
constexpr uint32_t kStateBytes = 16;
constexpr uint32_t kRecordsPerRead = 16;
constexpr uint32_t kGenMax = (1u << 30) - 1;
constexpr uint32_t kFrozenBit = 1u << 30;
constexpr uint32_t kReleasedBit = 1u << 31;
constexpr int32_t kRawMin = -(1 << 23);
constexpr int32_t kRawMax = (1 << 23) - 1;

void put32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

// CRC-8 with the polynomial x^8 + x^2 + x + 1 (0x07), as SMBus uses for its
// packet error code, started at 0xFF so that a cleared record (all zero)
// fails it. One byte a record: the record is checked only for a write a
// power cut left incomplete, which only the newest record can be.
uint8_t crc8(const uint8_t* p, size_t n) {
  uint8_t c = 0xFF;
  for (size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int b = 0; b < 8; ++b) {
      c = (c & 0x80) != 0 ? static_cast<uint8_t>((c << 1) ^ 0x07)
                          : static_cast<uint8_t>(c << 1);
    }
  }
  return c;
}

// Record layout: seq 0-3, time (low half) 4-7, steps 8-11, angle 12-15,
// load cell 16-18 (24 bits), flags 19, CRC-8 20.
void encode(const Sample& s, uint8_t* b) {
  put32(b, s.seq);
  put32(b + 4, static_cast<uint32_t>(static_cast<uint64_t>(s.tUs)));
  put32(b + 8, static_cast<uint32_t>(s.steps));
  put32(b + 12, static_cast<uint32_t>(s.angleMdeg));
  const uint32_t raw = static_cast<uint32_t>(s.raw);
  b[16] = static_cast<uint8_t>(raw);
  b[17] = static_cast<uint8_t>(raw >> 8);
  b[18] = static_cast<uint8_t>(raw >> 16);
  b[19] = static_cast<uint8_t>(s.flags);
  b[20] = crc8(b, 20);
}

bool valid(const uint8_t* b) { return b[20] == crc8(b, 20); }

// The state is written at a freeze, a release and when the time's high half
// changes, every 71.6 minutes: 2^30 generations are about 146,000 years
// of the last alone. Past the top the count stays there, and the copy
// written last may then lose to the other one once.
uint32_t nextGen(uint32_t gen) { return gen >= kGenMax ? kGenMax : gen + 1; }

}  // namespace

uint32_t RegionStore::sizeBytes() const {
  const uint32_t under = under_.sizeBytes();
  if (under <= base_) {
    return 0;
  }
  return under - base_ < size_ ? under - base_ : size_;
}

Status RegionStore::read(uint32_t addr, uint8_t* out, size_t len) {
  const uint32_t size = sizeBytes();
  if (size == 0 || addr > size || len > size - addr) {
    return Status::Invalid;
  }
  return under_.read(base_ + addr, out, len);
}

Status RegionStore::write(uint32_t addr, const uint8_t* data, size_t len) {
  const uint32_t size = sizeBytes();
  if (size == 0 || addr > size || len > size - addr) {
    return Status::Invalid;
  }
  return under_.write(base_ + addr, data, len);
}

SampleWindow::SampleWindow(RingStore& store, Lockable& lock,
                           bool survivesPowerLoss)
    : store_(store), lock_(lock), survives_(survivesPowerLoss) {}

Status SampleWindow::format() {
  uint8_t h[16] = {};
  put32(h, kMagic);
  h[4] = kVersion;
  h[5] = static_cast<uint8_t>(kWindowRecordBytes);
  put32(h + 6, cap_);
  put32(h + 12, crc32(h, 12));
  Status s = store_.write(0, h, sizeof h);
  if (s != Status::Ok) {
    return s;
  }
  // Both state copies, so that an old copy from another layout never
  // counts. Records from before are void: the state names no sample.
  state_ = State{1, false, false, 0, 0};
  s = writeState(state_);
  if (s == Status::Ok) {
    s = writeState(state_);
  }
  // Records left by another layout must not pass as samples: clear them.
  uint8_t zero[kRecordsPerRead * kWindowRecordBytes] = {};
  for (uint32_t i = 0; i < cap_ && s == Status::Ok; i += kRecordsPerRead) {
    const uint32_t n = cap_ - i < kRecordsPerRead ? cap_ - i : kRecordsPerRead;
    s = store_.write(recordAddr(i), zero, size_t{n} * kWindowRecordBytes);
  }
  return s;
}

// The copy written is the one the newest state is not in: a power cut
// during the write leaves the other copy whole (as the ring's saved mark).
Status SampleWindow::writeState(const State& in) {
  State a{};
  State b{};
  const bool okA = readState(0, a);
  const bool okB = readState(1, b);
  uint8_t copy = 0;
  if (okA && (!okB || a.gen >= b.gen)) {
    copy = 1;  // copy 0 is the newest: write copy 1
  }
  // Bytes 0-3: the generation in bits 0 to 29, frozen in bit 30, "a sample
  // was released" in bit 31. Then the time's high half, the newest sample
  // released and the CRC-32 of bytes 0-11.
  uint8_t m[kStateBytes] = {};
  SAFECRACKER_ASSERT(in.gen <= kGenMax);
  put32(m, in.gen | (in.frozen ? kFrozenBit : 0) |
               (in.hasReleased ? kReleasedBit : 0));
  put32(m + 4, in.timeHigh);
  put32(m + 8, in.released);
  put32(m + 12, crc32(m, 12));
  return store_.write(kStateAt + copy * kStateBytes, m, sizeof m);
}

bool SampleWindow::readState(uint8_t copy, State& out) const {
  uint8_t m[kStateBytes] = {};
  if (store_.read(kStateAt + copy * kStateBytes, m, sizeof m) != Status::Ok ||
      get32(m + 12) != crc32(m, 12)) {
    return false;
  }
  const uint32_t word = get32(m);
  out.gen = word & kGenMax;
  out.frozen = (word & kFrozenBit) != 0;
  out.hasReleased = (word & kReleasedBit) != 0;
  out.timeHigh = get32(m + 4);
  out.released = get32(m + 8);
  return true;
}

Status SampleWindow::open() {
  phase_ = Phase::Closed;
  const uint32_t size = store_.sizeBytes();
  if (size < windowBytes(1)) {
    return Status::Invalid;
  }
  cap_ = (size - kWindowHeadBytes) / kWindowRecordBytes;
  uint8_t h[16] = {};
  if (store_.read(0, h, sizeof h) != Status::Ok) {
    return Status::IoError;
  }
  const bool ours = get32(h) == kMagic && h[4] == kVersion &&
                    h[5] == kWindowRecordBytes && get32(h + 6) == cap_ &&
                    get32(h + 12) == crc32(h, 12);
  if (!ours) {
    const Status f = format();
    if (f != Status::Ok) {
      return f;
    }
  }
  State a{};
  State b{};
  const bool okA = readState(0, a);
  const bool okB = readState(1, b);
  if (!okA && !okB) {
    const Status f = format();  // both copies damaged: nothing is known
    if (f != Status::Ok) {
      return f;
    }
  } else {
    state_ = okA && (!okB || a.gen >= b.gen) ? a : b;
  }
  const Status s = scan();
  if (s == Status::Ok) {
    phase_ = state_.frozen ? Phase::Frozen : Phase::Open;
  }
  return s;
}

// Finds the newest valid record above the released number, and how many
// such records lie before it without a break.
Status SampleWindow::scan() {
  hasSeq_ = state_.hasReleased;
  newestSeq_ = state_.released;
  count_ = 0;
  head_ = 0;
  bool found = false;
  uint32_t newestAt = 0;
  uint8_t buf[kRecordsPerRead * kWindowRecordBytes];
  for (uint32_t i = 0; i < cap_; i += kRecordsPerRead) {
    const uint32_t n = cap_ - i < kRecordsPerRead ? cap_ - i : kRecordsPerRead;
    if (store_.read(recordAddr(i), buf, size_t{n} * kWindowRecordBytes) !=
        Status::Ok) {
      return Status::IoError;
    }
    for (uint32_t k = 0; k < n; ++k) {
      const uint8_t* r = buf + size_t{k} * kWindowRecordBytes;
      const uint32_t seq = get32(r);
      const bool live =
          valid(r) && (!state_.hasReleased || seq > state_.released);
      if (live && (!found || seq > newestSeq_)) {
        found = true;
        newestSeq_ = seq;
        newestAt = i + k;
        newestLow_ = get32(r + 4);
      }
    }
  }
  if (!found) {
    return Status::Ok;
  }
  hasSeq_ = true;
  head_ = (newestAt + 1) % cap_;
  // Walk back from the newest while each record is live and older.
  uint8_t r[kWindowRecordBytes];
  uint32_t prevSeq = newestSeq_;
  count_ = 1;
  for (uint32_t back = 1; back < cap_; ++back) {
    const uint32_t at = (newestAt + cap_ - back) % cap_;
    if (store_.read(recordAddr(at), r, sizeof r) != Status::Ok) {
      return Status::IoError;
    }
    const uint32_t seq = get32(r);
    if (!valid(r) || seq >= prevSeq ||
        (state_.hasReleased && seq <= state_.released)) {
      break;
    }
    prevSeq = seq;
    ++count_;
  }
  return Status::Ok;
}

Status SampleWindow::add(const Sample& s) {
  if (s.raw < kRawMin || s.raw > kRawMax || s.flags > 0xFF || s.tUs < 0) {
    return Status::Invalid;
  }
  lock_.lock();
  Status st = Status::Ok;
  if (phase_ != Phase::Open) {
    st = Status::Refused;
  } else if (hasSeq_ && s.seq <= newestSeq_) {
    st = Status::Invalid;
  } else {
    const uint32_t high =
        static_cast<uint32_t>(static_cast<uint64_t>(s.tUs) >> 32);
    if (high != state_.timeHigh) {
      State next = state_;
      next.gen = nextGen(state_.gen);
      next.timeHigh = high;
      st = writeState(next);
      if (st == Status::Ok) {
        state_ = next;
      }
    }
    if (st == Status::Ok) {
      uint8_t b[kWindowRecordBytes];
      encode(s, b);
      st = store_.write(recordAddr(head_), b, sizeof b);
    }
    if (st == Status::Ok) {
      head_ = (head_ + 1) % cap_;
      count_ = count_ < cap_ ? count_ + 1 : cap_;
      hasSeq_ = true;
      newestSeq_ = s.seq;
      newestLow_ = static_cast<uint32_t>(static_cast<uint64_t>(s.tUs));
    }
  }
  lock_.unlock();
  return st;
}

Status SampleWindow::freeze() {
  lock_.lock();
  Status st = Status::Ok;
  if (phase_ == Phase::Open && count_ > 0) {
    State next = state_;
    next.gen = nextGen(state_.gen);
    next.frozen = true;
    st = writeState(next);
    if (st == Status::Ok) {
      state_ = next;
      phase_ = Phase::Frozen;
    }
  }
  lock_.unlock();
  return st;
}

bool SampleWindow::decode(const uint8_t* b, Sample& out) const {
  if (!valid(b)) {
    return false;
  }
  out.seq = get32(b);
  const uint32_t low = get32(b + 4);
  // A record older than the newest whose low half is larger was written
  // before the high half last changed.
  const uint32_t high = low > newestLow_ && state_.timeHigh > 0
                            ? state_.timeHigh - 1
                            : state_.timeHigh;
  out.tUs = static_cast<int64_t>((static_cast<uint64_t>(high) << 32) | low);
  out.steps = static_cast<int32_t>(get32(b + 8));
  out.angleMdeg = static_cast<int32_t>(get32(b + 12));
  uint32_t raw = static_cast<uint32_t>(b[16]) |
                 (static_cast<uint32_t>(b[17]) << 8) |
                 (static_cast<uint32_t>(b[18]) << 16);
  if ((raw & 0x800000u) != 0) {
    raw |= 0xFF000000u;  // sign of the 24-bit reading
  }
  out.raw = static_cast<int32_t>(raw);
  out.flags = b[19];
  return true;
}

Status SampleWindow::read(uint32_t index, Sample& out) const {
  if (phase_ == Phase::Closed || index >= count_) {
    return Status::Invalid;
  }
  const uint32_t at = (head_ + cap_ - count_ + index) % cap_;
  uint8_t b[kWindowRecordBytes];
  const Status s = store_.read(recordAddr(at), b, sizeof b);
  if (s != Status::Ok) {
    return s;
  }
  return decode(b, out) ? Status::Ok : Status::IoError;
}

Status SampleWindow::release() {
  lock_.lock();
  Status st = Status::Ok;
  if (phase_ == Phase::Frozen || (phase_ == Phase::Open && count_ > 0)) {
    State next = state_;
    next.gen = nextGen(state_.gen);
    next.frozen = false;
    next.hasReleased = hasSeq_;
    next.released = newestSeq_;
    st = writeState(next);
    if (st == Status::Ok) {
      state_ = next;
      phase_ = Phase::Open;
      count_ = 0;
    }
  }
  lock_.unlock();
  return st;
}

}  // namespace safecracker
