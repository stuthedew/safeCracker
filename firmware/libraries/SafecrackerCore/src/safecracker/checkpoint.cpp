#include "safecracker/checkpoint.h"

#include <string.h>

#include "safecracker/assert.h"
#include "safecracker/crc32.h"

namespace safecracker {

namespace {

// Header: magic (4), version (2), zero (2), length (4), generation (4).
constexpr size_t kHeaderBytes = 16;
constexpr size_t kVersionAt = 4;
constexpr size_t kLengthAt = 8;
constexpr size_t kGenerationAt = 12;
constexpr size_t kCrcBytes = 4;

// Little-endian writer over a buffer of known size. Every field the record
// holds has a fixed size, so running past the end is a firmware error.
class Writer {
 public:
  Writer(uint8_t* buf, size_t size) : b_(buf), size_(size) {}
  void u8(uint8_t v) {
    SAFECRACKER_ASSERT(at_ < size_);
    b_[at_++] = v;
  }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v));
    u8(static_cast<uint8_t>(v >> 8));
  }
  void u32(uint32_t v) {
    u16(static_cast<uint16_t>(v));
    u16(static_cast<uint16_t>(v >> 16));
  }
  void u64(uint64_t v) {
    u32(static_cast<uint32_t>(v));
    u32(static_cast<uint32_t>(v >> 32));
  }
  void bytes(const uint8_t* p, size_t n) {
    SAFECRACKER_ASSERT(n <= size_ - at_);
    memcpy(b_ + at_, p, n);
    at_ += n;
  }
  size_t at() const { return at_; }

 private:
  uint8_t* b_;
  size_t size_;
  size_t at_ = 0;
};

// The reader checks its bounds instead of asserting: it reads stored data,
// which is outside input (design, "Assertions").
class Reader {
 public:
  Reader(const uint8_t* buf, size_t size) : b_(buf), size_(size) {}
  uint8_t u8() { return ok(1) ? b_[at_++] : 0; }
  uint16_t u16() {
    const uint16_t lo = u8();
    return static_cast<uint16_t>(lo | (u8() << 8));
  }
  uint32_t u32() {
    const uint32_t lo = u16();
    return lo | (static_cast<uint32_t>(u16()) << 16);
  }
  uint64_t u64() {
    const uint64_t lo = u32();
    return lo | (static_cast<uint64_t>(u32()) << 32);
  }
  bool flag(bool& out) {
    const uint8_t v = u8();
    out = v == 1;
    return v <= 1;
  }
  void bytes(uint8_t* p, size_t n) {
    if (ok(n)) {
      memcpy(p, b_ + at_, n);
      at_ += n;
    }
  }
  bool good() const { return good_; }

 private:
  bool ok(size_t n) {
    good_ = good_ && n <= size_ - at_;
    return good_;
  }
  const uint8_t* b_;
  size_t size_;
  size_t at_ = 0;
  bool good_ = true;
};

uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

// Generation counts are compared with serial number arithmetic, so that the
// wrap at 2^32 does no harm (RFC 1982, the same rule as the sample ring's
// saved mark).
bool newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

void writeSettings(Writer& w, const Checkpoint& cp) {
  SAFECRACKER_ASSERT(cp.settingCount <= kSavedSettingsMax);
  w.u16(cp.settingCount);
  for (size_t i = 0; i < kSavedSettingsMax; ++i) {
    const SavedSetting& s = cp.settings[i];
    if (i < cp.settingCount) {
      w.bytes(reinterpret_cast<const uint8_t*>(s.name), kSettingNameBytes);
      w.u32(static_cast<uint32_t>(s.value));
      w.u8(s.set ? 1 : 0);
    } else {
      const uint8_t zero[21] = {};
      w.bytes(zero, sizeof zero);
    }
  }
}

bool readSettings(Reader& r, Checkpoint& cp) {
  cp.settingCount = r.u16();
  bool ok = cp.settingCount <= kSavedSettingsMax;
  for (size_t i = 0; i < kSavedSettingsMax; ++i) {
    SavedSetting& s = cp.settings[i];
    r.bytes(reinterpret_cast<uint8_t*>(s.name), kSettingNameBytes);
    s.value = static_cast<int32_t>(r.u32());
    ok = r.flag(s.set) && ok;
    // A name ends inside its field.
    ok = ok && memchr(s.name, 0, kSettingNameBytes) != nullptr;
  }
  return ok;
}

void writeBody(Writer& w, const Checkpoint& cp) {
  w.u8(static_cast<uint8_t>(cp.status));
  w.u32(cp.runId);
  w.u32(cp.ringId);
  w.u32(cp.lastRecord);
  w.u8(cp.hasSample ? 1 : 0);
  w.u32(cp.lastSeq);
  w.u8(cp.ringLost ? 1 : 0);
  w.u8(cp.zeroSet ? 1 : 0);
  w.u32(static_cast<uint32_t>(cp.zeroMdeg));
  w.u32(static_cast<uint32_t>(cp.angleMdeg));
  w.u16(cp.encCounts);
  w.u16(cp.encCpr);
  w.u64(static_cast<uint64_t>(cp.savedUs));
  writeSettings(w, cp);
  SAFECRACKER_ASSERT(cp.procedure.len <= kProcedureBlockMax);
  w.u16(cp.procedure.version);
  w.u16(cp.procedure.len);
  w.bytes(cp.procedure.bytes, kProcedureBlockMax);
}

bool readBody(Reader& r, Checkpoint& cp) {
  const uint8_t status = r.u8();
  bool ok = status == static_cast<uint8_t>(RunStatus::InProgress) ||
            status == static_cast<uint8_t>(RunStatus::Ended);
  // Cast only a value the enum holds; the record is refused otherwise.
  cp.status = ok ? static_cast<RunStatus>(status) : RunStatus::Ended;
  cp.runId = r.u32();
  cp.ringId = r.u32();
  cp.lastRecord = r.u32();
  ok = r.flag(cp.hasSample) && ok;
  cp.lastSeq = r.u32();
  ok = r.flag(cp.ringLost) && ok;
  ok = r.flag(cp.zeroSet) && ok;
  cp.zeroMdeg = static_cast<int32_t>(r.u32());
  cp.angleMdeg = static_cast<int32_t>(r.u32());
  cp.encCounts = r.u16();
  cp.encCpr = r.u16();
  ok = ok && (cp.encCpr == 0 || cp.encCounts < cp.encCpr);
  cp.savedUs = static_cast<int64_t>(r.u64());
  ok = readSettings(r, cp) && ok;
  cp.procedure.version = r.u16();
  cp.procedure.len = r.u16();
  ok = ok && cp.procedure.len <= kProcedureBlockMax;
  r.bytes(cp.procedure.bytes, kProcedureBlockMax);
  return ok && r.good();
}

}  // namespace

const char* checkpointFoundName(CheckpointFound f) {
  SAFECRACKER_ASSERT(f <= CheckpointFound::OtherVersion);
  switch (f) {
    case CheckpointFound::Valid:
      return "valid";
    case CheckpointFound::None:
      return "none";
    case CheckpointFound::Damaged:
      return "damaged";
    case CheckpointFound::OtherVersion:
      return "other_version";
  }
  return "none";
}

void captureRunSettings(const Settings& from, Checkpoint& cp) {
  size_t n = 0;
  for (size_t i = 0; i < kKeyCount; ++i) {
    const Key k = static_cast<Key>(i);
    const SettingDef& d = Settings::def(k);
    if (d.layer != Layer::Run) {
      continue;
    }
    SAFECRACKER_ASSERT(n < kSavedSettingsMax);
    SavedSetting& s = cp.settings[n++];
    memset(s.name, 0, sizeof s.name);
    SAFECRACKER_ASSERT(strlen(d.name) < kSettingNameBytes);
    memcpy(s.name, d.name, strlen(d.name));
    s.set = from.isSet(k);
    s.value = s.set ? from.get(k) : 0;
  }
  cp.settingCount = static_cast<uint16_t>(n);
}

Status restoreRunSettings(const Checkpoint& cp, Settings& to, size_t& bad) {
  // Check every entry first, so that a refusal changes nothing.
  for (size_t i = 0; i < cp.settingCount && i < kSavedSettingsMax; ++i) {
    const SavedSetting& s = cp.settings[i];
    Key k = Key::Count;
    const bool known =
        Settings::find(s.name, k) && Settings::def(k).layer == Layer::Run;
    if (!known || (s.set && (s.value < Settings::def(k).min ||
                             s.value > Settings::def(k).max))) {
      bad = i;
      return Status::Invalid;
    }
  }
  for (size_t i = 0; i < cp.settingCount && i < kSavedSettingsMax; ++i) {
    const SavedSetting& s = cp.settings[i];
    Key k = Key::Count;
    (void)Settings::find(s.name, k);  // checked above
    if (!s.set) {
      to.unset(k);
    } else if (to.set(k, s.value) != Status::Ok) {
      SAFECRACKER_ASSERT(false);  // the range was checked above
    }
  }
  return Status::Ok;
}

void encodeCheckpoint(const Checkpoint& cp, uint8_t* out) {
  Writer w(out, kCheckpointBytes);
  w.u32(kCheckpointMagic);
  w.u16(kCheckpointVersion);
  w.u16(0);
  w.u32(static_cast<uint32_t>(kCheckpointBytes));
  w.u32(cp.generation);
  writeBody(w, cp);
  SAFECRACKER_ASSERT(w.at() == kCheckpointBytes - kCrcBytes);
  w.u32(crc32(out, kCheckpointBytes - kCrcBytes));
}

CheckpointFound decodeCheckpoint(const uint8_t* in, size_t len, Checkpoint& out,
                                 uint16_t& version) {
  if (len < kHeaderBytes + kCrcBytes || get32(in) != kCheckpointMagic ||
      get32(in + kLengthAt) != len) {
    return CheckpointFound::Damaged;
  }
  if (get32(in + len - kCrcBytes) != crc32(in, len - kCrcBytes)) {
    return CheckpointFound::Damaged;
  }
  version = static_cast<uint16_t>(in[kVersionAt] | (in[kVersionAt + 1] << 8));
  if (version != kCheckpointVersion) {
    return CheckpointFound::OtherVersion;
  }
  if (len != kCheckpointBytes) {
    return CheckpointFound::Damaged;
  }
  out.generation = get32(in + kGenerationAt);
  Reader r(in + kHeaderBytes, len - kHeaderBytes - kCrcBytes);
  // A record that passes its CRC but holds a value no firmware writes is
  // not used.
  return readBody(r, out) ? CheckpointFound::Valid : CheckpointFound::Damaged;
}

Checkpoints::Checkpoints(CheckpointStore& store, Lockable& flashMutex,
                         const StepperDriver& stepper)
    : store_(store), flash_(flashMutex), stepper_(stepper) {}

void Checkpoints::load(Checkpoint& out, CheckpointReport& report) {
  report = CheckpointReport{CheckpointFound::None, 0, false, 0};
  bool present[2] = {false, false};
  CheckpointFound found[2] = {CheckpointFound::None, CheckpointFound::None};
  uint32_t gen[2] = {0, 0};
  for (uint8_t c = 0; c < 2; ++c) {
    size_t got = 0;
    flash_.lock();
    const Status s = store_.read(c, buf_, sizeof buf_, got);
    flash_.unlock();
    if (s == Status::NotReady) {
      continue;
    }
    present[c] = true;
    if (s != Status::Ok) {
      found[c] = CheckpointFound::Damaged;  // a copy that cannot be read
      continue;
    }
    uint16_t version = 0;
    Checkpoint& candidate = scratch_;
    found[c] = decodeCheckpoint(buf_, got, candidate, version);
    if (found[c] == CheckpointFound::OtherVersion) {
      report.otherVersion = version;
    }
    if (found[c] != CheckpointFound::Valid) {
      continue;
    }
    gen[c] = candidate.generation;
    const bool best = report.found != CheckpointFound::Valid ||
                      newer(gen[c], gen[report.copy]);
    if (best) {
      out = candidate;
      report.found = CheckpointFound::Valid;
      report.copy = c;
    }
  }
  loaded_ = true;
  if (report.found == CheckpointFound::Valid) {
    const uint8_t other = report.copy ^ 1u;
    report.otherDamaged =
        present[other] && found[other] != CheckpointFound::Valid;
    generation_ = gen[report.copy];
    newest_ = report.copy;
    return;
  }
  const bool anyOther = found[0] == CheckpointFound::OtherVersion ||
                        found[1] == CheckpointFound::OtherVersion;
  report.found = anyOther                     ? CheckpointFound::OtherVersion
                 : (present[0] || present[1]) ? CheckpointFound::Damaged
                                              : CheckpointFound::None;
  // Nothing of this version is valid, so either copy may be written.
  generation_ = 0;
  newest_ = 1;
}

Status Checkpoints::save(Checkpoint& cp) {
  SAFECRACKER_ASSERT(loaded_);  // load() finds the copy to keep
  if (stepper_.isRunning()) {
    return Status::Refused;
  }
  cp.generation = generation_ + 1;
  encodeCheckpoint(cp, buf_);
  const uint8_t target = newest_ ^ 1u;
  flash_.lock();
  const Status s = store_.write(target, buf_, sizeof buf_);
  flash_.unlock();
  if (s == Status::Ok) {
    generation_ = cp.generation;
    newest_ = target;
  }
  return s;
}

}  // namespace safecracker
