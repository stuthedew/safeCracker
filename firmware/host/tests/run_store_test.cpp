// Run storage: the CRC, the checkpoint record and its two copies, and power
// cuts at every byte of a save (docs/firmware/run-storage.md).
#include "safecracker/run_store.h"

#include <gtest/gtest.h>
#include <string.h>

#include <map>
#include <random>
#include <string>
#include <vector>

#include "safecracker/checkpoint.h"
#include "safecracker/crc32.h"
#include "safecracker/devices/sample_ring.h"
#include "sim.h"

using safecracker::Checkpoint;
using safecracker::CheckpointFound;
using safecracker::CheckpointReport;
using safecracker::Checkpoints;
using safecracker::CheckpointStore;
using safecracker::kCheckpointBytes;
using safecracker::Key;
using safecracker::RunStatus;
using safecracker::Settings;
using safecracker::Status;

namespace {

// ---------------------------------------------------------------- CRC-32

TEST(Crc32, CheckValue) {
  const char* check = "123456789";
  EXPECT_EQ(safecracker::crc32(reinterpret_cast<const uint8_t*>(check), 9),
            0xCBF43926u);
  EXPECT_EQ(safecracker::crc32(nullptr, 0), 0u);
}

// The CRC bit by bit, straight from its definition (reflected polynomial
// 0xEDB88320), against the table of the firmware.
uint32_t bitwiseCrc(const uint8_t* d, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) {
    c ^= d[i];
    for (int k = 0; k < 8; ++k) c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
  }
  return c ^ 0xFFFFFFFFu;
}

TEST(Crc32, AgreesWithTheDefinitionAndInPieces) {
  std::mt19937 rng(7);
  std::vector<uint8_t> data(3000);
  for (auto& b : data) b = static_cast<uint8_t>(rng());
  for (size_t n : {1u, 31u, 32u, 1000u, 3000u}) {
    const uint32_t want = bitwiseCrc(data.data(), n);
    EXPECT_EQ(safecracker::crc32(data.data(), n), want) << n;
    const size_t half = n / 3;
    uint32_t c = safecracker::kCrc32Start;
    c = safecracker::crc32Update(c, data.data(), half);
    c = safecracker::crc32Update(c, data.data() + half, n - half);
    EXPECT_EQ(safecracker::crc32Final(c), want) << n;
  }
}

// ------------------------------------------------------------ test store

// Two copies in memory. A power cut can be set to fall after any byte that
// reaches the store: the write stops there and returns IoError, and every
// later write is lost until restart(). `inPlace` chooses what the copy then
// holds: the new bytes over the old ones (raw flash written in place), or
// only the new bytes written so far (a file truncated and rewritten). With
// `randomByte` the byte at the cut is garbage, as when power fails in the
// middle of a byte.
class CutStore : public CheckpointStore {
 public:
  Status read(uint8_t copy, uint8_t* out, size_t size, size_t& got) override {
    ++reads;
    if (failReads) return Status::IoError;
    if (!present[copy]) return Status::NotReady;
    got = std::min(size, data[copy].size());
    memcpy(out, data[copy].data(), got);
    return Status::Ok;
  }
  Status write(uint8_t copy, const uint8_t* in, size_t len) override {
    ++writes;
    if (dead) return Status::IoError;
    std::vector<uint8_t>& d = data[copy];
    if (!inPlace) d.clear();
    present[copy] = true;
    for (size_t i = 0; i < len; ++i) {
      if (budget == 0) {
        dead = true;
        if (randomByte) {
          if (d.size() <= i) d.resize(i + 1);
          d[i] = static_cast<uint8_t>(rng());
        }
        return Status::IoError;
      }
      --budget;
      if (d.size() <= i) d.resize(i + 1);
      d[i] = in[i];
    }
    if (inPlace && d.size() > len) d.resize(len);
    return Status::Ok;
  }
  void restart() {
    dead = false;
    budget = SIZE_MAX;
  }

  std::vector<uint8_t> data[2];
  bool present[2] = {false, false};
  size_t budget = SIZE_MAX;
  bool dead = false;
  bool inPlace = true;
  bool randomByte = false;
  bool failReads = false;
  int reads = 0;
  int writes = 0;
  std::mt19937 rng{11};
};

// A record whose every field depends on `n`, so that two records differ.
Checkpoint recordFor(uint32_t n) {
  Checkpoint cp{};
  cp.status = (n % 5 == 4) ? RunStatus::Ended : RunStatus::InProgress;
  cp.runId = 1000 + n;
  cp.ringId = 0xA5A50000u + n;
  cp.lastRecord = 70000 + 13 * n;
  cp.hasSample = n % 3 != 0;
  cp.lastSeq = 50000 + 11 * n;
  cp.zeroSet = n % 2 == 0;
  cp.zeroMdeg = -123456 + static_cast<int32_t>(n);
  cp.angleMdeg = 7200000 + 31 * static_cast<int32_t>(n);
  cp.savedUs = int64_t{6000000000} + n;
  Settings s;
  (void)s.set(Key::Graduations, 100);
  (void)s.set(Key::FeedMnps, 750 + static_cast<int32_t>(n));
  (void)s.set(Key::ReadingsPerPoint, 5);
  safecracker::captureRunSettings(s, cp);
  cp.procedure.version = 3;
  cp.procedure.len = static_cast<uint16_t>(500 + n);
  for (size_t i = 0; i < safecracker::kProcedureBlockMax; ++i) {
    cp.procedure.bytes[i] = static_cast<uint8_t>(i * 7 + n);
  }
  return cp;
}

bool same(const Checkpoint& a, const Checkpoint& b) {
  if (a.status != b.status || a.runId != b.runId ||
      a.generation != b.generation || a.ringId != b.ringId ||
      a.lastRecord != b.lastRecord || a.hasSample != b.hasSample ||
      a.lastSeq != b.lastSeq || a.zeroSet != b.zeroSet ||
      a.zeroMdeg != b.zeroMdeg || a.angleMdeg != b.angleMdeg ||
      a.savedUs != b.savedUs || a.settingCount != b.settingCount ||
      a.procedure.version != b.procedure.version ||
      a.procedure.len != b.procedure.len) {
    return false;
  }
  for (size_t i = 0; i < a.settingCount; ++i) {
    if (strcmp(a.settings[i].name, b.settings[i].name) != 0 ||
        a.settings[i].value != b.settings[i].value ||
        a.settings[i].set != b.settings[i].set) {
      return false;
    }
  }
  return memcmp(a.procedure.bytes, b.procedure.bytes,
                sizeof a.procedure.bytes) == 0;
}

struct Rig {
  CutStore store;
  sim::NoLock flash;
  sim::SimStepper stepper;
  Checkpoints cps{store, flash, stepper};
  Checkpoint loaded{};
  CheckpointReport report{};
  CheckpointFound load() {
    cps.load(loaded, report);
    return report.found;
  }
};

// ------------------------------------------------------ the record itself

TEST(Checkpoint, EveryFieldSurvivesARoundTrip) {
  for (uint32_t n = 0; n < 10; ++n) {
    Checkpoint cp = recordFor(n);
    cp.generation = 0xFFFFFFF0u + n;  // across the wrap
    uint8_t buf[kCheckpointBytes];
    safecracker::encodeCheckpoint(cp, buf);
    Checkpoint back{};
    uint16_t version = 0;
    ASSERT_EQ(safecracker::decodeCheckpoint(buf, sizeof buf, back, version),
              CheckpointFound::Valid);
    EXPECT_TRUE(same(cp, back)) << n;
  }
}

TEST(Checkpoint, ExtremeValuesSurvive) {
  Checkpoint cp = recordFor(1);
  cp.zeroMdeg = INT32_MIN;
  cp.angleMdeg = INT32_MAX;
  cp.savedUs = INT64_MIN;
  cp.lastSeq = UINT32_MAX;
  cp.procedure.len = safecracker::kProcedureBlockMax;
  uint8_t buf[kCheckpointBytes];
  safecracker::encodeCheckpoint(cp, buf);
  Checkpoint back{};
  uint16_t version = 0;
  ASSERT_EQ(safecracker::decodeCheckpoint(buf, sizeof buf, back, version),
            CheckpointFound::Valid);
  EXPECT_TRUE(same(cp, back));
}

TEST(Checkpoint, AnyChangedBitIsCaught) {
  const Checkpoint cp = recordFor(2);
  uint8_t good[kCheckpointBytes];
  safecracker::encodeCheckpoint(cp, good);
  for (size_t i = 0; i < kCheckpointBytes; ++i) {
    uint8_t buf[kCheckpointBytes];
    memcpy(buf, good, sizeof buf);
    buf[i] ^= static_cast<uint8_t>(1u << (i % 8));
    Checkpoint back{};
    uint16_t version = 0;
    EXPECT_NE(safecracker::decodeCheckpoint(buf, sizeof buf, back, version),
              CheckpointFound::Valid)
        << "byte " << i;
  }
}

TEST(Checkpoint, ShortOrLongCopiesAreDamaged) {
  const Checkpoint cp = recordFor(3);
  std::vector<uint8_t> buf(kCheckpointBytes + 8, 0);
  safecracker::encodeCheckpoint(cp, buf.data());
  Checkpoint back{};
  uint16_t version = 0;
  for (size_t len : {size_t{0}, size_t{4}, size_t{19}, kCheckpointBytes - 1,
                     kCheckpointBytes + 8}) {
    EXPECT_EQ(safecracker::decodeCheckpoint(buf.data(), len, back, version),
              CheckpointFound::Damaged)
        << len;
  }
}

// A valid record of another format version, as a later firmware would
// write it: reported with its version, never read as this one.
TEST(Checkpoint, AnotherVersionIsReported) {
  const Checkpoint cp = recordFor(4);
  uint8_t buf[kCheckpointBytes];
  safecracker::encodeCheckpoint(cp, buf);
  buf[4] = 9;
  buf[5] = 0;
  const uint32_t crc = safecracker::crc32(buf, kCheckpointBytes - 4);
  memcpy(buf + kCheckpointBytes - 4, &crc, 4);  // the host is little-endian
  Checkpoint back{};
  uint16_t version = 0;
  EXPECT_EQ(safecracker::decodeCheckpoint(buf, sizeof buf, back, version),
            CheckpointFound::OtherVersion);
  EXPECT_EQ(version, 9);
}

// A record that passes its CRC but holds a value no firmware writes.
TEST(Checkpoint, ImpossibleValuesAreDamaged) {
  const Checkpoint cp = recordFor(5);
  uint8_t good[kCheckpointBytes];
  safecracker::encodeCheckpoint(cp, good);
  const size_t statusAt = 16;
  const size_t hasSampleAt = 16 + 13;
  for (size_t at : {statusAt, hasSampleAt}) {
    uint8_t buf[kCheckpointBytes];
    memcpy(buf, good, sizeof buf);
    buf[at] = 7;
    const uint32_t crc = safecracker::crc32(buf, kCheckpointBytes - 4);
    memcpy(buf + kCheckpointBytes - 4, &crc, 4);
    Checkpoint back{};
    uint16_t version = 0;
    EXPECT_EQ(safecracker::decodeCheckpoint(buf, sizeof buf, back, version),
              CheckpointFound::Damaged)
        << at;
  }
}

TEST(Checkpoint, RunSettingsGoBackByName) {
  Settings from;
  ASSERT_EQ(from.set(Key::Graduations, 40), Status::Ok);
  ASSERT_EQ(from.set(Key::FeedMnps, 750), Status::Ok);
  ASSERT_EQ(from.set(Key::AutoResume, 1), Status::Ok);
  ASSERT_EQ(from.set(Key::ResumeTolMdeg, 500), Status::Ok);  // robot layer
  Checkpoint cp{};
  safecracker::captureRunSettings(from, cp);
  for (size_t i = 0; i < cp.settingCount; ++i) {
    Key k = Key::Count;
    ASSERT_TRUE(Settings::find(cp.settings[i].name, k));
    EXPECT_EQ(Settings::def(k).layer, safecracker::Layer::Run);
  }
  Settings to;
  ASSERT_EQ(to.set(Key::RapidMrps, 1200), Status::Ok);  // not set in `from`
  size_t bad = 99;
  ASSERT_EQ(safecracker::restoreRunSettings(cp, to, bad), Status::Ok);
  EXPECT_EQ(to.get(Key::Graduations), 40);
  EXPECT_EQ(to.get(Key::FeedMnps), 750);
  EXPECT_EQ(to.get(Key::AutoResume), 1);
  EXPECT_FALSE(to.isSet(Key::RapidMrps));
  EXPECT_FALSE(to.isSet(Key::ResumeTolMdeg));  // robot settings stay out
}

TEST(Checkpoint, UnknownOrOutOfRangeSettingsChangeNothing) {
  Settings from;
  ASSERT_EQ(from.set(Key::Graduations, 100), Status::Ok);
  Checkpoint cp{};
  safecracker::captureRunSettings(from, cp);
  Checkpoint unknown = cp;
  strcpy(unknown.settings[1].name, "no_such_key");
  Checkpoint robotKey = cp;
  strcpy(robotKey.settings[2].name, "resume_tol_mdeg");
  Checkpoint outOfRange = cp;
  for (size_t i = 0; i < cp.settingCount; ++i) {
    if (strcmp(cp.settings[i].name, "grad") == 0) {
      outOfRange.settings[i].value = 5000;  // grad allows 1 to 1000
    }
  }
  struct Case {
    const Checkpoint* cp;
    size_t bad;
  };
  size_t gradAt = 0;
  for (size_t i = 0; i < cp.settingCount; ++i) {
    if (strcmp(cp.settings[i].name, "grad") == 0) gradAt = i;
  }
  for (const Case& c :
       {Case{&unknown, 1}, Case{&robotKey, 2}, Case{&outOfRange, gradAt}}) {
    Settings to;
    ASSERT_EQ(to.set(Key::Graduations, 60), Status::Ok);
    size_t bad = 99;
    EXPECT_EQ(safecracker::restoreRunSettings(*c.cp, to, bad), Status::Invalid);
    EXPECT_EQ(bad, c.bad);
    EXPECT_EQ(to.get(Key::Graduations), 60);
  }
}

// ------------------------------------------------------------ two copies

TEST(Checkpoints, NothingStoredIsNone) {
  Rig r;
  EXPECT_EQ(r.load(), CheckpointFound::None);
  EXPECT_FALSE(r.report.otherDamaged);
}

TEST(Checkpoints, SavesAlternateAndTheNewestWins) {
  Rig r;
  r.load();
  for (uint32_t n = 1; n <= 5; ++n) {
    Checkpoint cp = recordFor(n);
    ASSERT_EQ(r.cps.save(cp), Status::Ok);
    EXPECT_EQ(cp.generation, n);
    EXPECT_EQ(r.store.writes, static_cast<int>(n));
    Rig again;
    again.store = r.store;
    ASSERT_EQ(again.load(), CheckpointFound::Valid);
    EXPECT_EQ(again.report.copy, (n - 1) % 2);  // copy 0 first
    EXPECT_TRUE(same(again.loaded, cp)) << n;
    EXPECT_FALSE(again.report.otherDamaged);
  }
}

TEST(Checkpoints, TheNewestWinsAcrossTheGenerationWrap) {
  Rig r;
  r.load();
  Checkpoint a = recordFor(1);
  Checkpoint b = recordFor(2);
  a.generation = 0xFFFFFFFFu;
  b.generation = 0;  // one save after a
  uint8_t buf[kCheckpointBytes];
  safecracker::encodeCheckpoint(a, buf);
  ASSERT_EQ(r.store.write(1, buf, sizeof buf), Status::Ok);
  safecracker::encodeCheckpoint(b, buf);
  ASSERT_EQ(r.store.write(0, buf, sizeof buf), Status::Ok);
  ASSERT_EQ(r.load(), CheckpointFound::Valid);
  EXPECT_EQ(r.report.copy, 0);
  EXPECT_EQ(r.loaded.runId, b.runId);
  // The next save goes over copy 1 and continues the count.
  Checkpoint c = recordFor(3);
  ASSERT_EQ(r.cps.save(c), Status::Ok);
  EXPECT_EQ(c.generation, 1u);
  Rig again;
  again.store = r.store;
  ASSERT_EQ(again.load(), CheckpointFound::Valid);
  EXPECT_EQ(again.report.copy, 1);
  EXPECT_EQ(again.loaded.runId, c.runId);
}

TEST(Checkpoints, OneDamagedCopyFallsBackToTheOther) {
  Rig r;
  r.load();
  Checkpoint first = recordFor(1);
  Checkpoint second = recordFor(2);
  ASSERT_EQ(r.cps.save(first), Status::Ok);
  ASSERT_EQ(r.cps.save(second), Status::Ok);
  r.store.data[1][100] ^= 0x40;  // the newer copy decays
  Rig again;
  again.store = r.store;
  ASSERT_EQ(again.load(), CheckpointFound::Valid);
  EXPECT_TRUE(same(again.loaded, first));
  EXPECT_TRUE(again.report.otherDamaged);
  // The next save replaces the damaged copy, never the good one.
  Checkpoint third = recordFor(3);
  ASSERT_EQ(again.cps.save(third), Status::Ok);
  EXPECT_EQ(third.generation, 2u);
  Rig last;
  last.store = again.store;
  ASSERT_EQ(last.load(), CheckpointFound::Valid);
  EXPECT_TRUE(same(last.loaded, third));
  EXPECT_FALSE(last.report.otherDamaged);
}

TEST(Checkpoints, BothDamagedOrUnreadable) {
  Rig r;
  r.load();
  Checkpoint cp = recordFor(1);
  ASSERT_EQ(r.cps.save(cp), Status::Ok);
  ASSERT_EQ(r.cps.save(cp), Status::Ok);
  r.store.data[0][50] ^= 1;
  r.store.data[1][60] ^= 1;
  Rig damaged;
  damaged.store = r.store;
  EXPECT_EQ(damaged.load(), CheckpointFound::Damaged);
  Rig unreadable;
  unreadable.store = r.store;
  unreadable.store.failReads = true;
  EXPECT_EQ(unreadable.load(), CheckpointFound::Damaged);
}

TEST(Checkpoints, AnOlderFormatIsReportedAndThenReplaced) {
  Rig r;
  r.load();
  Checkpoint cp = recordFor(1);
  uint8_t buf[kCheckpointBytes];
  safecracker::encodeCheckpoint(cp, buf);
  buf[4] = 0;  // version 0
  const uint32_t crc = safecracker::crc32(buf, kCheckpointBytes - 4);
  memcpy(buf + kCheckpointBytes - 4, &crc, 4);
  ASSERT_EQ(r.store.write(1, buf, sizeof buf), Status::Ok);
  ASSERT_EQ(r.load(), CheckpointFound::OtherVersion);
  EXPECT_EQ(r.report.otherVersion, 0);
  Checkpoint next = recordFor(2);
  ASSERT_EQ(r.cps.save(next), Status::Ok);
  Rig again;
  again.store = r.store;
  ASSERT_EQ(again.load(), CheckpointFound::Valid);
  EXPECT_TRUE(same(again.loaded, next));
}

// Flash rule: no flash write while the motor turns.
TEST(Checkpoints, RefusedWhileTheMotorTurns) {
  Rig r;
  r.load();
  ASSERT_EQ(r.stepper.enable(), Status::Ok);
  ASSERT_EQ(r.stepper.runForward(), Status::Ok);
  ASSERT_TRUE(r.stepper.isRunning());
  Checkpoint cp = recordFor(1);
  EXPECT_EQ(r.cps.save(cp), Status::Refused);
  EXPECT_EQ(r.store.writes, 0);
  r.stepper.forceStop();
  ASSERT_FALSE(r.stepper.isRunning());
  // Enabled at standstill (Held, or between positions) is allowed.
  EXPECT_TRUE(r.stepper.enabled());
  EXPECT_EQ(r.cps.save(cp), Status::Ok);
}

TEST(Checkpoints, EveryStoreAccessHoldsTheFlashMutex) {
  struct Watch : CutStore {
    Status read(uint8_t c, uint8_t* o, size_t s, size_t& g) override {
      held = held && lock->depth == 1;
      return CutStore::read(c, o, s, g);
    }
    Status write(uint8_t c, const uint8_t* d, size_t l) override {
      held = held && lock->depth == 1;
      return CutStore::write(c, d, l);
    }
    sim::NoLock* lock = nullptr;
    bool held = true;
  };
  Watch store;
  sim::NoLock flash;
  store.lock = &flash;
  sim::SimStepper stepper;
  Checkpoints cps(store, flash, stepper);
  Checkpoint out{};
  CheckpointReport rep{};
  cps.load(out, rep);
  Checkpoint cp = recordFor(1);
  ASSERT_EQ(cps.save(cp), Status::Ok);
  cps.load(out, rep);
  EXPECT_TRUE(store.held);
  EXPECT_EQ(flash.depth, 0);
  EXPECT_EQ(flash.locks, 5);  // two reads, one write, two reads
}

TEST(Checkpoints, AFailedWriteKeepsTheNewestCopy) {
  Rig r;
  r.load();
  Checkpoint first = recordFor(1);
  ASSERT_EQ(r.cps.save(first), Status::Ok);
  r.store.budget = 0;  // the next write fails at once
  Checkpoint second = recordFor(2);
  EXPECT_EQ(r.cps.save(second), Status::IoError);
  r.store.restart();
  // The retry writes the same copy again, not over the good one.
  Checkpoint third = recordFor(3);
  ASSERT_EQ(r.cps.save(third), Status::Ok);
  EXPECT_EQ(third.generation, 2u);
  Rig again;
  again.store = r.store;
  ASSERT_EQ(again.load(), CheckpointFound::Valid);
  EXPECT_TRUE(same(again.loaded, third));
}

// ---------------------------------------------------------- power cuts

// Saves records 1 to kSaves, with the power cut after byte `cutAt` of the
// whole sequence. After the restart, load() must give the last record whose
// save returned Ok, unchanged, or None when no save returned Ok. Then the
// robot must save again and find that record after another restart.
void cutAndCheck(size_t cutAt, bool inPlace, bool randomByte) {
  constexpr uint32_t kSaves = 4;
  CutStore store;
  store.inPlace = inPlace;
  store.randomByte = randomByte;
  store.rng.seed(static_cast<uint32_t>(cutAt));
  sim::NoLock flash;
  sim::SimStepper stepper;
  uint32_t committed = 0;
  Checkpoint last{};
  {
    Checkpoints cps(store, flash, stepper);
    Checkpoint out{};
    CheckpointReport rep{};
    cps.load(out, rep);
    store.budget = cutAt;
    for (uint32_t n = 1; n <= kSaves; ++n) {
      Checkpoint cp = recordFor(n);
      if (cps.save(cp) != Status::Ok) break;
      committed = n;
      last = cp;
    }
  }
  store.restart();
  Checkpoints cps(store, flash, stepper);
  Checkpoint out{};
  CheckpointReport rep{};
  cps.load(out, rep);
  if (committed == 0) {
    ASSERT_NE(rep.found, CheckpointFound::Valid) << "cut at " << cutAt;
  } else {
    ASSERT_EQ(rep.found, CheckpointFound::Valid) << "cut at " << cutAt;
    ASSERT_TRUE(same(out, last)) << "cut at " << cutAt;
  }
  Checkpoint next = recordFor(100);
  ASSERT_EQ(cps.save(next), Status::Ok);
  Checkpoints after(store, flash, stepper);
  after.load(out, rep);
  ASSERT_EQ(rep.found, CheckpointFound::Valid);
  ASSERT_TRUE(same(out, next)) << "cut at " << cutAt;
}

TEST(CheckpointPower, CutAfterEveryByteWrittenInPlace) {
  for (size_t k = 0; k <= 4 * kCheckpointBytes; ++k) {
    cutAndCheck(k, true, false);
    if (HasFatalFailure()) return;
  }
}

TEST(CheckpointPower, CutAfterEveryByteOfARewrittenFile) {
  for (size_t k = 0; k <= 4 * kCheckpointBytes; ++k) {
    cutAndCheck(k, false, false);
    if (HasFatalFailure()) return;
  }
}

TEST(CheckpointPower, CutWithARandomByteAtTheCut) {
  for (size_t k = 0; k <= 4 * kCheckpointBytes; ++k) {
    cutAndCheck(k, true, true);
    if (HasFatalFailure()) return;
  }
}

// ------------------------------------------------------------ run files

// Counts every write that reaches flash or the FRAM chip. A power cut falls
// before operation number `budget`: that operation and every later one fail
// with nothing changed, until restart().
struct Power {
  size_t budget = SIZE_MAX;
  size_t ops = 0;
  bool dead = false;
  bool spend() {
    if (dead) return false;
    if (budget == 0) {
      dead = true;
      return false;
    }
    if (budget != SIZE_MAX) --budget;
    ++ops;
    return true;
  }
  void restart() {
    dead = false;
    budget = SIZE_MAX;
  }
};

// A file system with littlefs's commit rule: what is appended reaches the
// file only at sync() or close(); a cut loses it. Opening with `truncate`
// empties the file at the same moment.
class MemFs : public safecracker::FileSystem {
 public:
  explicit MemFs(Power& p) : power(p) {}
  Status open(const char* path, bool truncate) override {
    if (failOpens > 0) {
      --failOpens;
      return Status::IoError;
    }
    if (!power.spend()) return Status::IoError;
    EXPECT_TRUE(openPath.empty());  // one file open at a time
    openPath = path;
    working = truncate ? std::vector<uint8_t>() : files[path];
    return Status::Ok;
  }
  Status append(const uint8_t* d, size_t n) override {
    if (openPath.empty()) return Status::Invalid;
    if (!power.spend()) return Status::IoError;
    working.insert(working.end(), d, d + n);
    return Status::Ok;
  }
  Status sync() override {
    if (openPath.empty()) return Status::Invalid;
    if (!power.spend()) return Status::IoError;
    files[openPath] = working;
    return Status::Ok;
  }
  Status close() override {
    if (openPath.empty()) return Status::Invalid;
    const Status s = sync();
    openPath.clear();
    return s;
  }
  Status size(const char* path, uint32_t& bytes) override {
    auto it = files.find(path);
    if (it == files.end()) return Status::NotReady;
    bytes = static_cast<uint32_t>(it->second.size());
    return Status::Ok;
  }
  Status read(const char* path, uint32_t off, uint8_t* out, size_t len,
              size_t& got) override {
    auto it = files.find(path);
    if (it == files.end()) return Status::NotReady;
    const std::vector<uint8_t>& f = it->second;
    got = off >= f.size() ? 0 : std::min(len, f.size() - off);
    if (got > 0) memcpy(out, f.data() + off, got);
    return Status::Ok;
  }
  Status remove(const char* path) override {
    if (!power.spend()) return Status::IoError;
    files.erase(path);
    return Status::Ok;
  }
  uint32_t freeBytes() override { return 1u << 20; }
  void restart() {
    openPath.clear();
    working.clear();
  }

  Power& power;
  std::map<std::string, std::vector<uint8_t>> files;
  std::string openPath;
  std::vector<uint8_t> working;
  int failOpens = 0;  // the next opens fail, as a flash error would
};

// The ring's bytes in memory, with every write counted by `power`.
class CutRingStore : public safecracker::RingStore {
 public:
  CutRingStore(Power& p, size_t bytes) : power(p), mem(bytes, 0) {}
  uint32_t sizeBytes() const override {
    return static_cast<uint32_t>(mem.size());
  }
  Status read(uint32_t a, uint8_t* out, size_t n) override {
    memcpy(out, mem.data() + a, n);
    return Status::Ok;
  }
  Status write(uint32_t a, const uint8_t* d, size_t n) override {
    if (!power.spend()) return Status::IoError;
    memcpy(mem.data() + a, d, n);
    return Status::Ok;
  }
  Power& power;
  std::vector<uint8_t> mem;
};

// One record as the test expects to find it in the file.
struct Want {
  bool sample;
  uint32_t seq;
  std::string text;
};

// Reads every chunk of a run file, checks each CRC, and collects the
// records by ring record number. `dupes` counts records stored twice.
struct ParsedRun {
  bool formatSeen = false;
  std::string info;
  std::map<uint32_t, Want> records;
  int dupes = 0;
  int gaps = 0;
  int badChunks = 0;
  uint32_t lastRecord = 0;
};

uint32_t le32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void parseRecords(const uint8_t* p, size_t len, ParsedRun& out) {
  size_t at = 0;
  while (at < len) {
    const uint8_t tag = p[at];
    const uint32_t number = le32(p + at + 1);
    Want w{};
    if (tag == 1) {
      w.sample = true;
      w.seq = le32(p + at + 5);
      at += 31;
    } else {
      ASSERT_EQ(tag, 2);
      const size_t n = p[at + 15] | (p[at + 16] << 8);
      w.text.assign(reinterpret_cast<const char*>(p + at + 17), n);
      at += 17 + n;
    }
    if (out.records.count(number)) ++out.dupes;
    out.records[number] = w;
  }
}

ParsedRun parseRun(const std::vector<uint8_t>& f) {
  ParsedRun out;
  size_t at = 0;
  while (at + 28 <= f.size()) {
    const uint8_t* c = f.data() + at;
    EXPECT_EQ(le32(c), safecracker::kChunkMagic) << "at " << at;
    const size_t len = c[6] | (c[7] << 8);
    if (at + 28 + len > f.size() ||
        le32(c + 24 + len) != safecracker::crc32(c + 4, 20 + len)) {
      ++out.badChunks;
      break;
    }
    const uint8_t* payload = c + 24;
    switch (c[4]) {
      case 1:
        out.formatSeen = true;
        break;
      case 2:
        out.info.append(reinterpret_cast<const char*>(payload), len);
        break;
      case 3:
        parseRecords(payload, len, out);
        break;
      case 4:
        ++out.gaps;
        break;
    }
    out.lastRecord = le32(c + 12);
    at += 28 + len;
  }
  return out;
}

constexpr uint32_t kRingSlots = 120;
constexpr uint32_t kRunId = 42;

// The robot's storage parts, rebuilt from the same memories at each start.
struct Robot {
  Robot(Power& p, MemFs& fs, CutRingStore& ringMem, size_t stageBytes)
      : ckStore(fs),
        cps(ckStore, flash, stepper),
        ring(ringMem, writeLock, "fram", true),
        stageBuf(stageBytes),
        store({fs, ring, cps, flash, stepper}, stageBuf.data(),
              stageBuf.size()) {
    (void)p;
  }
  safecracker::FileCheckpointStore ckStore;
  sim::NoLock flash;
  sim::NoLock writeLock;
  sim::SimStepper stepper;
  Checkpoints cps;
  safecracker::SampleRing ring;
  std::vector<uint8_t> stageBuf;
  safecracker::RunStore store;
};

// What the ring took: every record whose append returned Ok.
struct Taken {
  std::map<uint32_t, Want> records;
  uint32_t nextSeq = 0;
};

bool appendSample(Robot& r, Taken& t) {
  const uint32_t number = r.ring.headNumber();
  const safecracker::Sample s{t.nextSeq,
                              int64_t{1000} * t.nextSeq,
                              static_cast<int32_t>(t.nextSeq),
                              5,
                              -7,
                              0};
  if (r.ring.append(s) != Status::Ok) return false;
  t.records[number] = Want{true, t.nextSeq, ""};
  ++t.nextSeq;
  return true;
}

bool appendLine(Robot& r, Taken& t, const std::string& text) {
  const uint32_t number = r.ring.headNumber();
  if (r.ring.appendLine(0, 77, text.data(), text.size()) != Status::Ok) {
    return false;
  }
  t.records[number] = Want{false, 0, text};
  return true;
}

// One position: samples and two event lines, a read-ahead during "motion",
// more samples, then the save at standstill. False at the power cut.
bool position(Robot& r, Taken& t, uint32_t n) {
  for (int i = 0; i < 12; ++i) {
    if (!appendSample(r, t)) return false;
  }
  if (!appendLine(r, t,
                  "{\"t\":\"evt\",\"code\":\"reading\",\"i\":" +
                      std::to_string(n) + ",\"fit\":\"ok\"}")) {
    return false;
  }
  const Status st = r.store.stage();
  if (st != Status::Ok && st != Status::Full) return false;
  for (int i = 0; i < 8; ++i) {
    if (!appendSample(r, t)) return false;
  }
  if (!appendLine(r, t,
                  "{\"t\":\"evt\",\"code\":\"position\",\"pos\":" +
                      std::to_string(n) + "}")) {
    return false;
  }
  Checkpoint cp{};
  cp.status = RunStatus::InProgress;
  cp.runId = kRunId;
  cp.procedure.version = 1;
  cp.procedure.len = 1;
  cp.procedure.bytes[0] = static_cast<uint8_t>(n);
  return r.store.commit(cp) == Status::Ok;
}

constexpr char kInfo[] = "fw=test\nproto=1\ngrad=100\n";

// Formats the ring, opens the run and saves positions 1 to `positions`,
// with the power cut at operation `cutAt`. Then restarts, opens the run
// again (or a new one if its file never reached flash), saves once more,
// and checks that the file holds every record the ring took, each once.
void runWithCut(size_t cutAt, uint32_t positions, size_t stageBytes,
                size_t* opsOut) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Taken taken;
  {
    Robot r(power, fs, ringMem, stageBytes);
    safecracker::RecoveryReport rep{};
    ASSERT_EQ(r.ring.open(rep), Status::Ok);
    Checkpoint cp{};
    CheckpointReport crep{};
    r.cps.load(cp, crep);
    power.budget = cutAt;
    bool alive = r.store.openRun(kRunId, r.ring.ringId(), kInfo,
                                 sizeof kInfo - 1) == Status::Ok;
    for (uint32_t n = 1; alive && n <= positions; ++n) {
      alive = position(r, taken, n);
    }
    if (opsOut != nullptr) *opsOut = power.ops;
  }
  power.restart();
  fs.restart();
  Robot r(power, fs, ringMem, stageBytes);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok) << "cut " << cutAt;
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  if (crep.found == CheckpointFound::Valid) {
    EXPECT_EQ(cp.runId, kRunId);
    EXPECT_EQ(cp.ringId, r.ring.ringId());
  }
  Status s = r.store.reopenRun(kRunId, r.ring.ringId());
  if (s == Status::NotReady) {
    s = r.store.openRun(kRunId, r.ring.ringId(), kInfo, sizeof kInfo - 1);
  }
  ASSERT_EQ(s, Status::Ok) << "cut " << cutAt;
  // The run goes on after the restart, as a resumed run does.
  for (uint32_t n = positions + 1; n <= positions + 2; ++n) {
    ASSERT_TRUE(position(r, taken, n)) << "cut " << cutAt;
  }
  Checkpoint last{};
  last.status = RunStatus::Ended;
  last.runId = kRunId;
  ASSERT_EQ(r.store.commit(last), Status::Ok) << "cut " << cutAt;
  EXPECT_EQ(r.ring.unsavedCount(), 0u);

  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  ASSERT_TRUE(run.formatSeen) << "cut " << cutAt;
  EXPECT_EQ(run.info, kInfo) << "cut " << cutAt;
  EXPECT_EQ(run.badChunks, 0) << "cut " << cutAt;
  EXPECT_EQ(run.dupes, 0) << "cut " << cutAt;
  EXPECT_EQ(run.gaps, 0) << "cut " << cutAt;
  ASSERT_EQ(run.records.size(), taken.records.size()) << "cut " << cutAt;
  for (const auto& [number, want] : taken.records) {
    auto it = run.records.find(number);
    ASSERT_NE(it, run.records.end()) << "record " << number << " cut " << cutAt;
    EXPECT_EQ(it->second.sample, want.sample);
    EXPECT_EQ(it->second.seq, want.seq);
    EXPECT_EQ(it->second.text, want.text);
  }
  // The checkpoint names the file's last record and last sample.
  Checkpoint after{};
  CheckpointReport arep{};
  r.cps.load(after, arep);
  ASSERT_EQ(arep.found, CheckpointFound::Valid);
  EXPECT_EQ(after.status, RunStatus::Ended);
  EXPECT_EQ(after.lastRecord, run.lastRecord);
  EXPECT_EQ(after.lastRecord, r.ring.headNumber() - 1);
  if (taken.nextSeq > 0) {
    EXPECT_TRUE(after.hasSample);
    EXPECT_EQ(after.lastSeq, taken.nextSeq - 1);
  }
}

TEST(RunStore, ARunWithoutACutKeepsEveryRecordOnce) {
  size_t ops = 0;
  runWithCut(SIZE_MAX, 6, 64 * 1024, &ops);
  EXPECT_GT(ops, 20u);
}

TEST(RunStore, RefusedWhileTheMotorTurns) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, 8192);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  ASSERT_EQ(r.store.openRun(kRunId, r.ring.ringId(), kInfo, 4), Status::Ok);
  Taken t;
  ASSERT_TRUE(appendSample(r, t));
  ASSERT_EQ(r.stepper.enable(), Status::Ok);
  ASSERT_EQ(r.stepper.runForward(), Status::Ok);
  const size_t before = power.ops;
  EXPECT_EQ(r.store.stage(), Status::Ok);  // FRAM only: allowed
  EXPECT_EQ(r.store.commit(cp), Status::Refused);
  EXPECT_EQ(r.store.openRun(kRunId + 1, r.ring.ringId(), kInfo, 4),
            Status::Refused);
  EXPECT_EQ(power.ops, before);
  EXPECT_EQ(fs.files.size(), 1u);
  r.stepper.forceStop();
  EXPECT_EQ(r.store.commit(cp), Status::Ok);
}

// A small stage buffer fills during the read-ahead; the save writes it and
// reads on until the ring is copied.
TEST(RunStore, ASmallStageBufferStillCopiesEverything) {
  runWithCut(SIZE_MAX, 6, safecracker::kChunkMax, nullptr);
}

TEST(RunStore, ANewRingNumberingStartsANewSegment) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Taken t;
  uint32_t firstRing = 0;
  {
    Robot r(power, fs, ringMem, 8192);
    safecracker::RecoveryReport rep{};
    ASSERT_EQ(r.ring.open(rep), Status::Ok);
    Checkpoint cp{};
    CheckpointReport crep{};
    r.cps.load(cp, crep);
    firstRing = r.ring.ringId();
    ASSERT_EQ(r.store.openRun(kRunId, firstRing, kInfo, 4), Status::Ok);
    ASSERT_TRUE(position(r, t, 1));
    ASSERT_EQ(r.ring.erase(), Status::Ok);  // e.g. a new FRAM layout
  }
  Robot r(power, fs, ringMem, 8192);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  ASSERT_NE(r.ring.ringId(), firstRing);
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  ASSERT_EQ(r.store.reopenRun(kRunId, r.ring.ringId()), Status::Ok);
  const uint32_t before = static_cast<uint32_t>(t.records.size());
  Taken t2;
  t2.nextSeq = t.nextSeq;
  ASSERT_TRUE(appendSample(r, t2));  // record number 1 of the new ring
  Checkpoint last{};
  last.status = RunStatus::Ended;
  ASSERT_EQ(r.store.commit(last), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  // Record number 1 appears twice, once per ring: the chunks' ring ids
  // tell the two apart. The copy was not skipped as a duplicate.
  EXPECT_EQ(run.dupes, 1);
  EXPECT_EQ(run.records.size(), before);
  EXPECT_EQ(run.records.at(1).seq, t2.nextSeq - 1);
}

TEST(RunStore, ReopenWithoutAFileIsNotReady) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, 8192);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  EXPECT_EQ(r.store.reopenRun(7, r.ring.ringId()), Status::NotReady);
  EXPECT_FALSE(r.store.isOpen());
  Checkpoint cp{};
  EXPECT_EQ(r.store.commit(cp), Status::NotReady);
}

TEST(RunStore, ADamagedFileIsRefused) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, 8192);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(7, path, sizeof path);
  fs.files[path] = std::vector<uint8_t>(500, 0x5A);
  EXPECT_EQ(r.store.reopenRun(7, r.ring.ringId()), Status::Invalid);
}

TEST(RunStore, TheFileDescribesItself) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, 8192);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  std::string info(5000, 'x');  // longer than one chunk
  ASSERT_EQ(r.store.openRun(3, r.ring.ringId(), info.data(), info.size()),
            Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(3, path, sizeof path);
  EXPECT_STREQ(path, "/run_00000003.scr");
  const std::vector<uint8_t>& f = fs.files[path];
  const std::string text(f.begin() + 24, f.begin() + 24 + 33);
  EXPECT_EQ(text.rfind("format=safecracker-run\nversion=1", 0), 0u);
  const ParsedRun run = parseRun(f);
  EXPECT_TRUE(run.formatSeen);
  EXPECT_EQ(run.info, info);
}

// A save that fails (here a flash error at open) leaves the ring's mark
// where it was. The ring then refuses new records rather than overwrite
// ones the file lacks, and the next save copies them all.
TEST(RunStore, AFailedSaveKeepsTheRecordsInTheRing) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, 64 * 1024);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  ASSERT_EQ(r.store.openRun(kRunId, r.ring.ringId(), kInfo, 4), Status::Ok);
  Taken t;
  for (int i = 0; i < 30; ++i) ASSERT_TRUE(appendSample(r, t));
  fs.failOpens = 1;
  cp.status = RunStatus::InProgress;
  EXPECT_EQ(r.store.commit(cp), Status::IoError);
  EXPECT_EQ(r.ring.unsavedCount(), 30u);
  int refused = 0;
  for (uint32_t i = 0; i < 2 * kRingSlots; ++i) {
    if (!appendSample(r, t)) ++refused;
  }
  EXPECT_GT(refused, 0);
  ASSERT_EQ(r.store.commit(cp), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  EXPECT_EQ(run.gaps, 0);
  EXPECT_EQ(run.dupes, 0);
  EXPECT_EQ(run.records.size(), t.records.size());
}

// Power cut before every write to flash or FRAM of a run of four
// positions, then a restart and one more save.
TEST(RunStorePower, CutBeforeEveryWrite) {
  size_t total = 0;
  runWithCut(SIZE_MAX, 4, 64 * 1024, &total);
  ASSERT_GT(total, 0u);
  for (size_t k = 0; k <= total; ++k) {
    runWithCut(k, 4, 64 * 1024, nullptr);
    if (HasFatalFailure()) return;
  }
}

TEST(RunStorePower, CutBeforeEveryWriteWithASmallStageBuffer) {
  size_t total = 0;
  runWithCut(SIZE_MAX, 4, safecracker::kChunkMax, &total);
  for (size_t k = 0; k <= total; ++k) {
    runWithCut(k, 4, safecracker::kChunkMax, nullptr);
    if (HasFatalFailure()) return;
  }
}

}  // namespace
