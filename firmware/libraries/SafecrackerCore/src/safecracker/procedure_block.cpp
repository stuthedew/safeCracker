// The procedure's part of the checkpoint: Procedure::save(), accepts() and
// restore(). Layout and rules: docs/firmware/dialing-procedure.md, "What a
// checkpoint must hold".
//
// The block is stored data. Nothing read from it is asserted: accepts()
// checks every value, and a block that fails is refused ("a copy that
// passes its CRC but holds an impossible value counts as damaged",
// docs/firmware/run-storage.md).
#include "safecracker/assert.h"
#include "safecracker/procedure.h"

namespace safecracker {

namespace {

// The phases as the block stores them. Procedure::save() checks that they
// are the values of Procedure::Phase.
constexpr uint8_t kPhTrials = 0;
constexpr uint8_t kPhContactRegion = 1;
constexpr uint8_t kPhWheelCount = 2;
constexpr uint8_t kPhMapping = 3;
constexpr uint8_t kPhNarrowing = 4;
constexpr uint8_t kPhWheelId = 5;
constexpr uint8_t kPhLastNumber = 6;
constexpr uint8_t kPhDone = 7;

constexpr uint8_t kFlagOpened = 1;
constexpr uint8_t kFlagRegionKnown = 2;
constexpr uint8_t kFlagGateKnown = 4;
constexpr uint8_t kFlagRedo = 8;
constexpr uint8_t kFlagsAll = 15;

// No dial has more graduations than the setting `grad` allows (settings.cpp).
constexpr int32_t kBlockMnumEnd = 1000 * 1000;

class Writer {
 public:
  explicit Writer(uint8_t* out) : out_(out) {}
  void u8(uint8_t v) { out_[n_++] = v; }
  void i32(int32_t v) {
    const uint32_t u = static_cast<uint32_t>(v);
    for (int i = 0; i < 4; ++i) {
      out_[n_++] = static_cast<uint8_t>(u >> (8 * i));
    }
  }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      out_[n_++] = static_cast<uint8_t>(v >> (8 * i));
    }
  }
  size_t size() const { return n_; }

 private:
  uint8_t* out_;
  size_t n_ = 0;
};

class Reader {
 public:
  explicit Reader(const uint8_t* in) : in_(in) {}
  uint8_t u8() { return in_[n_++]; }
  int32_t i32() {
    uint32_t u = 0;
    for (int i = 0; i < 4; ++i) {
      u |= static_cast<uint32_t>(in_[n_++]) << (8 * i);
    }
    return static_cast<int32_t>(u);
  }
  uint64_t u64() {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
      v |= static_cast<uint64_t>(in_[n_++]) << (8 * i);
    }
    return v;
  }
  size_t size() const { return n_; }

 private:
  const uint8_t* in_;
  size_t n_ = 0;
};

bool isFlag(uint8_t v) { return v <= 1; }
bool isNumber(int32_t mnum) { return mnum >= 0 && mnum < kBlockMnumEnd; }

bool areNumbers(const int32_t* v, int n) {
  bool ok = true;
  for (int i = 0; i < n; ++i) {
    ok = ok && isNumber(v[i]);
  }
  return ok;
}

}  // namespace

// The block's values, as save() writes them and accepts() reads them.
struct ProcedureSaved {
  uint8_t phase;
  uint8_t wheels;
  uint8_t flags;
  uint8_t hold;
  uint8_t trialIndex;
  uint8_t posIndex;
  uint8_t failedInRow;
  uint8_t idCount;
  uint64_t deferred;
  int32_t leftMnum;
  int32_t rightMnum;
  uint8_t isKnown[kMaxCombination];
  int32_t known[kMaxCombination];
  int32_t highWidth;
  int32_t spreadWidth;
  int32_t lowMnum;
  int32_t narrowMidMnum;
  int32_t gateMnum;
  int32_t gateWidth;
  int32_t mapWidth[kMapPositions];
  int32_t narrowWidth[kNarrowPositions];
  uint8_t idWheel[kMaxWheels];
  uint8_t idTested[kMaxWheels];
  int32_t idWidth[kMaxWheels];
  int32_t testMnum;
  int32_t otherMnum;
  uint8_t measuredWheels;
  uint8_t countPickFound[kMaxWheels];
  int32_t countParkMnum;
  int32_t countUnm[kCountTurns];
  int32_t countPickMnum[kMaxWheels];
  uint8_t trialCount;
  uint8_t trialLen[kMaxTrials];
  int32_t trials[kMaxTrials][kMaxCombination];
};

namespace {

void writeCountAndTrials(const ProcedureSaved& v, Writer& w) {
  w.u8(v.measuredWheels);
  for (int i = 0; i < kMaxWheels; ++i) {
    w.u8(v.countPickFound[i]);
  }
  w.i32(v.countParkMnum);
  for (int i = 0; i < kCountTurns; ++i) {
    w.i32(v.countUnm[i]);
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    w.i32(v.countPickMnum[i]);
  }
  w.u8(v.trialCount);
  for (int t = 0; t < kMaxTrials; ++t) {
    w.u8(v.trialLen[t]);
  }
  for (int t = 0; t < kMaxTrials; ++t) {
    for (int i = 0; i < kMaxCombination; ++i) {
      w.i32(v.trials[t][i]);
    }
  }
}

void write(const ProcedureSaved& v, Writer& w) {
  w.u8(v.phase);
  w.u8(v.wheels);
  w.u8(v.flags);
  w.u8(v.hold);
  w.u8(v.trialIndex);
  w.u8(v.posIndex);
  w.u8(v.failedInRow);
  w.u8(v.idCount);
  w.u64(v.deferred);
  w.i32(v.leftMnum);
  w.i32(v.rightMnum);
  for (int i = 0; i < kMaxCombination; ++i) {
    w.u8(v.isKnown[i]);
  }
  for (int i = 0; i < kMaxCombination; ++i) {
    w.i32(v.known[i]);
  }
  w.i32(v.highWidth);
  w.i32(v.spreadWidth);
  w.i32(v.lowMnum);
  w.i32(v.narrowMidMnum);
  w.i32(v.gateMnum);
  w.i32(v.gateWidth);
  for (int i = 0; i < kMapPositions; ++i) {
    w.i32(v.mapWidth[i]);
  }
  for (int i = 0; i < kNarrowPositions; ++i) {
    w.i32(v.narrowWidth[i]);
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    w.u8(v.idWheel[i]);
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    w.u8(v.idTested[i]);
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    w.i32(v.idWidth[i]);
  }
  w.i32(v.testMnum);
  w.i32(v.otherMnum);
  writeCountAndTrials(v, w);
}

void readGraphs(ProcedureSaved& v, Reader& r) {
  v.highWidth = r.i32();
  v.spreadWidth = r.i32();
  v.lowMnum = r.i32();
  v.narrowMidMnum = r.i32();
  v.gateMnum = r.i32();
  v.gateWidth = r.i32();
  for (int i = 0; i < kMapPositions; ++i) {
    v.mapWidth[i] = r.i32();
  }
  for (int i = 0; i < kNarrowPositions; ++i) {
    v.narrowWidth[i] = r.i32();
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    v.idWheel[i] = r.u8();
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    v.idTested[i] = r.u8();
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    v.idWidth[i] = r.i32();
  }
  v.testMnum = r.i32();
  v.otherMnum = r.i32();
}

void read(ProcedureSaved& v, Reader& r) {
  v.phase = r.u8();
  v.wheels = r.u8();
  v.flags = r.u8();
  v.hold = r.u8();
  v.trialIndex = r.u8();
  v.posIndex = r.u8();
  v.failedInRow = r.u8();
  v.idCount = r.u8();
  v.deferred = r.u64();
  v.leftMnum = r.i32();
  v.rightMnum = r.i32();
  for (int i = 0; i < kMaxCombination; ++i) {
    v.isKnown[i] = r.u8();
  }
  for (int i = 0; i < kMaxCombination; ++i) {
    v.known[i] = r.i32();
  }
  readGraphs(v, r);
  v.measuredWheels = r.u8();
  for (int i = 0; i < kMaxWheels; ++i) {
    v.countPickFound[i] = r.u8();
  }
  v.countParkMnum = r.i32();
  for (int i = 0; i < kCountTurns; ++i) {
    v.countUnm[i] = r.i32();
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    v.countPickMnum[i] = r.i32();
  }
  v.trialCount = r.u8();
  for (int t = 0; t < kMaxTrials; ++t) {
    v.trialLen[t] = r.u8();
  }
  for (int t = 0; t < kMaxTrials; ++t) {
    for (int i = 0; i < kMaxCombination; ++i) {
      v.trials[t][i] = r.i32();
    }
  }
}

bool readsPositions(uint8_t phase) {
  return phase == kPhMapping || phase == kPhNarrowing || phase == kPhWheelId;
}

int positionsIn(const ProcedureSaved& v) {
  if (v.phase == kPhMapping) {
    return kMapPositions;
  }
  if (v.phase == kPhNarrowing) {
    return kNarrowPositions;
  }
  return v.phase == kPhWheelId ? v.idCount : 1;
}

// The list of trial combinations, and the place in it or in the 40 trials
// of the last number.
bool trialsValid(const ProcedureSaved& v) {
  bool ok = v.trialCount <= kMaxTrials;
  for (int t = 0; ok && t < v.trialCount; ++t) {
    ok = v.trialLen[t] >= kMinWheels && v.trialLen[t] <= kMaxCombination &&
         areNumbers(v.trials[t], v.trialLen[t]);
  }
  if (v.phase == kPhTrials) {
    // A run enters this phase only with a list, and the list has one
    // number for each wheel of the lock profile (Procedure::startRefusal).
    ok = ok && v.trialIndex < v.trialCount &&
         v.trialLen[v.trialIndex] == v.wheels;
  }
  if (v.phase == kPhLastNumber) {
    ok = ok && v.trialIndex < kLastNumberTrials;
  }
  return ok;
}

// The numbers found so far. A Mapping needs two wheels still unknown, and
// the last number is searched with exactly one.
bool knownValid(const ProcedureSaved& v) {
  bool ok = true;
  int unknown = 0;
  for (int i = 0; i < kMaxCombination; ++i) {
    ok = ok && isFlag(v.isKnown[i]) && isNumber(v.known[i]);
    ok = ok && (i < v.wheels || v.isKnown[i] == 0);
    unknown += i < v.wheels && v.isKnown[i] == 0 ? 1 : 0;
  }
  if (readsPositions(v.phase)) {
    ok = ok && unknown >= 2;
  }
  if (v.phase == kPhLastNumber) {
    ok = ok && unknown == 1;
  }
  return ok;
}

// The position in the phase and the positions Defer has left out.
bool positionsValid(const ProcedureSaved& v) {
  const bool redo = (v.flags & kFlagRedo) != 0;
  const int count = positionsIn(v);
  bool ok = v.failedInRow <= kDeferInRow;
  if (!readsPositions(v.phase)) {
    return ok && v.deferred == 0 && !redo &&
           (v.phase != kPhContactRegion || v.posIndex == 0);
  }
  ok = ok && v.posIndex < count;
  ok = ok && (count >= 64 || (v.deferred >> count) == 0);
  if (!ok) {
    return false;
  }
  if (redo) {
    // The position being read again is the lowest one still deferred.
    const uint64_t below = (uint64_t{1} << v.posIndex) - 1;
    return ((v.deferred >> v.posIndex) & 1u) != 0 && (v.deferred & below) == 0;
  }
  // Deferred positions lie before the one that is due.
  return (v.deferred >> v.posIndex) == 0;
}

// The graphs and the tests of Wheel identification.
bool graphsValid(const ProcedureSaved& v) {
  bool ok = isNumber(v.highWidth) && isNumber(v.spreadWidth) &&
            isNumber(v.lowMnum) && isNumber(v.narrowMidMnum) &&
            isNumber(v.gateMnum) && isNumber(v.gateWidth) &&
            isNumber(v.testMnum) && isNumber(v.otherMnum) &&
            areNumbers(v.mapWidth, kMapPositions) &&
            areNumbers(v.narrowWidth, kNarrowPositions) &&
            areNumbers(v.idWidth, kMaxWheels) && v.idCount <= kMaxWheels;
  for (int i = 0; i < kMaxWheels; ++i) {
    ok = ok && isFlag(v.idTested[i]) && v.idWheel[i] < kMaxWheels;
  }
  if (!ok || v.phase != kPhWheelId) {
    return ok;
  }
  // The tests in hand: one for each wheel whose number is not known, wheel
  // 1 first (Procedure::chooseTestNumbers).
  ok = (v.flags & kFlagGateKnown) != 0 && v.idCount >= 2;
  int next = 0;
  for (int i = 0; i < kMaxWheels; ++i) {
    const bool tested = i < v.wheels && v.isKnown[i] == 0;
    ok = ok && (v.idTested[i] != 0) == tested;
    if (tested) {
      ok = ok && next < v.idCount && v.idWheel[next] == i;
      ++next;
    }
  }
  return ok && next == v.idCount;
}

bool countValid(const ProcedureSaved& v) {
  bool ok =
      (v.measuredWheels == 0 ||
       (v.measuredWheels >= kMinWheels && v.measuredWheels <= kMaxWheels)) &&
      isNumber(v.countParkMnum) && areNumbers(v.countPickMnum, kMaxWheels);
  for (int i = 0; i < kMaxWheels; ++i) {
    ok = ok && isFlag(v.countPickFound[i]);
  }
  return ok;
}

// A hold belongs to the place in the run where the procedure asks for it.
bool holdValid(const ProcedureSaved& v) {
  switch (v.hold) {
    case kProcedureHoldNone:
      return true;
    case kProcedureHoldReadingRejected:
      return v.phase == kPhContactRegion || readsPositions(v.phase);
    case kProcedureHoldNoLowPoint:
      return v.phase == kPhMapping && v.posIndex == 0;
    case kProcedureHoldWheelUnclear:
      return v.phase == kPhWheelId && v.posIndex == 0;
    case kProcedureHoldWheelCount:
      // Asked for right after the count, with the next phase entered.
      return v.measuredWheels >= kMinWheels &&
             ((v.phase == kPhMapping && v.posIndex == 0) ||
              (v.phase == kPhLastNumber && v.trialIndex == 0));
    default:
      return false;
  }
}

bool valid(const ProcedureSaved& v) {
  const bool regionKnown = (v.flags & kFlagRegionKnown) != 0;
  bool ok = v.phase <= kPhDone && v.wheels >= kMinWheels &&
            v.wheels <= kMaxWheels && v.flags <= kFlagsAll;
  ok = ok && isNumber(v.leftMnum) && isNumber(v.rightMnum);
  // Every phase after the contact region works from its contact points.
  ok = ok && (regionKnown || v.phase <= kPhContactRegion || v.phase == kPhDone);
  return ok && trialsValid(v) && knownValid(v) && positionsValid(v) &&
         graphsValid(v) && countValid(v) && holdValid(v);
}

bool parse(const ProcedureBlock& b, ProcedureSaved& v) {
  if (b.version != kProcedureBlockVersion || b.len != kProcedureBlockBytes) {
    return false;
  }
  Reader r(b.bytes);
  read(v, r);
  SAFECRACKER_ASSERT(r.size() == kProcedureBlockBytes);
  return valid(v);
}

}  // namespace

void Procedure::capture(ProcedureSaved& v) const {
  v = ProcedureSaved{};
  v.phase = static_cast<uint8_t>(phase_);
  v.wheels = static_cast<uint8_t>(wheels_);
  v.flags = static_cast<uint8_t>((opened_ ? kFlagOpened : 0) |
                                 (regionKnown_ ? kFlagRegionKnown : 0) |
                                 (gateKnown_ ? kFlagGateKnown : 0));
  v.hold = holdCode();
  v.trialIndex = static_cast<uint8_t>(trialIndex_);
  v.posIndex = static_cast<uint8_t>(posIndex_);
  v.idCount = static_cast<uint8_t>(idCount_);
  // Defer's state means something only in a phase that can defer. Left
  // over from an earlier phase or run, it is not stored.
  if (readsPositions(v.phase)) {
    v.failedInRow = static_cast<uint8_t>(failedInRow_);
    v.deferred = deferred_;
    v.flags = static_cast<uint8_t>(v.flags | (redo_ ? kFlagRedo : 0));
  }
  v.leftMnum = leftMnum_;
  v.rightMnum = rightMnum_;
  v.highWidth = highWidth_;
  v.spreadWidth = spreadWidth_;
  v.lowMnum = lowMnum_;
  v.narrowMidMnum = narrowMidMnum_;
  v.gateMnum = gateMnum_;
  v.gateWidth = gateWidth_;
  v.testMnum = testMnum_;
  v.otherMnum = otherMnum_;
  v.measuredWheels = static_cast<uint8_t>(measuredWheels_);
  v.countParkMnum = countParkMnum_;
  v.trialCount = static_cast<uint8_t>(trialCount_);
  for (int i = 0; i < kMaxCombination; ++i) {
    v.isKnown[i] = isKnown_[i] ? 1 : 0;
    v.known[i] = isKnown_[i] ? known_[i] : 0;
  }
  for (int i = 0; i < kMapPositions; ++i) {
    v.mapWidth[i] = mapWidth_[i];
  }
  for (int i = 0; i < kNarrowPositions; ++i) {
    v.narrowWidth[i] = narrowWidth_[i];
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    v.idWheel[i] = static_cast<uint8_t>(idWheel_[i]);
    v.idTested[i] = idTested_[i] ? 1 : 0;
    v.idWidth[i] = idWidth_[i];
    v.countPickFound[i] = countPickFound_[i] ? 1 : 0;
    v.countPickMnum[i] = countPickMnum_[i];
  }
  for (int i = 0; i < kCountTurns; ++i) {
    v.countUnm[i] = countUnm_[i];
  }
  for (int t = 0; t < trialCount_; ++t) {
    v.trialLen[t] = static_cast<uint8_t>(trialLen_[t]);
    for (int i = 0; i < trialLen_[t]; ++i) {
      v.trials[t][i] = trials_[t][i];
    }
  }
}

void Procedure::apply(const ProcedureSaved& v) {
  phase_ = static_cast<Phase>(v.phase);
  wheels_ = v.wheels;
  opened_ = (v.flags & kFlagOpened) != 0;
  regionKnown_ = (v.flags & kFlagRegionKnown) != 0;
  gateKnown_ = (v.flags & kFlagGateKnown) != 0;
  redo_ = (v.flags & kFlagRedo) != 0;
  setHold(v.hold);
  trialIndex_ = v.trialIndex;
  posIndex_ = v.posIndex;
  failedInRow_ = v.failedInRow;
  idCount_ = v.idCount;
  deferred_ = v.deferred;
  leftMnum_ = v.leftMnum;
  rightMnum_ = v.rightMnum;
  highWidth_ = v.highWidth;
  spreadWidth_ = v.spreadWidth;
  lowMnum_ = v.lowMnum;
  narrowMidMnum_ = v.narrowMidMnum;
  gateMnum_ = v.gateMnum;
  gateWidth_ = v.gateWidth;
  testMnum_ = v.testMnum;
  otherMnum_ = v.otherMnum;
  measuredWheels_ = v.measuredWheels;
  countParkMnum_ = v.countParkMnum;
  trialCount_ = v.trialCount;
  for (int i = 0; i < kMaxCombination; ++i) {
    isKnown_[i] = v.isKnown[i] != 0;
    known_[i] = v.known[i];
  }
  for (int i = 0; i < kMapPositions; ++i) {
    mapWidth_[i] = v.mapWidth[i];
  }
  for (int i = 0; i < kNarrowPositions; ++i) {
    narrowWidth_[i] = v.narrowWidth[i];
  }
  for (int i = 0; i < kMaxWheels; ++i) {
    idWheel_[i] = v.idWheel[i];
    idTested_[i] = v.idTested[i] != 0;
    idWidth_[i] = v.idWidth[i];
    countPickFound_[i] = v.countPickFound[i] != 0;
    countPickMnum_[i] = v.countPickMnum[i];
  }
  for (int i = 0; i < kCountTurns; ++i) {
    countUnm_[i] = v.countUnm[i];
  }
  for (int t = 0; t < kMaxTrials; ++t) {
    trialLen_[t] = static_cast<int8_t>(v.trialLen[t]);
    for (int i = 0; i < kMaxCombination; ++i) {
      trials_[t][i] = v.trials[t][i];
    }
  }
}

void Procedure::save(ProcedureBlock& b) const {
  static_assert(
      static_cast<uint8_t>(Phase::Trials) == kPhTrials &&
          static_cast<uint8_t>(Phase::ContactRegion) == kPhContactRegion &&
          static_cast<uint8_t>(Phase::WheelCount) == kPhWheelCount &&
          static_cast<uint8_t>(Phase::Mapping) == kPhMapping &&
          static_cast<uint8_t>(Phase::Narrowing) == kPhNarrowing &&
          static_cast<uint8_t>(Phase::WheelId) == kPhWheelId &&
          static_cast<uint8_t>(Phase::LastNumber) == kPhLastNumber &&
          static_cast<uint8_t>(Phase::Done) == kPhDone,
      "the block stores the phase by these values");
  ProcedureSaved v;
  capture(v);
  b = ProcedureBlock{};
  Writer w(b.bytes);
  write(v, w);
  SAFECRACKER_ASSERT(w.size() == kProcedureBlockBytes);
  b.version = kProcedureBlockVersion;
  b.len = static_cast<uint16_t>(w.size());
}

bool Procedure::accepts(const ProcedureBlock& b) const {
  ProcedureSaved v;
  return parse(b, v);
}

// Every dial number of the block lies on the dial of the settings in force.
// accepts() cannot check that: the run's settings go back after it
// (docs/firmware/run-storage.md, the resume checks 10 and 11).
bool Procedure::fitsDial(const ProcedureSaved& v) const {
  const int32_t full = settings_.get(Key::Graduations) * 1000;
  bool ok = v.leftMnum < full && v.rightMnum < full && v.lowMnum < full &&
            v.narrowMidMnum < full && v.gateMnum < full && v.testMnum < full &&
            v.otherMnum < full && v.countParkMnum < full;
  for (int i = 0; i < kMaxCombination; ++i) {
    ok = ok && v.known[i] < full && v.countPickMnum[i] < full;
  }
  for (int t = 0; t < v.trialCount; ++t) {
    for (int i = 0; i < v.trialLen[t]; ++i) {
      ok = ok && v.trials[t][i] < full;
    }
  }
  return ok;
}

bool Procedure::restore(const ProcedureBlock& b) {
  ProcedureSaved v;
  if (!parse(b, v) || !fitsDial(v)) {
    return false;
  }
  apply(v);
  // What the block leaves out starts as after a hold: no contact point to
  // start a reading before, and no earlier slope.
  expectKnown_[0] = false;
  expectKnown_[1] = false;
  slopeRef_[0] = 0;
  slopeRef_[1] = 0;
  // The dial slip check takes its reference again: a restored run follows a
  // restart or a stop, after which the dial position may have been set
  // again, by eye, a little apart from where it was.
  slip_.reset();
  if (phase_ == Phase::Trials || phase_ == Phase::LastNumber) {
    beginTrial();
  } else if (atPositions()) {
    beginPosition();
  } else {
    countStep_ = CountStep::Park;
  }
  return true;
}

}  // namespace safecracker
