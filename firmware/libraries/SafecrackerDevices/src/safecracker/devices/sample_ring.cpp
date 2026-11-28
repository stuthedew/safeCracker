// The sample ring. Layout and decisions: docs/firmware/sample-log.md.
#include "safecracker/devices/sample_ring.h"

#include <string.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

// Layout header (slot 0).
constexpr uint32_t kMagic = 0x47524353;  // "SCRG", little-endian
constexpr uint16_t kVersion = 2;         // 2: ring id in bytes 16-19
constexpr size_t kRingIdAt = 16;
constexpr uint32_t kMarkAddr = kSlotBytes;  // two copies of kMarkBytes
constexpr uint32_t kMarkBytes = 16;
constexpr uint32_t kCrcAt = kSlotBytes - 4;  // CRC of bytes 0-27

// Field offsets inside a slot. Every slot starts with its record number
// (bytes 0-3) and kind (byte 4).
constexpr size_t kKindAt = 4;
constexpr size_t kSeqAt = 5;
constexpr size_t kSampleTimeAt = 9;
constexpr size_t kStepsAt = 15;
constexpr size_t kAngleAt = 19;
constexpr size_t kRawAt = 23;
constexpr size_t kFlagsAt = 26;
constexpr size_t kSourceAt = 5;
constexpr size_t kLenAt = 6;
constexpr size_t kLineTimeAt = 8;
constexpr size_t kLineTextAt = 14;
constexpr size_t kMoreTextAt = 5;

constexpr int64_t kTimeLimit = int64_t{1} << 48;  // 48-bit time field
constexpr int32_t kRawMin = -(1 << 23);           // 24-bit two's complement
constexpr int32_t kRawMax = (1 << 23) - 1;

void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    p[i] = static_cast<uint8_t>(v >> (8 * i));
  }
}
void put24(uint8_t* p, int32_t v) {
  const uint32_t u = static_cast<uint32_t>(v);
  for (int i = 0; i < 3; ++i) {
    p[i] = static_cast<uint8_t>(u >> (8 * i));
  }
}
void put48(uint8_t* p, int64_t v) {
  const uint64_t u = static_cast<uint64_t>(v);
  for (int i = 0; i < 6; ++i) {
    p[i] = static_cast<uint8_t>(u >> (8 * i));
  }
}
uint16_t get16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
uint32_t get32(const uint8_t* p) {
  uint32_t v = 0;
  for (int i = 3; i >= 0; --i) {
    v = (v << 8) | p[i];
  }
  return v;
}
int64_t get48(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 5; i >= 0; --i) {
    v = (v << 8) | p[i];
  }
  return static_cast<int64_t>(v);
}
int32_t get24signed(const uint8_t* p) {
  const uint32_t u = static_cast<uint32_t>(p[0]) | (p[1] << 8) | (p[2] << 16);
  return (u & 0x800000u) != 0 ? static_cast<int32_t>(u | 0xFF000000u)
                              : static_cast<int32_t>(u);
}

// Table for the byte-at-a-time CRC, built at compile time from the
// reflected polynomial 0xEDB88320.
struct CrcTable {
  uint32_t v[256];
};
constexpr CrcTable makeCrcTable() {
  CrcTable t{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) {
      c = (c & 1u) != 0 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    t.v[i] = c;
  }
  return t;
}
constexpr CrcTable kCrcTable = makeCrcTable();

void seal(uint8_t* slot) { put32(slot + kCrcAt, ringCrc32(slot, kCrcAt)); }
bool sealed(const uint8_t* slot) {
  return get32(slot + kCrcAt) == ringCrc32(slot, kCrcAt);
}

uint32_t lineSlots(size_t len) {
  return len <= kLineFirstBytes
             ? 1
             : 1 + static_cast<uint32_t>(
                       (len - kLineFirstBytes + kLineMoreBytes - 1) /
                       kLineMoreBytes);
}

}  // namespace

uint32_t ringCrc32(const uint8_t* data, size_t len) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    c = kCrcTable.v[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  }
  return c ^ 0xFFFFFFFFu;
}

Status MemoryStore::read(uint32_t addr, uint8_t* out, size_t len) {
  if (buf_ == nullptr || addr > size_ || len > size_ - addr) {
    return Status::Invalid;
  }
  memcpy(out, buf_ + addr, len);
  return Status::Ok;
}

Status MemoryStore::write(uint32_t addr, const uint8_t* data, size_t len) {
  if (buf_ == nullptr || addr > size_ || len > size_ - addr) {
    return Status::Invalid;
  }
  memcpy(buf_ + addr, data, len);
  return Status::Ok;
}

SampleRing::SampleRing(RingStore& store, Lockable& writeLock, const char* name,
                       bool survivesPowerLoss, uint32_t (*newId)())
    : store_(store),
      lock_(writeLock),
      name_(name),
      survives_(survivesPowerLoss),
      newId_(newId) {}

// ---- slots -----------------------------------------------------------------

uint32_t SampleRing::slotAddr(uint32_t number) const {
  SAFECRACKER_ASSERT(slots_ > 0 && number > 0);
  return kRingBase + ((number - 1) % slots_) * kSlotBytes;
}

// Writes, then reads back and compares: the check the Sampler's SampleLog
// fault names ("FRAM write failed its check").
Status SampleRing::writeChecked(uint32_t addr, const uint8_t* data,
                                size_t len) {
  SAFECRACKER_ASSERT(len <= sizeof(scan_));
  Status s = store_.write(addr, data, len);
  if (s != Status::Ok) {
    return s;
  }
  uint8_t back[sizeof(scan_)];
  s = store_.read(addr, back, len);
  if (s != Status::Ok) {
    return s;
  }
  return memcmp(back, data, len) == 0 ? Status::Ok : Status::IoError;
}

Status SampleRing::writeSlot(uint32_t number, const Slot& s) {
  return writeChecked(slotAddr(number), s.b, kSlotBytes);
}

// True when the slot holds record `number` and its CRC matches.
bool SampleRing::readSlot(uint32_t number, Slot& s) const {
  if (store_.read(slotAddr(number), s.b, kSlotBytes) != Status::Ok) {
    return false;
  }
  return sealed(s.b) && get32(s.b) == number;
}

// Status::Full when `slots` more would overwrite an unsaved record.
Status SampleRing::reserve(uint32_t slots) const {
  const uint32_t unsaved = head_.load() - 1 - saved_.load();
  SAFECRACKER_ASSERT(unsaved <= slots_);
  return slots > slots_ - unsaved ? Status::Full : Status::Ok;
}

uint32_t SampleRing::unsavedCount() const {
  if (!open_) {
    return 0;
  }
  return head_.load() - 1 - saved_.load();
}

uint32_t SampleRing::nextSeq() const { return nextSeq_.load(); }

// ---- writing ---------------------------------------------------------------

Status SampleRing::append(const Sample& s) {
  if (!open_) {
    return Status::NotReady;
  }
  if (s.seq < nextSeq_.load() || s.tUs < 0 || s.tUs >= kTimeLimit ||
      s.raw < kRawMin || s.raw > kRawMax) {
    return Status::Invalid;
  }
  lock_.lock();
  Status st = reserve(1);
  const uint32_t n = head_.load();
  if (st == Status::Ok) {
    Slot slot{};
    put32(slot.b, n);
    slot.b[kKindAt] = static_cast<uint8_t>(RecordKind::Sample);
    put32(slot.b + kSeqAt, s.seq);
    put48(slot.b + kSampleTimeAt, s.tUs);
    put32(slot.b + kStepsAt, static_cast<uint32_t>(s.steps));
    put32(slot.b + kAngleAt, static_cast<uint32_t>(s.angleMdeg));
    put24(slot.b + kRawAt, s.raw);
    put16(slot.b + kFlagsAt, s.flags);
    seal(slot.b);
    st = writeSlot(n, slot);
  }
  if (st == Status::Ok) {
    head_.store(n + 1);
    if (n + 1 - oldest_.load() > slots_) {
      oldest_.store(n + 1 - slots_);
    }
    nextSeq_.store(s.seq + 1);
  }
  lock_.unlock();
  return st;
}

Status SampleRing::appendLine(uint8_t source, int64_t tUs, const char* text,
                              size_t len) {
  if (!open_) {
    return Status::NotReady;
  }
  if (text == nullptr || len == 0 || len > kMaxLineBytes || tUs < 0 ||
      tUs >= kTimeLimit) {
    return Status::Invalid;
  }
  const uint32_t count = lineSlots(len);
  SAFECRACKER_ASSERT(count <= kMaxLineSlots);
  lock_.lock();
  Status st = reserve(count);
  const uint32_t n = head_.load();
  size_t done = 0;
  for (uint32_t i = 0; i < count && st == Status::Ok; ++i) {
    Slot slot{};
    put32(slot.b, n + i);
    size_t room = kLineMoreBytes;
    uint8_t* dst = slot.b + kMoreTextAt;
    slot.b[kKindAt] = static_cast<uint8_t>(RecordKind::LineMore);
    if (i == 0) {
      slot.b[kKindAt] = static_cast<uint8_t>(RecordKind::LineStart);
      slot.b[kSourceAt] = source;
      put16(slot.b + kLenAt, static_cast<uint16_t>(len));
      put48(slot.b + kLineTimeAt, tUs);
      room = kLineFirstBytes;
      dst = slot.b + kLineTextAt;
    }
    const size_t take = len - done < room ? len - done : room;
    memcpy(dst, text + done, take);
    done += take;
    seal(slot.b);
    st = writeSlot(n + i, slot);
  }
  if (st == Status::Ok) {
    SAFECRACKER_ASSERT(done == len);
    head_.store(n + count);
    if (n + count - oldest_.load() > slots_) {
      oldest_.store(n + count - slots_);
    }
  }
  lock_.unlock();
  return st;
}

// ---- the saved mark --------------------------------------------------------

// Two copies, written in turn, each with a generation count and a CRC. A
// write cut short spoils only the copy being written; the other still holds
// the previous mark (littlefs metadata pairs: "redundancy and error
// detection").
Status SampleRing::storeMark(uint32_t through) {
  uint8_t m[kMarkBytes] = {};
  const uint32_t gen = markGen_ + 1;
  put32(m, gen);
  put32(m + 4, through);
  put32(m + 12, ringCrc32(m, 12));
  const uint8_t copy = markCopy_ == 0 ? 1 : 0;
  const Status s = writeChecked(kMarkAddr + copy * kMarkBytes, m, kMarkBytes);
  if (s == Status::Ok) {
    markGen_ = gen;
    markCopy_ = copy;
  }
  return s;
}

void SampleRing::loadMark(RecoveryReport& report) {
  bool found = false;
  for (uint8_t copy = 0; copy < 2; ++copy) {
    uint8_t m[kMarkBytes];
    if (store_.read(kMarkAddr + copy * kMarkBytes, m, kMarkBytes) !=
            Status::Ok ||
        get32(m + 12) != ringCrc32(m, 12)) {
      continue;
    }
    const uint32_t gen = get32(m);
    // Serial number arithmetic: the newer of two counts that may wrap.
    if (!found || static_cast<int32_t>(gen - markGen_) > 0) {
      markGen_ = gen;
      markCopy_ = copy;
      saved_.store(get32(m + 4));
      found = true;
    }
  }
  report.markLost = !found;
}

Status SampleRing::markSavedThrough(uint32_t lastSlot) {
  if (!open_) {
    return Status::NotReady;
  }
  const uint32_t head = head_.load();
  if (lastSlot >= head) {
    return Status::Invalid;
  }
  if (lastSlot <= saved_.load()) {
    return Status::Ok;
  }
  // The stored mark is written first. Lost power before the RAM copy moves
  // costs nothing; the other order could free a slot whose mark never
  // reached the store.
  // The write lock keeps the mark's WREN and WRITE from interleaving with
  // an append's on the chip. Whether the write enable latch survives
  // another task's WRITE in between is a property of each FRAM part; with
  // the lock no part has to be checked for it.
  lock_.lock();
  markStatus_ = storeMark(lastSlot);
  saved_.store(lastSlot);
  lock_.unlock();
  return markStatus_;
}

Status SampleRing::markSaved(uint32_t lastSavedSeq) {
  Sample s{};
  uint32_t at = 0;
  if (!open_) {
    return Status::NotReady;
  }
  if (!findSample(lastSavedSeq, s, at)) {
    return Status::Ok;  // no sample at or below it is held: nothing to mark
  }
  return markSavedThrough(at);
}

// ---- reading ---------------------------------------------------------------

namespace {

void decodeSample(const uint8_t* b, Sample& out) {
  out.seq = get32(b + kSeqAt);
  out.tUs = get48(b + kSampleTimeAt);
  out.steps = static_cast<int32_t>(get32(b + kStepsAt));
  out.angleMdeg = static_cast<int32_t>(get32(b + kAngleAt));
  out.raw = get24signed(b + kRawAt);
  out.flags = get16(b + kFlagsAt);
}

bool isKind(const uint8_t* b, RecordKind k) {
  return b[kKindAt] == static_cast<uint8_t>(k);
}

}  // namespace

// The first sample in record numbers from..to.
bool SampleRing::sampleFrom(uint32_t from, uint32_t to, Sample& out,
                            uint32_t& at) const {
  for (uint32_t n = from; n <= to && n - from < slots_; ++n) {
    Slot s;
    if (readSlot(n, s) && isKind(s.b, RecordKind::Sample)) {
      decodeSample(s.b, out);
      at = n;
      return true;
    }
  }
  return false;
}

// The newest sample whose sequence number is at most `seq`, by binary
// search: sequence numbers rise with record numbers.
bool SampleRing::findSample(uint32_t seq, Sample& out, uint32_t& at) const {
  const uint32_t oldest = oldest_.load();
  const uint32_t head = head_.load();
  uint32_t lo = oldest;
  uint32_t hi = head;  // first record from which no sample is <= seq
  for (int i = 0; i < 64 && lo < hi; ++i) {
    const uint32_t mid = lo + (hi - lo) / 2;
    Sample s{};
    uint32_t n = 0;
    if (sampleFrom(mid, head - 1, s, n) && s.seq <= seq) {
      lo = n + 1;
    } else {
      hi = mid;
    }
  }
  for (uint32_t n = lo; n > oldest && lo - n < slots_; --n) {
    Slot s;
    if (readSlot(n - 1, s) && isKind(s.b, RecordKind::Sample)) {
      decodeSample(s.b, out);
      at = n - 1;
      return true;
    }
  }
  return false;
}

Status SampleRing::read(uint32_t seq, Sample& out) const {
  if (!open_ || seq >= nextSeq_.load()) {
    return Status::Invalid;
  }
  Sample s{};
  uint32_t at = 0;
  if (!findSample(seq, s, at) || s.seq != seq) {
    return Status::Invalid;
  }
  out = s;
  return Status::Ok;
}

Status SampleRing::readLine(uint32_t number, const Slot& first,
                            Record& out) const {
  const uint16_t len = get16(first.b + kLenAt);
  if (len == 0 || len > kMaxLineBytes) {
    return Status::IoError;
  }
  const uint32_t count = lineSlots(len);
  if (number + count > head_.load()) {
    return Status::Invalid;
  }
  out.kind = RecordKind::LineStart;
  out.slots = count;
  out.line.source = first.b[kSourceAt];
  out.line.tUs = get48(first.b + kLineTimeAt);
  out.line.len = len;
  size_t done = len < kLineFirstBytes ? len : kLineFirstBytes;
  memcpy(out.line.text, first.b + kLineTextAt, done);
  for (uint32_t k = 1; k < count; ++k) {
    Slot s;
    if (!readSlot(number + k, s) || !isKind(s.b, RecordKind::LineMore)) {
      return Status::IoError;
    }
    const size_t take =
        len - done < kLineMoreBytes ? len - done : kLineMoreBytes;
    memcpy(out.line.text + done, s.b + kMoreTextAt, take);
    done += take;
  }
  SAFECRACKER_ASSERT(done == len);
  out.line.text[len] = '\0';
  return Status::Ok;
}

Status SampleRing::readRecord(uint32_t number, Record& out) const {
  out.number = number;
  out.slots = 1;
  if (!open_) {
    return Status::NotReady;
  }
  if (number < oldest_.load() || number >= head_.load()) {
    return Status::Invalid;
  }
  Slot s;
  if (!readSlot(number, s)) {
    return Status::IoError;
  }
  if (isKind(s.b, RecordKind::Sample)) {
    out.kind = RecordKind::Sample;
    decodeSample(s.b, out.sample);
    return Status::Ok;
  }
  if (isKind(s.b, RecordKind::LineStart)) {
    return readLine(number, s, out);
  }
  return Status::Invalid;  // the middle of a line
}

Status SampleRing::readRecords(uint32_t first, Record* out, size_t max,
                               size_t& count) {
  SAFECRACKER_ASSERT(out != nullptr && max > 0);
  count = 0;
  if (!open_ || first < oldest_.load() || first >= head_.load()) {
    return readRecord(first, out[0]);
  }
  const uint32_t head = head_.load();
  const uint32_t perRead = sizeof(scan_) / kSlotBytes;
  uint32_t n = first;
  while (count < max && n < head) {
    // One transfer, up to the head or the end of the ring, where the slot
    // order wraps.
    const uint32_t index = (n - 1) % slots_;
    uint32_t span = head - n < perRead ? head - n : perRead;
    span = slots_ - index < span ? slots_ - index : span;
    if (store_.read(slotAddr(n), scan_, size_t{span} * kSlotBytes) !=
        Status::Ok) {
      break;
    }
    uint32_t k = 0;
    while (k < span && count < max) {
      const uint8_t* b = scan_ + size_t{k} * kSlotBytes;
      if (!sealed(b) || get32(b) != n + k) {
        break;
      }
      Record& r = out[count];
      if (isKind(b, RecordKind::Sample)) {
        r.number = n + k;
        r.slots = 1;
        r.kind = RecordKind::Sample;
        decodeSample(b, r.sample);
        ++k;
      } else if (isKind(b, RecordKind::LineStart)) {
        // Lines are about 2% of slots: read them slot by slot.
        if (readRecord(n + k, r) != Status::Ok) {
          break;
        }
        k += r.slots;
      } else {
        break;
      }
      ++count;
    }
    if (k < span && count < max) {
      break;  // a slot readRecord() would not return Ok for
    }
    n += k;
  }
  if (count == 0) {
    return readRecord(first, out[0]);
  }
  return Status::Ok;
}

// ---- start-up recovery -----------------------------------------------------

Status SampleRing::open(RecoveryReport& report) {
  open_ = false;
  report = RecoveryReport{};
  head_.store(1);
  oldest_.store(1);
  saved_.store(0);
  nextSeq_.store(0);
  markGen_ = 0;
  markCopy_ = 0;
  markStatus_ = Status::Ok;
  const uint32_t size = store_.sizeBytes();
  if (size < kRingBase + kMinSlots * kSlotBytes) {
    return Status::Invalid;
  }
  slots_ = (size - kRingBase) / kSlotBytes;
  Status st = checkLayout(report);
  if (st != Status::Ok) {
    return st;
  }
  loadMark(report);
  uint32_t top = 0;
  bool found = false;
  st = scanNewest(top, found);
  if (st != Status::Ok) {
    return st;
  }
  uint32_t end = 0;
  if (found) {
    end = completeEnd(top);
    if (end < top) {
      // An incomplete record, or the slots of one cleared before: clear
      // them so that they are never read and never mistaken for records.
      report.tornRecord = true;
      report.clearedSlots = top - end;
      st = clearSlots(end + 1, top);
      if (st != Status::Ok) {
        return st;
      }
    }
  }
  return finishOpen(end, report);
}

Status SampleRing::finishOpen(uint32_t end, RecoveryReport& report) {
  uint32_t head = end + 1;
  const uint32_t saved = saved_.load();
  if (!report.markLost && saved > end) {
    report.markAhead = true;  // numbers stay above the mark
    head = saved + 1;
  }
  const uint32_t oldest = walkOldest(end);
  head_.store(head);
  oldest_.store(oldest <= end ? oldest : head);
  if (report.markLost || saved + 1 < oldest_.load()) {
    // Without a usable mark every record held counts as unsaved: copying a
    // record twice is harmless, losing one is not.
    saved_.store(oldest_.load() - 1);
    const Status st = storeMark(saved_.load());
    if (st != Status::Ok) {
      return st;
    }
  }
  findNewestSample(end);
  report.records = head_.load() - oldest_.load();
  report.unsaved = head_.load() - 1 - saved_.load();
  SAFECRACKER_ASSERT(report.unsaved <= slots_);
  open_ = true;
  return Status::Ok;
}

Status SampleRing::checkLayout(RecoveryReport& report) {
  uint8_t h[kSlotBytes];
  const Status st = store_.read(0, h, kSlotBytes);
  if (st != Status::Ok) {
    return st;
  }
  if (sealed(h) && get32(h) == kMagic && get16(h + 4) == kVersion &&
      get16(h + 6) == kSlotBytes && get32(h + 8) == slots_ &&
      get32(h + 12) == store_.sizeBytes()) {
    ringId_ = get32(h + kRingIdAt);
    return Status::Ok;
  }
  if (sealed(h) && get32(h) == kMagic) {
    // Written by another firmware version or for another chip size. A
    // database does the same with a file of another format: SQLite refuses
    // it rather than rewriting it (docs/firmware/sample-log.md).
    report.otherLayout = true;
    return Status::Refused;
  }
  report.formatted = true;
  return format();
}

Status SampleRing::erase() {
  open_ = false;
  const uint32_t size = store_.sizeBytes();
  if (size < kRingBase + kMinSlots * kSlotBytes) {
    return Status::Invalid;
  }
  slots_ = (size - kRingBase) / kSlotBytes;
  return format();
}

// Empties the ring. The header is written last, so a format cut short is
// done again at the next start.
Status SampleRing::format() {
  uint8_t old[kSlotBytes];
  if (store_.read(0, old, kSlotBytes) != Status::Ok) {
    return Status::IoError;
  }
  // Any header of this ring, of any version: count on from its id (0 in
  // version 1, which had none). Otherwise a new id.
  if (sealed(old) && get32(old) == kMagic) {
    ringId_ = get32(old + kRingIdAt) + 1;
  } else {
    ringId_ = newId_ != nullptr ? newId_() : ringCrc32(old, kSlotBytes);
  }
  memset(scan_, 0, sizeof(scan_));
  const uint32_t end = kRingBase + slots_ * kSlotBytes;
  for (uint32_t a = kRingBase; a < end; a += sizeof(scan_)) {
    const uint32_t len = end - a < sizeof(scan_)
                             ? end - a
                             : static_cast<uint32_t>(sizeof(scan_));
    const Status st = writeChecked(a, scan_, len);
    if (st != Status::Ok) {
      return st;
    }
  }
  Status st = writeChecked(kMarkAddr, scan_, size_t{2} * kMarkBytes);
  if (st != Status::Ok) {
    return st;
  }
  markGen_ = 0;
  markCopy_ = 1;  // the first mark goes to copy 0
  st = storeMark(0);
  if (st != Status::Ok) {
    return st;
  }
  saved_.store(0);
  uint8_t h[kSlotBytes] = {};
  put32(h, kMagic);
  put16(h + 4, kVersion);
  put16(h + 6, static_cast<uint16_t>(kSlotBytes));
  put32(h + 8, slots_);
  put32(h + 12, store_.sizeBytes());
  put32(h + kRingIdAt, ringId_);
  seal(h);
  return writeChecked(0, h, kSlotBytes);
}

Status SampleRing::clearSlots(uint32_t from, uint32_t to) {
  const Slot zero{};
  for (uint32_t n = from; n <= to && n - from < slots_; ++n) {
    const Status st = writeSlot(n, zero);
    if (st != Status::Ok) {
      return st;
    }
  }
  return Status::Ok;
}

// Pass over every slot: the highest record number whose slot is intact.
Status SampleRing::scanNewest(uint32_t& newest, bool& found) {
  const uint32_t perRead = sizeof(scan_) / kSlotBytes;
  for (uint32_t i = 0; i < slots_; i += perRead) {
    const uint32_t count = slots_ - i < perRead ? slots_ - i : perRead;
    const Status st = store_.read(kRingBase + i * kSlotBytes, scan_,
                                  size_t{count} * kSlotBytes);
    if (st != Status::Ok) {
      return st;
    }
    for (uint32_t k = 0; k < count; ++k) {
      const uint8_t* b = scan_ + size_t{k} * kSlotBytes;
      const uint32_t n = get32(b);
      if (n != 0 && (n - 1) % slots_ == i + k && sealed(b) &&
          (!found || n > newest)) {
        newest = n;
        found = true;
      }
    }
  }
  return Status::Ok;
}

bool SampleRing::lineComplete(uint32_t start, const Slot& first) const {
  const uint16_t len = get16(first.b + kLenAt);
  if (len == 0 || len > kMaxLineBytes) {
    return false;
  }
  const uint32_t count = lineSlots(len);
  for (uint32_t k = 1; k < count; ++k) {
    Slot s;
    if (!readSlot(start + k, s) || !isKind(s.b, RecordKind::LineMore)) {
      return false;
    }
  }
  return true;
}

// The last slot of the newest complete record at or below `top`, or the
// slot below the oldest one the ring could hold if there is none. Records
// are written in order, so anything above it is one incomplete record.
uint32_t SampleRing::completeEnd(uint32_t top) const {
  const uint32_t lowest = top > slots_ ? top - slots_ + 1 : 1;
  uint32_t n = top;
  for (uint32_t i = 0; i < slots_ && n >= lowest; ++i, --n) {
    Slot s;
    if (!readSlot(n, s)) {
      continue;
    }
    if (isKind(s.b, RecordKind::Sample)) {
      return n;
    }
    if (isKind(s.b, RecordKind::LineStart) && lineComplete(n, s)) {
      const uint32_t end = n + lineSlots(get16(s.b + kLenAt)) - 1;
      SAFECRACKER_ASSERT(end <= top);  // `top` is the highest intact slot
      return end;
    }
  }
  return lowest - 1;
}

// The oldest record number held: the run of intact slots below `end`.
uint32_t SampleRing::walkOldest(uint32_t end) const {
  Slot s;
  if (end == 0 || !readSlot(end, s)) {
    return end + 1;
  }
  const uint32_t lowest = end > slots_ ? end - slots_ + 1 : 1;
  uint32_t oldest = end;
  for (uint32_t i = 0; i < slots_ && oldest > lowest; ++i) {
    if (!readSlot(oldest - 1, s)) {
      break;
    }
    --oldest;
  }
  return oldest;
}

void SampleRing::findNewestSample(uint32_t end) {
  nextSeq_.store(0);
  const uint32_t oldest = oldest_.load();
  for (uint32_t n = end; n >= oldest && n > 0 && end - n < slots_; --n) {
    Slot s;
    if (readSlot(n, s) && isKind(s.b, RecordKind::Sample)) {
      nextSeq_.store(get32(s.b + kSeqAt) + 1);
      return;
    }
  }
}

}  // namespace safecracker
