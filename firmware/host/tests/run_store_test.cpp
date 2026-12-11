// Run storage: the CRC, the checkpoint record and its two copies, and power
// cuts at every byte of a save (docs/firmware/run-storage.md).
#include "safecracker/run_store.h"

#include <gtest/gtest.h>
#include <string.h>

#include <cmath>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "mem_fs.h"
#include "run_file.h"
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
using sim::MemFs;
using sim::Power;
using test::le32;
using test::ParsedRun;
using test::parseRun;
using test::Want;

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
  cp.ringLost = n % 4 == 1;
  cp.zeroSet = n % 2 == 0;
  cp.zeroMdeg = -123456 + static_cast<int32_t>(n);
  cp.angleMdeg = 7200000 + 31 * static_cast<int32_t>(n);
  cp.encCounts = static_cast<uint16_t>((397 * n) % 4096);
  cp.encCpr = 4096;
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
      a.lastSeq != b.lastSeq || a.ringLost != b.ringLost ||
      a.zeroSet != b.zeroSet || a.zeroMdeg != b.zeroMdeg ||
      a.angleMdeg != b.angleMdeg || a.encCounts != b.encCounts ||
      a.encCpr != b.encCpr || a.savedUs != b.savedUs ||
      a.settingCount != b.settingCount ||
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
  cp.encCounts = 4095;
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
  const size_t ringLostAt = 16 + 18;
  const size_t encCountsHighAt = 16 + 29;  // a reading past counts per turn
  for (size_t at : {statusAt, hasSampleAt, ringLostAt, encCountsHighAt}) {
    uint8_t buf[kCheckpointBytes];
    memcpy(buf, good, sizeof buf);
    buf[at] = at == encCountsHighAt ? 0xFF : 7;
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
    bool alive = r.store.openRun(kRunId, kInfo, sizeof kInfo - 1) == Status::Ok;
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
  Status s = r.store.reopenRun(kRunId);
  if (s == Status::NotReady) {
    s = r.store.openRun(kRunId, kInfo, sizeof kInfo - 1);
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
  // Coded samples come back with every field.
  for (const auto& [number, smp] : run.samples) {
    EXPECT_EQ(smp.tUs, int64_t{1000} * smp.seq) << number;
    EXPECT_EQ(smp.steps, static_cast<int32_t>(smp.seq)) << number;
    EXPECT_EQ(smp.angleMdeg, 5);
    EXPECT_EQ(smp.raw, -7);
  }
  EXPECT_GT(run.sampleChunks, 0) << "cut " << cutAt;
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
  ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
  Taken t;
  ASSERT_TRUE(appendSample(r, t));
  ASSERT_EQ(r.stepper.enable(), Status::Ok);
  ASSERT_EQ(r.stepper.runForward(), Status::Ok);
  const size_t before = power.ops;
  EXPECT_EQ(r.store.stage(), Status::Ok);  // FRAM only: allowed
  EXPECT_EQ(r.store.commit(cp), Status::Refused);
  EXPECT_EQ(r.store.openRun(kRunId + 1, kInfo, 4), Status::Refused);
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
    ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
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
  ASSERT_EQ(r.store.reopenRun(kRunId), Status::Ok);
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
  EXPECT_EQ(run.rings, 2);
  EXPECT_EQ(run.dupes, 0);  // none within one ring id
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
  EXPECT_EQ(r.store.reopenRun(7), Status::NotReady);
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
  EXPECT_EQ(r.store.reopenRun(7), Status::Invalid);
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
  ASSERT_EQ(r.store.openRun(3, info.data(), info.size()), Status::Ok);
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
  ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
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

// A move that lasts longer than the ring: stageAhead() copies the ring's
// records into the stage buffer and the ring takes new ones in their place.
TEST(RunStore, StageAheadLetsAMoveOutlastTheRing) {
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
  ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
  Taken t;
  ASSERT_EQ(r.stepper.enable(), Status::Ok);
  ASSERT_EQ(r.stepper.runForward(), Status::Ok);
  const size_t flashOps = fs.files.size();
  for (int lap = 0; lap < 4; ++lap) {
    for (uint32_t i = 0; i < kRingSlots - 10; ++i) {
      ASSERT_TRUE(appendSample(r, t)) << "lap " << lap << " sample " << i;
    }
    ASSERT_TRUE(appendLine(r, t, "{\"t\":\"evt\",\"code\":\"lap\"}"));
    ASSERT_EQ(r.store.stageAhead(), Status::Ok);
    EXPECT_EQ(r.ring.unsavedCount(), 0u);
  }
  EXPECT_EQ(fs.files.size(), flashOps);  // no file was made or touched
  r.stepper.forceStop();
  cp.status = RunStatus::InProgress;
  ASSERT_EQ(r.store.commit(cp), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  EXPECT_EQ(run.gaps, 0);
  EXPECT_EQ(run.dupes, 0);
  EXPECT_EQ(run.badChunks, 0);
  EXPECT_EQ(run.records.size(), t.records.size());
  EXPECT_GT(t.records.size(), size_t{3} * kRingSlots);
  EXPECT_EQ(cp.lastRecord, run.lastRecord);
}

// With the stage buffer full, the ring is released only as far as the
// buffer holds, and then refuses records rather than lose unsaved ones.
TEST(RunStore, StageAheadWithAFullBufferKeepsTheRestInTheRing) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Robot r(power, fs, ringMem, safecracker::kChunkMax);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
  Taken t;
  ASSERT_EQ(r.stepper.enable(), Status::Ok);
  ASSERT_EQ(r.stepper.runForward(), Status::Ok);
  const std::string line(200, 'x');  // lines are stored as they are
  bool full = false;
  int refused = 0;
  for (int i = 0; i < 400 && refused == 0; ++i) {
    if (!appendLine(r, t, line)) {
      ++refused;
      break;
    }
    const Status st = r.store.stageAhead();
    ASSERT_TRUE(st == Status::Ok || st == Status::Full);
    full = full || st == Status::Full;
  }
  EXPECT_TRUE(full);
  EXPECT_GT(refused, 0);
  EXPECT_GT(r.ring.unsavedCount(), 0u);
  r.stepper.forceStop();
  cp.status = RunStatus::InProgress;
  ASSERT_EQ(r.store.commit(cp), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  EXPECT_EQ(run.gaps, 0);
  EXPECT_EQ(run.dupes, 0);
  EXPECT_EQ(run.records.size(), t.records.size());
}

// A power cut before the save that follows stageAhead(): the stage buffer
// is gone. The file says which records it lacks, and holds no record twice.
TEST(RunStore, ACutAfterStageAheadLeavesAGapTheFileNames) {
  Power power;
  MemFs fs(power);
  CutRingStore ringMem(
      power, safecracker::kRingBase + kRingSlots * safecracker::kSlotBytes);
  Taken t;
  {
    Robot r(power, fs, ringMem, 64 * 1024);
    safecracker::RecoveryReport rep{};
    ASSERT_EQ(r.ring.open(rep), Status::Ok);
    Checkpoint cp{};
    CheckpointReport crep{};
    r.cps.load(cp, crep);
    ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
    ASSERT_EQ(r.stepper.enable(), Status::Ok);
    ASSERT_EQ(r.stepper.runForward(), Status::Ok);
    for (int lap = 0; lap < 3; ++lap) {
      for (uint32_t i = 0; i < kRingSlots - 10; ++i) {
        ASSERT_TRUE(appendSample(r, t));
      }
      ASSERT_EQ(r.store.stageAhead(), Status::Ok);
    }
  }  // the power is cut: the ring's chip keeps its newest lap
  Robot r(power, fs, ringMem, 64 * 1024);
  safecracker::RecoveryReport rep{};
  ASSERT_EQ(r.ring.open(rep), Status::Ok);
  Checkpoint cp{};
  CheckpointReport crep{};
  r.cps.load(cp, crep);
  ASSERT_EQ(r.store.reopenRun(kRunId), Status::Ok);
  cp.status = RunStatus::InProgress;
  ASSERT_EQ(r.store.commit(cp), Status::Ok);
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(kRunId, path, sizeof path);
  const ParsedRun run = parseRun(fs.files[path]);
  EXPECT_EQ(run.gaps, 1);
  EXPECT_EQ(run.dupes, 0);
  EXPECT_EQ(run.badChunks, 0);
  // What the chip still held is in the file: the newest records.
  EXPECT_GT(run.records.size(), size_t{kRingSlots} / 2);
  EXPECT_LT(run.records.size(), t.records.size());
  EXPECT_EQ(run.records.rbegin()->first, t.records.rbegin()->first);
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

// ------------------------------------------------------------ resume

namespace {

using safecracker::ResumeNow;
using safecracker::ResumePlan;
using safecracker::ResumeWhy;

struct Procedure : safecracker::ProcedureCheck {
  bool ok = true;
  bool accepts(const safecracker::ProcedureBlock& b) const override {
    return ok && b.version == 1;
  }
};

// A run saved once, at a dial angle 20 turns from where the encoder was at
// start-up, then a restart: what planResume() sees.
struct Resume {
  Power power;
  MemFs fs{power};
  CutRingStore ringMem{
      power, safecracker::kRingBase + kRingSlots* safecracker::kSlotBytes};
  std::unique_ptr<Robot> r;
  Checkpoint cp{};
  CheckpointReport report{};
  Settings settings;
  Procedure procedure;
  ResumeNow now{true, 0, 1010, 4096, 2000, false, 0};

  Resume() {
    r = std::make_unique<Robot>(power, fs, ringMem, 8192);
    safecracker::RecoveryReport rep{};
    EXPECT_EQ(r->ring.open(rep), Status::Ok);
    r->cps.load(cp, report);
    EXPECT_EQ(r->store.openRun(kRunId, kInfo, 4), Status::Ok);
    Taken t;
    for (int i = 0; i < 10; ++i) EXPECT_TRUE(appendSample(*r, t));
    Settings run;
    EXPECT_EQ(run.set(Key::Graduations, 100), Status::Ok);
    EXPECT_EQ(run.set(Key::AutoResume, 1), Status::Ok);
    Checkpoint save{};
    save.status = RunStatus::InProgress;
    save.runId = kRunId;
    save.zeroSet = true;
    save.zeroMdeg = 1000000;
    save.angleMdeg = 7200000;
    save.encCounts = 1000;
    save.encCpr = 4096;
    safecracker::captureRunSettings(run, save);
    save.procedure.version = 1;
    save.procedure.len = 4;
    EXPECT_EQ(r->store.commit(save), Status::Ok);
    restart();
  }
  void restart() {
    power.restart();
    fs.restart();
    r = std::make_unique<Robot>(power, fs, ringMem, 8192);
    safecracker::RecoveryReport rep{};
    EXPECT_EQ(r->ring.open(rep), Status::Ok);
    r->cps.load(cp, report);
  }
  ResumePlan plan() {
    return safecracker::planResume(cp, report, now, procedure, r->store,
                                   settings);
  }
  std::string path() const {
    char p[safecracker::kRunPathBytes];
    safecracker::runPath(kRunId, p, sizeof p);
    return p;
  }
};

}  // namespace

TEST(Resume, ContinuesFromTheCheckpoint) {
  Resume x;
  const ResumePlan p = x.plan();
  ASSERT_EQ(p.why, ResumeWhy::Ok);
  EXPECT_STREQ(safecracker::resumeWhyName(p.why), "ok");
  EXPECT_EQ(p.movedMdeg, 10 * 360000 / 4096);  // 10 counts
  // The dial number is where the dial stands: the old distance from the
  // zero plus the small move while the robot was off.
  EXPECT_EQ(int64_t{x.now.angleMdeg} - p.zeroMdeg,
            int64_t{7200000} - 1000000 + p.movedMdeg);
  EXPECT_FALSE(p.ringChanged);
  EXPECT_TRUE(p.autoResume);
  EXPECT_EQ(x.settings.get(Key::Graduations), 100);
  EXPECT_TRUE(x.r->store.isOpen());
  EXPECT_EQ(x.r->store.fileLastRecord(), x.cp.lastRecord);
}

TEST(Resume, ASmallMoveAcrossTheEncoderWrapIsAccepted) {
  Resume x;
  x.cp.encCounts = 4090;
  x.now.encCounts = 5;
  const ResumePlan p = x.plan();
  ASSERT_EQ(p.why, ResumeWhy::Ok);
  EXPECT_EQ(p.movedMdeg, 11 * 360000 / 4096);
}

TEST(Resume, AutoResumeFollowsTheRunSetting) {
  Resume x;
  Settings off;
  ASSERT_EQ(off.set(Key::Graduations, 100), Status::Ok);
  safecracker::captureRunSettings(off, x.cp);
  EXPECT_EQ(x.plan().why, ResumeWhy::Ok);
  EXPECT_FALSE(x.plan().autoResume);
}

TEST(Resume, AFormattedRingIsReportedAndTheRunGoesOn) {
  Resume x;
  ASSERT_EQ(x.r->ring.erase(), Status::Ok);
  x.restart();
  const ResumePlan p = x.plan();
  EXPECT_EQ(p.why, ResumeWhy::Ok);
  EXPECT_TRUE(p.ringChanged);
}

// Every way a resume can fail, each with its name, and none of them
// changes the settings.
TEST(Resume, EveryFailureHasItsName) {
  struct Case {
    const char* name;
    void (*spoil)(Resume&);
  };
  const Case cases[] = {
      {"no_checkpoint",
       [](Resume& x) { x.report.found = CheckpointFound::None; }},
      {"checkpoint_damaged",
       [](Resume& x) { x.report.found = CheckpointFound::Damaged; }},
      {"checkpoint_version",
       [](Resume& x) { x.report.found = CheckpointFound::OtherVersion; }},
      {"run_ended", [](Resume& x) { x.cp.status = RunStatus::Ended; }},
      {"dial_position_lost", [](Resume& x) { x.cp.zeroSet = false; }},
      {"self_test", [](Resume& x) { x.now.selfTestOk = false; }},
      {"encoder_changed", [](Resume& x) { x.now.encCpr = 16384; }},
      {"dial_moved", [](Resume& x) { x.now.encCounts = 1000 + 2048; }},
      {"dial_moved", [](Resume& x) { x.now.encCounts = 1000 - 24; }},
      {"motor_running",
       [](Resume& x) {
         ASSERT_EQ(x.r->stepper.enable(), Status::Ok);
         ASSERT_EQ(x.r->stepper.runForward(), Status::Ok);
       }},
      {"run_file_missing", [](Resume& x) { x.fs.files.erase(x.path()); }},
      {"run_file_damaged",
       [](Resume& x) { x.fs.files[x.path()].assign(300, 0x5A); }},
      {"run_file_short",
       [](Resume& x) {
         // The checkpoint names records past the file's end.
         x.cp.lastRecord += 5;
       }},
      {"procedure_rejected", [](Resume& x) { x.procedure.ok = false; }},
      {"settings_invalid",
       [](Resume& x) { strcpy(x.cp.settings[0].name, "no_such_key"); }},
  };
  for (const Case& c : cases) {
    Resume x;
    c.spoil(x);
    const ResumePlan p = x.plan();
    EXPECT_STREQ(safecracker::resumeWhyName(p.why), c.name);
    EXPECT_FALSE(x.settings.isSet(Key::Graduations)) << c.name;
    EXPECT_FALSE(p.autoResume) << c.name;
  }
}

TEST(Resume, TheToleranceIsInclusive) {
  Resume x;
  x.now.encCounts = 1000;
  x.now.tolMdeg = 0;
  EXPECT_EQ(x.plan().why, ResumeWhy::Ok);
  Resume y;
  y.now.encCounts = 1001;
  y.now.tolMdeg = 360000 / 4096 - 1;
  EXPECT_EQ(y.plan().why, ResumeWhy::DialMoved);
}

TEST(Resume, NamesAreDistinct) {
  std::set<std::string> names;
  const auto last = static_cast<int>(ResumeWhy::SettingsInvalid);
  for (int i = 0; i <= last; ++i) {
    const std::string n = safecracker::resumeWhyName(static_cast<ResumeWhy>(i));
    EXPECT_EQ(n.find_first_not_of("abcdefghijklmnopqrstuvwxyz_"),
              std::string::npos)
        << n;
    names.insert(n);
  }
  EXPECT_EQ(names.size(), static_cast<size_t>(last + 1));
}

// After Set zero since the restart, the dial may have moved any distance
// and the zero you entered is the one used.
TEST(Resume, SetZeroAfterTheRestartReplacesTheAngleCheck) {
  Resume x;
  x.now.encCounts = 1000 + 2048;  // half a turn: dial_moved without it
  x.now.encCpr = 16384;           // and another encoder
  x.now.zeroSet = true;
  x.now.zeroMdeg = -4321;
  const ResumePlan p = x.plan();
  ASSERT_EQ(p.why, ResumeWhy::Ok);
  EXPECT_TRUE(p.rezeroed);
  EXPECT_EQ(p.zeroMdeg, -4321);
  EXPECT_EQ(p.movedMdeg, 0);
  // The other checks still apply.
  Resume y;
  y.now.zeroSet = true;
  y.now.selfTestOk = false;
  EXPECT_EQ(y.plan().why, ResumeWhy::SelfTest);
}

// A stall or a hard stop cleared the dial position, and the save after the
// fault stored that: Set zero since the restart is the only way on.
TEST(Resume, ADialPositionLostInAFaultNeedsSetZero) {
  Resume x;
  x.cp.zeroSet = false;
  EXPECT_EQ(x.plan().why, ResumeWhy::ZeroLost);
  EXPECT_EQ(safecracker::checkResumeRecord(x.cp, x.report, false),
            ResumeWhy::ZeroLost);
  Resume y;
  y.cp.zeroSet = false;
  y.now.zeroSet = true;
  y.now.zeroMdeg = 1234;
  EXPECT_EQ(safecracker::checkResumeRecord(y.cp, y.report, true),
            ResumeWhy::Ok);
  const ResumePlan p = y.plan();
  ASSERT_EQ(p.why, ResumeWhy::Ok);
  EXPECT_TRUE(p.rezeroed);
  EXPECT_EQ(p.zeroMdeg, 1234);
}

// ------------------------------------------------------------ save rule

TEST(SaveRule, DueAtThreeQuartersOfTheRing) {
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
  ASSERT_EQ(r.store.openRun(kRunId, kInfo, 4), Status::Ok);
  const uint32_t cap = r.ring.capacity();
  const uint32_t due = (cap * 75 + 99) / 100;  // first count at 75% or more
  EXPECT_TRUE(safecracker::logSaved(r.ring));
  Taken t;
  while (r.ring.unsavedCount() + 1 < due) ASSERT_TRUE(appendSample(r, t));
  EXPECT_FALSE(safecracker::saveDue(r.ring));
  EXPECT_FALSE(safecracker::logSaved(r.ring));
  ASSERT_TRUE(appendSample(r, t));
  EXPECT_TRUE(safecracker::saveDue(r.ring));
  // The save clears it, and an update may go ahead.
  cp.status = RunStatus::InProgress;
  ASSERT_EQ(r.store.commit(cp), Status::Ok);
  EXPECT_FALSE(safecracker::saveDue(r.ring));
  EXPECT_TRUE(safecracker::logSaved(r.ring));
}

TEST(SaveRule, TheNameIsTheProtocolValue) {
  EXPECT_STREQ(safecracker::kUpdateWhyLogUnsaved, "log_unsaved");
}

// ------------------------------------------------------------ sample codec

namespace {

using safecracker::Sample;

safecracker::SampleCodecWork codecWork;

bool sameSample(const Sample& a, const Sample& b) {
  return a.seq == b.seq && a.tUs == b.tUs && a.steps == b.steps &&
         a.angleMdeg == b.angleMdeg && a.raw == b.raw && a.flags == b.flags;
}

// Encodes and decodes `in`; checks every field comes back. Returns the
// coded bytes, 0 when the block was not coded.
size_t roundTrip(const std::vector<Sample>& in, uint32_t first = 77,
                 uint16_t cpr = 4096) {
  std::vector<uint8_t> buf(8192);
  const size_t len = safecracker::encodeSampleBlock(
      first, in.data(), in.size(), cpr, codecWork, buf.data(), buf.size());
  if (len == 0) return 0;
  std::vector<Sample> out(safecracker::kSampleBlockMax);
  uint32_t f = 0;
  size_t n = 0;
  EXPECT_TRUE(safecracker::decodeSampleBlock(buf.data(), len, f, out.data(),
                                             out.size(), n, codecWork));
  EXPECT_EQ(f, first);
  EXPECT_EQ(n, in.size());
  for (size_t i = 0; i < in.size() && i < n; ++i) {
    EXPECT_TRUE(sameSample(in[i], out[i])) << "sample " << i;
  }
  return len;
}

// A dial sweep at 1 number/s on a 100-number dial, an AS5600 angle (4,096
// counts a turn), HX711 counts with 59 counts rms noise, 80 samples/s with
// 3 µs of timing jitter: the signals of lossless_storage_sim.py (dashboard
// storage document).
std::vector<Sample> realistic(size_t n, uint32_t seed) {
  std::mt19937 rng(seed);
  std::normal_distribution<double> noise(0.0, 59.0), jitter(0.0, 3.0);
  std::vector<Sample> v(n);
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / 80.0;
    const double deg = 3.6 * t;
    const int64_t counts = std::llround(deg / 360.0 * 4096.0);
    v[i].seq = 5000 + static_cast<uint32_t>(i);
    v[i].tUs = 900000000 + std::llround(t * 1e6 + jitter(rng));
    v[i].steps = static_cast<int32_t>(std::llround(deg / 1.8 * 16));
    v[i].angleMdeg = static_cast<int32_t>(counts * 360000 / 4096);
    v[i].raw = static_cast<int32_t>(std::llround(150000.0 + noise(rng)));
    v[i].flags = 0;
  }
  return v;
}

}  // namespace

TEST(SampleCodec, RealisticSignalsRoundTripSmall) {
  const std::vector<Sample> v = realistic(safecracker::kSampleBlockMax, 3);
  const size_t len = roundTrip(v);
  ASSERT_GT(len, 0u);
  const double perSample = static_cast<double>(len) / v.size();
  // Load noise alone has an entropy of about 8 bits a sample; the six
  // fields together stay well under the 31 bytes of an uncoded sample.
  EXPECT_LT(perSample, 3.0) << perSample;
  printf("[ sizes    ] %.2f bytes a sample in a block of %zu\n", perSample,
         v.size());
}

TEST(SampleCodec, TheAngleInCountsIsSmallerAndExact) {
  const std::vector<Sample> v = realistic(safecracker::kSampleBlockMax, 4);
  const size_t inMdeg = roundTrip(v, 1, 0);
  const size_t inCounts = roundTrip(v, 1, 4096);
  ASSERT_GT(inMdeg, 0u);
  EXPECT_LT(inCounts, inMdeg);
  // An angle the Sampler cannot make from counts falls back to 0.001 deg.
  std::vector<Sample> odd = v;
  odd[100].angleMdeg += 1;
  EXPECT_GT(roundTrip(odd, 1, 4096), 0u);
}

TEST(SampleCodec, EveryBlockLengthRoundTrips) {
  const std::vector<Sample> all = realistic(safecracker::kSampleBlockMax, 9);
  for (size_t n = 1; n <= all.size(); ++n) {
    std::vector<Sample> v(all.begin(), all.begin() + n);
    ASSERT_GT(roundTrip(v), 0u) << n;
    if (HasFailure()) return;
  }
}

TEST(SampleCodec, RandomValuesRoundTrip) {
  std::mt19937_64 rng(11);
  for (int trial = 0; trial < 50; ++trial) {
    std::vector<Sample> v(1 + rng() % safecracker::kSampleBlockMax);
    for (Sample& s : v) {
      s.seq = static_cast<uint32_t>(rng());
      s.tUs = static_cast<int64_t>(rng() >> 8);
      s.steps = static_cast<int32_t>(rng());
      s.angleMdeg = static_cast<int32_t>(rng());
      s.raw = static_cast<int32_t>(rng() % 16777216) - 8388608;
      s.flags = static_cast<uint16_t>(rng());
    }
    roundTrip(v);  // coded or refused; when coded, exact
    if (HasFailure()) return;
  }
}

TEST(SampleCodec, ExtremeValuesRoundTripOrAreRefused) {
  std::vector<Sample> v(8);
  for (size_t i = 0; i < v.size(); ++i) {
    v[i].seq = i % 2 ? UINT32_MAX : 0;
    v[i].tUs = i % 2 ? INT64_MAX : INT64_MIN;
    v[i].steps = i % 2 ? INT32_MAX : INT32_MIN;
    v[i].angleMdeg = i % 2 ? INT32_MIN : INT32_MAX;
    v[i].raw = INT32_MIN;
    v[i].flags = UINT16_MAX;
  }
  EXPECT_EQ(roundTrip(v), 0u);  // t_us cannot be predicted
  // Alternating INT32_MIN and INT32_MAX cannot be predicted either: every
  // residual is out of the range FLAC allows (RFC 9639, 9.2.7.3).
  for (Sample& s : v) s.tUs = 1;
  EXPECT_EQ(roundTrip(v), 0u);
  // Constant extremes are coded: the warm-up value holds them whole.
  for (Sample& s : v) {
    s.seq = UINT32_MAX;
    s.steps = INT32_MIN;
    s.angleMdeg = INT32_MAX;
  }
  EXPECT_GT(roundTrip(v, 77, 0), 0u);
}

TEST(SampleCodec, MalformedInputIsRefused) {
  const std::vector<Sample> v = realistic(100, 5);
  std::vector<uint8_t> buf(4096);
  const size_t len = safecracker::encodeSampleBlock(
      1, v.data(), v.size(), 4096, codecWork, buf.data(), buf.size());
  ASSERT_GT(len, 0u);
  std::vector<Sample> out(safecracker::kSampleBlockMax);
  uint32_t first = 0;
  size_t n = 0;
  // Cut short anywhere: refused, never a read past the end.
  for (size_t cut = 0; cut < len - 1; ++cut) {
    EXPECT_FALSE(safecracker::decodeSampleBlock(
        buf.data(), cut, first, out.data(), out.size(), n, codecWork))
        << cut;
  }
  // A count larger than the caller's room.
  EXPECT_FALSE(safecracker::decodeSampleBlock(buf.data(), len, first,
                                              out.data(), 10, n, codecWork));
}

TEST(SampleCodec, ABlockThatDoesNotFitIsRefused) {
  const std::vector<Sample> v = realistic(safecracker::kSampleBlockMax, 2);
  std::vector<uint8_t> buf(40);
  EXPECT_EQ(safecracker::encodeSampleBlock(1, v.data(), v.size(), 4096,
                                           codecWork, buf.data(), buf.size()),
            0u);
}

// ------------------------------------------------------------ full flash

namespace {

// A robot with `capacity` bytes of flash and old runs already stored.
struct Flash {
  Power power;
  MemFs fs{power};
  CutRingStore ringMem{
      power, safecracker::kRingBase + kRingSlots* safecracker::kSlotBytes};
  std::unique_ptr<Robot> r;
  explicit Flash(size_t capacity) {
    fs.capacity = capacity;
    r = std::make_unique<Robot>(power, fs, ringMem, 64 * 1024);
    safecracker::RecoveryReport rep{};
    EXPECT_EQ(r->ring.open(rep), Status::Ok);
    Checkpoint cp{};
    CheckpointReport crep{};
    r->cps.load(cp, crep);
  }
  void oldRun(uint32_t id, size_t bytes, bool copied) {
    char p[safecracker::kRunPathBytes];
    if (copied) {
      safecracker::copiedRunPath(id, p, sizeof p);
    } else {
      safecracker::runPath(id, p, sizeof p);
    }
    fs.files[p] = std::vector<uint8_t>(bytes, static_cast<uint8_t>(id));
  }
  bool has(const char* p) const { return fs.files.count(p) != 0; }
  std::string path(uint32_t id, bool copied) const {
    char p[safecracker::kRunPathBytes];
    if (copied) {
      safecracker::copiedRunPath(id, p, sizeof p);
    } else {
      safecracker::runPath(id, p, sizeof p);
    }
    return p;
  }
};

}  // namespace

TEST(FullFlash, ListsOnlyRunFiles) {
  Flash x(1 << 20);
  x.oldRun(3, 10, false);
  x.oldRun(0xABCDEF01, 20, true);
  x.fs.files["/ckpt0.bin"] = std::vector<uint8_t>(5);
  x.fs.files["/run_0000000G.scr"] = std::vector<uint8_t>(5);
  x.fs.files["/run_00000001.txt"] = std::vector<uint8_t>(5);
  safecracker::RunEntry runs[8];
  size_t n = 0;
  ASSERT_EQ(x.r->store.listRuns(runs, 8, n), Status::Ok);
  ASSERT_EQ(n, 2u);
  std::map<uint32_t, safecracker::RunEntry> by;
  for (size_t i = 0; i < n; ++i) by[runs[i].runId] = runs[i];
  EXPECT_FALSE(by.at(3).copied);
  EXPECT_EQ(by.at(3).bytes, 10u);
  EXPECT_TRUE(by.at(0xABCDEF01).copied);
  EXPECT_EQ(x.r->store.listRuns(runs, 1, n), Status::Full);
  EXPECT_EQ(n, 1u);
}

TEST(FullFlash, RunIdsGoUpWithoutAClock) {
  Flash x(1 << 20);
  EXPECT_EQ(x.r->store.nextRunId(0), 1u);
  EXPECT_EQ(x.r->store.nextRunId(41), 42u);  // the checkpoint's run
  x.oldRun(7, 10, true);
  x.oldRun(5, 10, false);
  EXPECT_EQ(x.r->store.nextRunId(0), 8u);
}

TEST(FullFlash, ACopyIsMarkedOnlyWhenItsCrcMatches) {
  Flash x(1 << 20);
  ASSERT_EQ(x.r->store.openRun(9, kInfo, 4), Status::Ok);
  Checkpoint cp{};
  cp.status = RunStatus::Ended;
  ASSERT_EQ(x.r->store.commit(cp), Status::Ok);
  uint32_t bytes = 0, crc = 0;
  ASSERT_EQ(x.r->store.fileCrc(9, bytes, crc), Status::Ok);
  const std::vector<uint8_t>& f = x.fs.files[x.path(9, false)];
  EXPECT_EQ(bytes, f.size());
  EXPECT_EQ(crc, safecracker::crc32(f.data(), f.size()));
  // Still open: the robot may write to it.
  EXPECT_EQ(x.r->store.markCopied(9, bytes, crc), Status::Refused);
  x.r->store.closeRun();
  EXPECT_EQ(x.r->store.markCopied(9, bytes, crc ^ 1), Status::Invalid);
  EXPECT_EQ(x.r->store.markCopied(9, bytes + 1, crc), Status::Invalid);
  EXPECT_TRUE(x.has(x.path(9, false).c_str()));
  ASSERT_EQ(x.r->stepper.enable(), Status::Ok);
  ASSERT_EQ(x.r->stepper.runForward(), Status::Ok);
  EXPECT_EQ(x.r->store.markCopied(9, bytes, crc), Status::Refused);
  x.r->stepper.forceStop();
  EXPECT_EQ(x.r->store.markCopied(9, bytes, crc), Status::Ok);
  EXPECT_FALSE(x.has(x.path(9, false).c_str()));
  EXPECT_TRUE(x.has(x.path(9, true).c_str()));
  EXPECT_EQ(x.r->store.markCopied(9, bytes, crc), Status::NotReady);
  EXPECT_EQ(x.r->store.markCopied(10, bytes, crc), Status::NotReady);
}

TEST(FullFlash, MakeRoomDeletesCopiedRunsOldestFirst) {
  const size_t kRun = 100 * 1024;
  Flash x(safecracker::kFlashMarginBytes + 5 * kRun);
  x.oldRun(4, kRun, true);
  x.oldRun(2, kRun, true);
  x.oldRun(1, kRun, false);  // not copied: never deleted
  x.oldRun(3, kRun, true);
  x.oldRun(6, kRun, true);  // kept: the run named
  uint32_t deleted = 0;
  // Two runs' room: runs 2 and 3 go, the oldest copied ones.
  ASSERT_EQ(x.r->store.makeRoom(2 * kRun, 6, deleted), Status::Ok);
  EXPECT_EQ(deleted, 2u);
  EXPECT_FALSE(x.has(x.path(2, true).c_str()));
  EXPECT_FALSE(x.has(x.path(3, true).c_str()));
  EXPECT_TRUE(x.has(x.path(4, true).c_str()));
  EXPECT_TRUE(x.has(x.path(1, false).c_str()));
  EXPECT_TRUE(x.has(x.path(6, true).c_str()));
  // Enough room already: nothing deleted.
  ASSERT_EQ(x.r->store.makeRoom(kRun, 6, deleted), Status::Ok);
  EXPECT_EQ(deleted, 0u);
  // More than the copied runs can free: run 4 goes, then Full.
  EXPECT_EQ(x.r->store.makeRoom(4 * kRun, 6, deleted), Status::Full);
  EXPECT_EQ(deleted, 1u);
  EXPECT_TRUE(x.has(x.path(1, false).c_str()));
  EXPECT_TRUE(x.has(x.path(6, true).c_str()));
}

// Room that needs every stored run deleted: the room is looked at once more
// after the last file went.
TEST(FullFlash, MakeRoomMayDeleteEveryCopiedRun) {
  const size_t kRun = 100 * 1024;
  Flash x(safecracker::kFlashMarginBytes + 3 * kRun);
  x.oldRun(1, kRun, true);
  x.oldRun(2, kRun, true);
  x.oldRun(3, kRun, true);
  uint32_t deleted = 0;
  ASSERT_EQ(x.r->store.makeRoom(3 * kRun, 0, deleted), Status::Ok);
  EXPECT_EQ(deleted, 3u);
  Flash one(safecracker::kFlashMarginBytes + kRun);
  one.oldRun(9, kRun, true);
  ASSERT_EQ(one.r->store.makeRoom(kRun, 0, deleted), Status::Ok);
  EXPECT_EQ(deleted, 1u);
}

// A save in a run that outgrows the flash deletes copied runs, and holds
// (Full) only when none is left; the ring keeps the records meanwhile.
TEST(FullFlash, ASaveMakesRoomOrHoldsWithTheRecordsKept) {
  const size_t kRun = 40 * 1024;
  Flash x(safecracker::kFlashMarginBytes + 2 * kRun + 2048);
  x.oldRun(1, kRun, true);
  x.oldRun(2, kRun, false);
  ASSERT_EQ(x.r->store.openRun(3, kInfo, 4), Status::Ok);
  Taken t;
  for (int i = 0; i < 40; ++i) ASSERT_TRUE(appendSample(*x.r, t));
  Checkpoint cp{};
  cp.status = RunStatus::InProgress;
  ASSERT_EQ(x.r->store.commit(cp), Status::Ok);  // run 1 deleted
  EXPECT_FALSE(x.has(x.path(1, true).c_str()));
  EXPECT_TRUE(x.has(x.path(2, false).c_str()));
  // Fill the flash: nothing copied is left to delete.
  x.fs.capacity =
      x.fs.capacity - x.fs.freeBytes() + safecracker::kFlashMarginBytes + 10;
  for (int i = 0; i < 40; ++i) ASSERT_TRUE(appendSample(*x.r, t));
  const uint32_t unsaved = x.r->ring.unsavedCount();
  EXPECT_EQ(x.r->store.commit(cp), Status::Full);
  EXPECT_EQ(x.r->ring.unsavedCount(), unsaved);
  // The laptop copies run 2; the next save deletes it and goes on.
  uint32_t bytes = 0, crc = 0;
  ASSERT_EQ(x.r->store.fileCrc(2, bytes, crc), Status::Ok);
  ASSERT_EQ(x.r->store.markCopied(2, bytes, crc), Status::Ok);
  ASSERT_EQ(x.r->store.commit(cp), Status::Ok);
  EXPECT_FALSE(x.has(x.path(2, true).c_str()));
  EXPECT_EQ(x.r->ring.unsavedCount(), 0u);
  const ParsedRun run = parseRun(x.fs.files[x.path(3, false)]);
  EXPECT_EQ(run.records.size(), t.records.size());
  EXPECT_EQ(run.dupes, 0);
}

// A power cut during the mark or a delete leaves each run under one name.
TEST(FullFlash, ACutDuringMarkOrDeleteLeavesOneName) {
  for (size_t cut = 0; cut < 4; ++cut) {
    Flash x(1 << 20);
    x.oldRun(5, 1000, false);
    x.oldRun(4, 1000, true);
    uint32_t bytes = 0, crc = 0;
    ASSERT_EQ(x.r->store.fileCrc(5, bytes, crc), Status::Ok);
    x.power.budget = cut;
    (void)x.r->store.markCopied(5, bytes, crc);
    uint32_t deleted = 0;
    (void)x.r->store.makeRoom(1 << 20, 5, deleted);  // run 4 may go
    x.power.restart();
    EXPECT_NE(x.has(x.path(5, false).c_str()), x.has(x.path(5, true).c_str()))
        << cut;
    EXPECT_LE(x.fs.files.size(), 2u);
  }
}
