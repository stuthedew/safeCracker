// Run storage: the CRC, the checkpoint record and its two copies, and power
// cuts at every byte of a save (docs/firmware/run-storage.md).
#include <gtest/gtest.h>
#include <string.h>

#include <random>
#include <string>
#include <vector>

#include "safecracker/checkpoint.h"
#include "safecracker/crc32.h"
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

}  // namespace
