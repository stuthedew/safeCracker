#include "safecracker/procedure.h"

#include "safecracker/assert.h"
#include "safecracker/sampler.h"
#include "safecracker/wheel_id.h"

namespace safecracker {

namespace {

int32_t median(const int32_t* v, int n) {
  SAFECRACKER_ASSERT(v != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  int32_t sorted[kMaxReadings];
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j > 0 && sorted[j - 1] > v[i]) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v[i];
  }
  if (n % 2 == 1) {
    return sorted[n / 2];
  }
  return static_cast<int32_t>(
      (static_cast<int64_t>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2);
}

ProcStep goTo(const DialMove& m) {
  ProcStep st{};
  st.kind = ProcStep::Kind::GoToNumber;
  st.mnum = m.mnum;
  st.dir = m.dir;
  st.turns = m.turns;
  return st;
}

}  // namespace

Procedure::Procedure(const Settings& settings, Reporter& out,
                     const DialUnits& units, const TorqueLevels& torque)
    : settings_(settings), out_(out), units_(units), torque_(torque) {}

bool Procedure::addTrial(const int32_t* mnum, int count) {
  SAFECRACKER_ASSERT(mnum != nullptr);
  if (trialCount_ >= kMaxTrials || count < kMinWheels ||
      count > kMaxCombination) {
    return false;
  }
  for (int i = 0; i < count; ++i) {
    trials_[trialCount_][i] = mnum[i];
  }
  trialLen_[trialCount_] = static_cast<int8_t>(count);
  ++trialCount_;
  return true;
}

// What the settings table cannot check by itself: a value that depends on
// another setting. The reasons follow the state machine's: `over_limit:` and
// the setting's name for a speed above the maximum dial speed.
const char* Procedure::startRefusal() const {
  for (int t = 0; t < trialCount_; ++t) {
    const char* why = combinationRefusal(trials_[t], trialLen_[t]);
    if (why != nullptr) {
      return why;
    }
  }
  return settingsRefusal();
}

// One number for each wheel (Blaze 2004 p. 15), each on the dial.
const char* Procedure::combinationRefusal(const int32_t* mnum,
                                          int count) const {
  SAFECRACKER_ASSERT(mnum != nullptr);
  const int64_t full =
      static_cast<int64_t>(settings_.get(Key::Graduations)) * 1000;
  if (count != settings_.get(Key::Wheels)) {
    return "trial_wheels";
  }
  for (int i = 0; i < count; ++i) {
    if (mnum[i] < 0 || mnum[i] >= full) {
      return "trial_out_of_range";
    }
  }
  return nullptr;
}

const char* Procedure::settingsRefusal() const {
  const int32_t grad = settings_.get(Key::Graduations);
  // 0.001 number/s over the graduations is 0.001 rev/s.
  if (settings_.isSet(Key::FinalMnps) &&
      settings_.get(Key::FinalMnps) >
          static_cast<int64_t>(settings_.get(Key::MaxSpeedMrps)) * grad) {
    return "over_limit:fin_mnps";
  }
  const int32_t backoff = settings_.get(Key::ReadBackoffMdeg);
  if (backoff > 0 && backoff < kMinBackoffMdeg) {
    return "under_limit:rd_bo_mdeg";
  }
  // Each pair of the slope check is a range.
  const int32_t slopeHi = settings_.get(Key::ReadSlopeHi);
  if (slopeHi > 0 && settings_.get(Key::ReadSlopeLo) > slopeHi) {
    return "over_limit:rd_slope_lo";
  }
  if (settings_.isSet(Key::ReadSlopeMin) &&
      settings_.isSet(Key::ReadSlopeMax) &&
      settings_.get(Key::ReadSlopeMin) > settings_.get(Key::ReadSlopeMax)) {
    return "over_limit:rd_slope_min";
  }
  return nullptr;
}

// A trial combination and a position take one number for each wheel; the
// wheel count takes none.
const char* Procedure::cycleRefusal(Cycle c, const int32_t* mnum,
                                    int count) const {
  SAFECRACKER_ASSERT(c != Cycle::None);
  if (c == Cycle::WheelCount) {
    SAFECRACKER_ASSERT(count == 0);
  } else {
    const char* why = combinationRefusal(mnum, count);
    if (why != nullptr) {
      return why;
    }
  }
  return settingsRefusal();
}

// The hold being asked for, as the checkpoint stores it. The causes are
// compared by address (chooseCount), so only this file turns a stored code
// back into one.
uint8_t Procedure::holdCode() const {
  if (hold_ == kHoldReadingRejected) {
    return kProcedureHoldReadingRejected;
  }
  if (hold_ == kHoldNoLowPoint) {
    return kProcedureHoldNoLowPoint;
  }
  if (hold_ == kHoldWheelUnclear) {
    return kProcedureHoldWheelUnclear;
  }
  if (hold_ == kHoldWheelCount) {
    return kProcedureHoldWheelCount;
  }
  // A slip is not asked for again after a restore: the phase starts again
  // from its first position once the dial position is set (kHoldDialSlip).
  SAFECRACKER_ASSERT(hold_ == nullptr || hold_ == kHoldDialSlip);
  return kProcedureHoldNone;
}

void Procedure::setHold(uint8_t code) {
  SAFECRACKER_ASSERT(code <= kProcedureHoldWheelCount);
  hold_ = nullptr;
  if (code == kProcedureHoldReadingRejected) {
    hold_ = kHoldReadingRejected;
  } else if (code == kProcedureHoldNoLowPoint) {
    hold_ = kHoldNoLowPoint;
  } else if (code == kProcedureHoldWheelUnclear) {
    hold_ = kHoldWheelUnclear;
  } else if (code == kProcedureHoldWheelCount) {
    hold_ = kHoldWheelCount;
  }
}

DialSequence Procedure::sequence() const {
  return DialSequence(wheels_, settings_.get(Key::OpenUp) != 0 ? 1 : -1,
                      settings_.get(Key::Graduations) * 1000);
}

int32_t Procedure::middle(const DialSequence& seq) const {
  return seq.wrap(settings_.get(Key::CrMidMnum));
}

void Procedure::start() {
  resetRun();
  enter(trialCount_ > 0 ? Phase::Trials : Phase::ContactRegion);
}

// What a run or a Manual cycle starts from: nothing found yet.
void Procedure::resetRun() {
  cycle_ = Cycle::None;
  wheels_ = settings_.get(Key::Wheels);
  opened_ = false;
  hold_ = nullptr;
  regionKnown_ = false;
  gateKnown_ = false;
  expectKnown_[0] = false;
  expectKnown_[1] = false;
  slopeRef_[0] = 0;
  slopeRef_[1] = 0;
  slip_.reset();
  for (int i = 0; i < kMaxCombination; ++i) {
    isKnown_[i] = false;
  }
}

// A trial combination is phase 1 with a list of one, a position is the
// position of phase 2 with the wheels on the cycle's numbers, and the wheel
// count is phase 3. Each ends where its phase would go on to the next.
void Procedure::startCycle(Cycle c, const int32_t* mnum, int count) {
  SAFECRACKER_ASSERT(c != Cycle::None);
  SAFECRACKER_ASSERT(cycleRefusal(c, mnum, count) == nullptr);
  resetRun();
  cycle_ = c;
  for (int i = 0; i < count; ++i) {
    cycleMnum_[i] = mnum[i];
  }
  if (c == Cycle::Trial) {
    enter(Phase::Trials);
  } else if (c == Cycle::Position) {
    enter(Phase::ContactRegion);
  } else {
    enter(Phase::WheelCount);
  }
}

void Procedure::endCycle() {
  cycle_ = Cycle::None;
  phase_ = Phase::Done;
  hold_ = nullptr;
}

void Procedure::resume() {
  hold_ = nullptr;
  // Where the wheels stand after a stop in the middle of a move is not
  // known for sure. A combination is dialed again from its Reset, and the
  // wheel count parks the wheels again and starts its turns over.
  if (phase_ == Phase::Trials || phase_ == Phase::LastNumber) {
    trialStep_ = TrialStep::Dial;
    dialed_ = 0;
  } else if (phase_ == Phase::WheelCount) {
    countStep_ = CountStep::Park;
  } else if (atPositions()) {
    // The wheels are dialed again unless the dial was already in the
    // contact region, where no reading moves a wheel. The interrupted side
    // starts again from the middle of the region, with a locating reading
    // when the back-off is short: where the dial and the load stood during
    // the hold is not known. The readings the side already has are kept.
    if (posStep_ == PositionStep::Dial || posStep_ == PositionStep::Enter) {
      posStep_ = PositionStep::Dial;
      dialed_ = 0;
    } else {
      posStep_ = PositionStep::ToStart;
    }
    expectKnown_[0] = false;
    expectKnown_[1] = false;
    locating_ = backoffMdeg() > 0;
  }
}

bool Procedure::atPositions() const {
  return phase_ == Phase::ContactRegion || phase_ == Phase::Mapping ||
         phase_ == Phase::Narrowing || phase_ == Phase::WheelId;
}

int Procedure::positionsInPhase() const {
  if (phase_ == Phase::Mapping) {
    return kMapPositions;
  }
  if (phase_ == Phase::WheelId) {
    return idCount_;
  }
  return phase_ == Phase::Narrowing ? kNarrowPositions : 1;
}

void Procedure::enter(Phase p) {
  phase_ = p;
  if (p == Phase::Trials || p == Phase::LastNumber) {
    trialIndex_ = 0;
    beginTrial();
  } else if (atPositions()) {
    posIndex_ = 0;
    deferred_ = 0;
    failedInRow_ = 0;
    redo_ = false;
    beginPosition();
  } else if (p == Phase::WheelCount) {
    countStep_ = CountStep::Park;
  }
}

int Procedure::trialsInPhase() const {
  if (cycle_ == Cycle::Trial) {
    return 1;
  }
  return phase_ == Phase::Trials ? trialCount_ : kLastNumberTrials;
}

// Works out the moves of the trial combination `trialIndex_` of the phase.
void Procedure::beginTrial() {
  SAFECRACKER_ASSERT(phase_ == Phase::Trials || phase_ == Phase::LastNumber);
  SAFECRACKER_ASSERT(trialIndex_ >= 0 && trialIndex_ < trialsInPhase());
  const DialSequence seq = sequence();
  const int n = seq.wheels();
  for (int i = 0; i < n; ++i) {
    if (cycle_ == Cycle::Trial) {
      combo_[i] = cycleMnum_[i];
    } else if (phase_ == Phase::Trials) {
      combo_[i] = trials_[trialIndex_][i];
    } else if (isKnown_[i]) {
      combo_[i] = known_[i];
    } else {
      // Eightieths of a turn: the even ones in the first pass, the odd ones
      // in the second.
      const int pass = trialIndex_ / kLastNumberPass;
      const int at = 2 * (trialIndex_ % kLastNumberPass) + pass;
      combo_[i] = static_cast<int32_t>(static_cast<int64_t>(at) *
                                       seq.fullMnum() / kLastNumberTrials);
    }
  }
  seq.combination(combo_, moves_);
  int32_t start = 0;
  int32_t region = 0;
  int32_t zone = 0;
  watchZone(seq, start, region, zone);
  plan_ = seq.finalTurn(combo_[n - 1], start, region, zone);
  SAFECRACKER_ASSERT(plan_.rapid ? plan_.firstMnum == 0 && plan_.travelMnum != 0
                                 : plan_.firstMnum != 0);
  trialStep_ = TrialStep::Dial;
  dialed_ = 0;
  trialPeak_ = -1;
  trialBase_ = -1;
}

// Where the watched part of a Final turn starts, how far into it the
// contact region ends, and how long it is.
//  - It starts the watch margin before the contact region: no hard stop can
//    come earlier, because the bolt can only move once "the cam gate moves
//    under the lever nose" (Blaze 2004 pp. 9-10; dial speeds document,
//    stage 6).
//  - While the lock profile holds no opening stop position it is just under
//    one turn long, or ends fin_past_mnum past the contact region when that
//    is set (dialing-procedure.md, "Where the watch zone ends").
//  - With one, it ends the watch margin past that position. The margin on
//    this side has no source: it is the same length as on the other.
// Before phase 2 has measured the contact points, the contact region is the
// one the run settings give.
void Procedure::watchZone(const DialSequence& seq, int32_t& startMnum,
                          int32_t& regionMnum, int32_t& zoneMnum) const {
  const int64_t mid = settings_.get(Key::CrMidMnum);
  const int64_t span = settings_.get(Key::CrSpanMnum);
  const int32_t low = regionKnown_ ? leftMnum_ : seq.wrap(mid - span);
  const int32_t high = regionKnown_ ? rightMnum_ : seq.wrap(mid + span);
  // The side of the region the dial comes to first, and the other one.
  const int32_t first = seq.openDir() < 0 ? high : low;
  const int32_t second = seq.openDir() < 0 ? low : high;
  const int64_t margin = settings_.get(Key::FinalMarginMnum);
  startMnum = seq.wrap(first - seq.openDir() * margin);
  int64_t region = margin + seq.ahead(first, second);
  int64_t zone = margin;
  if (settings_.isSet(Key::OpenStopMnum)) {
    zone += seq.ahead(first, seq.wrap(settings_.get(Key::OpenStopMnum)));
    zone += margin;
  } else if (settings_.isSet(Key::FinalPastMnum)) {
    zone += seq.ahead(first, second);
    zone += settings_.get(Key::FinalPastMnum);
  } else {
    zone = seq.fullMnum();  // anywhere in the turn
  }
  // Less than one turn: "It will not be a full revolution" (S&G).
  if (zone >= seq.fullMnum()) {
    zone = seq.fullMnum() - 1;
  }
  zoneMnum = zone < 1 ? 1 : static_cast<int32_t>(zone);
  regionMnum = region > zoneMnum ? zoneMnum : static_cast<int32_t>(region);
}

ProcStep Procedure::trialStep() const {
  switch (trialStep_) {
    case TrialStep::Dial:
      SAFECRACKER_ASSERT(dialed_ >= 0 && dialed_ < wheels_);
      return goTo(moves_[dialed_]);
    case TrialStep::WatchLast:
      return watchStep(plan_.firstMnum);
    case TrialStep::ToZone:
      return goTo(plan_.toStart);
    case TrialStep::WatchZone:
      return watchStep(plan_.travelMnum);
  }
  SAFECRACKER_ASSERT(false);  // a value outside TrialStep
  return watchStep(0);
}

// A watched part of the Final turn. The watch speed is the measurement feed
// rate unless the lock profile sets one (dial speeds document, stage 6).
ProcStep Procedure::watchStep(int32_t travelMnum) const {
  ProcStep st{};
  st.kind = ProcStep::Kind::Watch;
  st.travelMnum = travelMnum;
  st.speedMnps = settings_.isSet(Key::FinalMnps) ? settings_.get(Key::FinalMnps)
                                                 : settings_.get(Key::FeedMnps);
  return st;
}

// The number under test at the position `posIndex_` of the phase.
//  - Phase 2: none. Every wheel is parked opposite the contact region.
//  - Mapping: fortieths of a turn from 0 (Blaze p. 28).
//  - Narrowing: hundredths of a turn, 5 either side of the low point.
//  - Wheel identification: the gate number. Only the wheel under test is
//    moved off it (beginPosition).
int32_t Procedure::positionMnum(const DialSequence& seq) const {
  const int32_t full = seq.fullMnum();
  if (phase_ == Phase::WheelId) {
    return gateMnum_;
  }
  if (phase_ == Phase::Mapping) {
    return static_cast<int32_t>(static_cast<int64_t>(posIndex_) * full /
                                kMapPositions);
  }
  if (phase_ == Phase::Narrowing) {
    return seq.wrap(narrowMidMnum_ +
                    static_cast<int64_t>(posIndex_ - kNarrowPositions / 2) *
                        (full / 100));
  }
  return seq.outOfTheWay(middle(seq));
}

// Works out where each wheel goes at the position `posIndex_` of the phase,
// and the moves that take them there.
//  - Every wheel whose number is not known yet goes on the number under
//    test; a known wheel stays on its gate: "we must park the known wheel at
//    its low point ... testing 0-38-0, 2.5-38-2.5, 5-38-5, and so on" (Blaze
//    p. 29).
//  - In a test combination of Wheel identification the wheel under test goes
//    on the test number instead: "we dial the low point on two of the
//    wheels but some number other than the low point on the wheel under
//    test" (Blaze pp. 28-29).
//  - A last wheel whose number lies within the travel of a reading would be
//    pushed by the reading. It goes opposite the contact region instead:
//    "the last wheel could simply be moved out of the way to a fixed position
//    before readings are taken" (Blaze p. 26).
//  - With every wheel on one number the move is a Reset against the opening
//    direction (Blaze p. 28: "rotating all wheels to the left four times,
//    stopping at the number under test"). Otherwise the numbers are dialed
//    as a combination, whose last number is also dialed against the opening
//    direction. Either way the turn into the contact region goes the opening
//    way for less than a turn and moves no wheel.
void Procedure::beginPosition() {
  SAFECRACKER_ASSERT(atPositions());
  SAFECRACKER_ASSERT(posIndex_ >= 0 && posIndex_ < positionsInPhase());
  const DialSequence seq = sequence();
  const int n = seq.wheels();
  const int32_t mid = middle(seq);
  const int32_t test = positionMnum(seq);
  bool same = true;
  for (int i = 0; i < n; ++i) {
    combo_[i] =
        isKnown_[i] && phase_ != Phase::ContactRegion ? known_[i] : test;
    if (cycle_ == Cycle::Position) {
      combo_[i] = cycleMnum_[i];
    }
  }
  if (phase_ == Phase::WheelId) {
    const int w = idWheel_[posIndex_];
    combo_[w] = testMnum_;
    if (w == n - 1 &&
        seq.readingDisturbs(testMnum_, mid, settings_.get(Key::CrSpanMnum))) {
      combo_[w] = otherMnum_;
    }
  }
  // A Manual position is read as a Mapping position is.
  if ((phase_ != Phase::ContactRegion || cycle_ == Cycle::Position) &&
      seq.readingDisturbs(combo_[n - 1], mid, settings_.get(Key::CrSpanMnum))) {
    combo_[n - 1] = seq.outOfTheWay(mid);
  }
  for (int i = 1; i < n; ++i) {
    same = same && combo_[i] == combo_[0];
  }
  if (same) {
    moves_[0] = seq.park(combo_[0]);
    moveCount_ = 1;
  } else {
    seq.combination(combo_, moves_);
    moveCount_ = n;
  }
  posStep_ = PositionStep::Dial;
  dialed_ = 0;
  side_ = 0;
  index_ = 0;
  repeats_ = 0;
  locating_ = backoffMdeg() > 0;
}

// The free-running line of this position's repeated readings, in 0.001
// degree: the setting, or one of the cycle of variants. 0: every reading
// starts from the middle of the region.
//
// The variants follow Box's Evolutionary Operation: run "the best conditions
// of operation known at the time" with "a carefully planned cycle of minor
// variants" (Box 1957, Applied Statistics 6(2)). The positions of a Mapping
// or a Narrowing take the shorter line, the setting and the longer line in
// turn; the one position of phase 2 takes the setting.
int32_t Procedure::backoffMdeg() const {
  SAFECRACKER_ASSERT(atPositions());
  const int32_t set = settings_.get(Key::ReadBackoffMdeg);
  if (set == 0 || phase_ == Phase::ContactRegion ||
      settings_.get(Key::ReadBackoffCycle) == 0) {
    return set;
  }
  const int variant = posIndex_ % 3;
  return variant == 1 ? set
                      : settings_.get(variant == 0 ? Key::ReadBackoffLoMdeg
                                                   : Key::ReadBackoffHiMdeg);
}

// Where the next reading starts, and its travel from there to the same end
// as a reading from the middle: `cr_span_mnum` from the middle.
//
// With the short back-off a repeated reading starts the reversal zone plus
// the free-running line before the contact point the locating reading found,
// and the locating reading one hundredth of a turn more before the last
// position's contact point. Dial speeds document, stage 5: "Start 4 deg
// before the known contact point (1 deg reversal zone + 3 deg free-running
// line); first reading at a position starts 1 number earlier", "because the
// contact point is predicted from the previous position". A reading starts
// from the middle when the contact point is not known, or when it lies
// nearer the middle than that lead. The reversal zone is the state
// machine's: 1 degree with the angle sensor, and longer by the setting
// `rev_play_mdeg` when the dial angle comes from the step count.
int32_t Procedure::readingStart(const DialSequence& seq,
                                int32_t& travelMnum) const {
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  const int32_t mid = middle(seq);
  const int32_t span = settings_.get(Key::CrSpanMnum);
  const int32_t dir = side_ == 0 ? -1 : 1;
  const int32_t backoff = backoffMdeg();
  int32_t fromMid = 0;
  if (backoff > 0 && expectKnown_[side_]) {
    const int32_t full = seq.fullMnum();
    int64_t lead = (int64_t{units_.reversalMdeg()} + backoff) * full / 360000;
    if (locating_) {
      lead += full / 100;
    }
    // How far from the middle the contact point lies, the reading's way.
    const int32_t toContact =
        seq.wrap(int64_t{dir} * (expectMnum_[side_] - mid));
    if (toContact < span && lead < toContact) {
      fromMid = static_cast<int32_t>(toContact - lead);
    }
  }
  travelMnum = dir * (span - fromMid);
  return seq.wrap(mid + int64_t{dir} * fromMid);
}

// The wheels are dialed, the dial turns into the middle of the contact
// region, and each reading then turns from its start toward one side of the
// region (dialing-procedure.md, "The four moves" and "Short back-off").
ProcStep Procedure::positionStep() const {
  SAFECRACKER_ASSERT(side_ >= 0 && side_ <= 1);
  const DialSequence seq = sequence();
  ProcStep st{};
  switch (posStep_) {
    case PositionStep::Dial:
      SAFECRACKER_ASSERT(dialed_ >= 0 && dialed_ < moveCount_);
      return goTo(moves_[dialed_]);
    case PositionStep::Enter:
      // The first turn into the region goes the opening way.
      return goTo(seq.toContactRegion(middle(seq)));
    case PositionStep::ToStart:
      // Shorter than the reading's travel: the shorter way.
      return goTo(DialMove{readingStart(seq, st.travelMnum), 0, 0});
    case PositionStep::Read:
      (void)readingStart(seq, st.travelMnum);
      st.kind = ProcStep::Kind::Reading;
      st.side = side_;
      return st;
  }
  SAFECRACKER_ASSERT(false);  // a value outside PositionStep
  return st;
}

ProcStep Procedure::step() const {
  ProcStep st{};
  if (hold_ != nullptr) {
    st.kind = ProcStep::Kind::Hold;
    st.why = hold_;
    return st;
  }
  switch (phase_) {
    case Phase::Trials:
    case Phase::LastNumber:
      return trialStep();
    case Phase::ContactRegion:
    case Phase::Mapping:
    case Phase::Narrowing:
    case Phase::WheelId:
      return positionStep();
    case Phase::WheelCount:
      return countStep();
    case Phase::Done:
      break;
  }
  st.kind = ProcStep::Kind::Complete;
  return st;
}

void Procedure::moveDone() {
  SAFECRACKER_ASSERT(phase_ != Phase::Done && hold_ == nullptr);
  if (atPositions()) {
    positionMoveDone();
    return;
  }
  if (phase_ == Phase::WheelCount) {
    SAFECRACKER_ASSERT(countStep_ == CountStep::Park);
    countStep_ = CountStep::TurnStart;
    int32_t rise = torque_.unmToCounts(settings_.get(Key::CountRiseUnm));
    rise = rise < 1 ? 1 : rise;
    counter_.begin(static_cast<int32_t>(settings_.get(Key::LcRefTare)), rise);
    return;
  }
  trialMoveDone();
}

// A move of a position has ended.
void Procedure::positionMoveDone() {
  switch (posStep_) {
    case PositionStep::Dial:
      SAFECRACKER_ASSERT(dialed_ >= 0 && dialed_ < moveCount_);
      if (++dialed_ == moveCount_) {
        posStep_ = PositionStep::Enter;
      }
      return;
    case PositionStep::Enter: {
      // At the middle of the region, which is where a reading starts unless
      // the back-off is short and the contact point is known.
      const DialSequence seq = sequence();
      int32_t travel = 0;
      posStep_ = readingStart(seq, travel) == middle(seq)
                     ? PositionStep::Read
                     : PositionStep::ToStart;
      return;
    }
    case PositionStep::ToStart:
      posStep_ = PositionStep::Read;
      return;
    case PositionStep::Read:
      break;  // a reading ends in readingDone()
  }
  SAFECRACKER_ASSERT(false);
}

// A Go to number of a trial combination, or the move to the watch zone, has
// ended.
void Procedure::trialMoveDone() {
  switch (trialStep_) {
    case TrialStep::Dial:
      SAFECRACKER_ASSERT(dialed_ >= 0 && dialed_ < wheels_);
      if (++dialed_ < wheels_) {
        return;
      }
      if (plan_.rapid) {
        // The last number lies before the watch zone.
        trialStep_ = TrialStep::ToZone;
        return;
      }
      trialStep_ = TrialStep::WatchLast;
      beginWatch();
      return;
    case TrialStep::ToZone:
      trialStep_ = TrialStep::WatchZone;
      beginWatch();
      return;
    case TrialStep::WatchLast:
    case TrialStep::WatchZone:
      break;  // a watched part ends in watchDone()
  }
  SAFECRACKER_ASSERT(false);
}

// A watched part of the Final turn starts. It ends when the load has risen
// by the stop rise above that part's own baseline (moves.h, FinalTurn).
void Procedure::beginWatch() {
  int32_t rise = 0;  // not set: half the room below the torque limit
  if (settings_.isSet(Key::FinalStopUnm)) {
    rise = torque_.unmToCounts(settings_.get(Key::FinalStopUnm));
    rise = rise < 1 ? 1 : rise;
  }
  final_.begin(rise, static_cast<int32_t>(settings_.get(Key::LcRefTare)),
               torque_.torqueLimitCounts());
}

bool Procedure::watchSample(const Sample& s) {
  if (phase_ == Phase::WheelCount) {
    countSample(s);
    return false;  // the turns of the count end at their travel
  }
  return final_.sample(s);
}

void Procedure::watchDone(uint32_t seq) {
  if (phase_ == Phase::WheelCount) {
    endCount(seq);
    return;
  }
  SAFECRACKER_ASSERT(phase_ == Phase::Trials || phase_ == Phase::LastNumber);
  SAFECRACKER_ASSERT(trialStep_ == TrialStep::WatchLast ||
                     trialStep_ == TrialStep::WatchZone);
  if (final_.baseKnown() && final_.peakCounts() > trialPeak_) {
    trialPeak_ = final_.peakCounts();
  }
  if (final_.baseKnown() && final_.baseOffsetCounts() > trialBase_) {
    trialBase_ = final_.baseOffsetCounts();
  }
  // The turn ended at the hard stop of the retracted bolt, or at the end of
  // the watch zone without one.
  if (final_.stopped()) {
    endTrial(true, seq);
  } else {
    endTrial(false, seq);
  }
}

// Reports the trial combination, then ends the run, dials the next one or
// goes on to the next phase. A turn that met no stop reports its highest
// rise: the logged rises of such turns set fin_stop_unm
// (dialing-procedure.md, "How large the rise is"). Every turn whose
// baseline is known reports how far it lay from the reference tare value,
// for the laptop's check that the stop rise leaves room for the overshoot
// below the torque limit ("The ceiling").
void Procedure::endTrial(bool opened, uint32_t seq) {
  const int32_t peakUnm =
      !opened && trialPeak_ >= 0 ? torque_.countsToUnm(trialPeak_) : -1;
  const int32_t baseUnm =
      trialBase_ >= 0 ? torque_.countsToUnm(trialBase_) : -1;
  int ph = phase_ == Phase::Trials ? kPhaseTrials : kPhaseLastNumber;
  ph = cycle_ == Cycle::Trial ? kPhaseManual : ph;
  out_.trial(ph, combo_, wheels_, opened,
             opened ? units_.mdegToMnum(final_.stopMdeg()) : 0, peakUnm,
             baseUnm, seq);
  if (opened) {
    opened_ = true;
    enter(Phase::Done);
  } else if (cycle_ == Cycle::Trial) {
    enter(Phase::Done);
  } else if (++trialIndex_ < trialsInPhase()) {
    beginTrial();
  } else {
    enter(phase_ == Phase::Trials ? Phase::ContactRegion : Phase::Done);
  }
}

void Procedure::know(int k, int32_t mnum) {
  SAFECRACKER_ASSERT(k >= 1 && k <= wheels_);
  isKnown_[k - 1] = true;
  known_[k - 1] = sequence().wrap(mnum);
}

// The false-contact checks of a reading whose fit gave a contact point
// (dialing-procedure.md, "False contact points"). A rise that is not the
// contact also ends a reading and can be fitted: a drag bump, or one bad
// load cell sample. Two checks of the shape tell them apart, after Kalico's
// load cell probe, which "validates each tap's shape" and retries a tap that
// fails ("Invalid taps are rejected (is_valid=False) and retried").
//  - Line check: over the confirmation travel the load stays on the rising
//    line. The RMS distance of those samples from the line is at most
//    `rd_line_max` times the load cell noise of the run's tare.
//  - Slope check: the rising slope is within `rd_slope_lo` to `rd_slope_hi`
//    times this side's earlier slope. While no earlier slope is known, it
//    is within `rd_slope_min` to `rd_slope_max` when both are set.
// Returns the reading's result: `o.fit`, or the name of the check that
// rejected it. `report` gets what was measured.
const char* Procedure::checkShape(const ReadingOutcome& o,
                                  FitReport& report) const {
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  SAFECRACKER_ASSERT(o.fit != nullptr);
  const ReadingShape& sh = o.shape;
  report.triggerSeq = sh.triggerSeq;
  report.baseCounts = sh.baseCounts;
  if (!o.ok || !sh.fitted) {
    return o.fit;
  }
  // The `fit` line has room for a ratio up to 999.999. A larger one is
  // reported as that; the checks below use the whole value.
  const int64_t top = kFitRatioTopMilli;
  const char* result = o.fit;
  report.fitted = true;
  report.cpMdeg = o.breakpointMdeg;
  report.levelCounts = sh.levelCounts;
  report.riseCounts = sh.riseCounts;
  report.slopeFree = sh.slopeFree;
  report.slopeRise = sh.slopeRise;
  report.nFree = sh.nFree;
  report.nRise = sh.nRise;
  report.residualCounts = sh.residualCounts;
  if (sh.nConfirm > 0 && o.noiseCounts > 0) {
    const int64_t line = int64_t{sh.confirmRmsCounts} * 1000 / o.noiseCounts;
    const int32_t max = settings_.get(Key::ReadLineMax);
    report.hasLine = true;
    report.lineMilli = static_cast<int32_t>(line < top ? line : top);
    report.noiseCounts = o.noiseCounts;
    if (max > 0 && line > max) {
      result = kFitLineCheck;
    }
  }
  const int32_t hi = settings_.get(Key::ReadSlopeHi);
  if (hi == 0) {
    return result;
  }
  const int32_t ref = slopeRef_[side_];
  bool outside = false;
  if (ref != 0) {
    const int64_t ratio = int64_t{sh.slopeRise} * 1000 / ref;
    report.hasSlope = true;
    report.slopeMilli =
        static_cast<int32_t>(ratio > top ? top : (ratio < -top ? -top : ratio));
    report.slopeRef = ref;
    outside = ratio < settings_.get(Key::ReadSlopeLo) || ratio > hi;
  } else if (settings_.isSet(Key::ReadSlopeMin) &&
             settings_.isSet(Key::ReadSlopeMax)) {
    const int64_t rise =
        sh.slopeRise < 0 ? -int64_t{sh.slopeRise} : int64_t{sh.slopeRise};
    const int32_t unm = torque_.countsToUnm(rise);
    outside = unm < settings_.get(Key::ReadSlopeMin) ||
              unm > settings_.get(Key::ReadSlopeMax);
  }
  return outside && result == o.fit ? kFitSlopeCheck : result;
}

void Procedure::readingDone(const ReadingOutcome& o) {
  const int n = settings_.get(Key::ReadingsPerPoint);
  SAFECRACKER_ASSERT(atPositions() && posStep_ == PositionStep::Read);
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  SAFECRACKER_ASSERT(index_ >= 0 && index_ < kMaxReadings);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  FitReport report{};
  const char* fit = checkShape(o, report);
  const bool ok = o.ok && fit == o.fit;
  const int32_t cpMnum = ok ? units_.mdegToMnum(o.breakpointMdeg) : 0;
  out_.reading(side_, index_, fit, ok, cpMnum, backoffMdeg(), locating_,
               o.firstSeq, o.seq);
  if (o.shape.contact) {
    out_.fitDetail(report, o.seq);
  }
  posStep_ = PositionStep::ToStart;
  if (ok && slopeRef_[side_] == 0) {
    slopeRef_[side_] = o.shape.slopeRise;
  }
  if (ok && locating_) {
    // The locating reading says where the repeats start. It is not one of
    // the readings of the median: those all run one procedure, which is what
    // makes them repeats of one measurement ("the same measurement
    // procedure", VIM 2.20, repeatability condition).
    locating_ = false;
    expectKnown_[side_] = true;
    expectMnum_[side_] = cpMnum;
    repeats_ = 0;
    return;
  }
  if (ok) {
    slope_[side_][index_] = o.shape.slopeRise;
    cp_[side_][index_++] = o.breakpointMdeg;
    repeats_ = 0;
  } else if (!o.contact || ++repeats_ > kMaxRepeats) {
    // The position has failed. A reading that found no contact point is not
    // repeated: the same move would end the same way, and a CNC controller
    // reports a probing move that met nothing at once (Grbl alarm 5,
    // LinuxCNC G38.2, Klipper "No trigger on probe after full movement"). A
    // reading whose fit is rejected, by the fit or by a false-contact
    // check, is repeated first (kMaxRepeats). With Defer the position is
    // left for the end of the phase; otherwise the robot holds and asks on
    // the dashboard.
    repeats_ = 0;
    if (!deferPosition(o.seq)) {
      out_.event("reading_rejected", o.seq);
      hold_ = kHoldReadingRejected;
    }
    return;
  } else if (locating_) {
    // The load may already have been rising where this reading started: "A
    // reading that meets the contact inside its free-running line is
    // rejected and repeated" (dial speeds document, stage 5). The repeat
    // starts from the middle.
    expectKnown_[side_] = false;
  }
  afterReading(o.seq);
}

// A reading was kept or will be repeated. Goes on to the other side when
// this one has its readings, and ends the position when both have.
void Procedure::afterReading(uint32_t seq) {
  const int n = settings_.get(Key::ReadingsPerPoint);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  SAFECRACKER_ASSERT(index_ >= 0 && index_ <= n);
  if (index_ >= n) {
    index_ = 0;
    ++side_;
    locating_ = backoffMdeg() > 0;
  }
  if (side_ < 2) {
    return;
  }
  // Keep the median of the readings on each side. The median of their
  // rising slopes is the earlier slope of the next position's slope check.
  for (int s = 0; s < 2; ++s) {
    const int32_t rise = median(slope_[s], n);
    slopeRef_[s] = rise != 0 ? rise : slopeRef_[s];
  }
  positionDone(units_.mdegToMnum(median(cp_[0], n)),
               units_.mdegToMnum(median(cp_[1], n)), seq);
}

// Both contact points of a position are known. Reports them, then goes on
// to the next position or ends the phase.
void Procedure::positionDone(int32_t leftMnum, int32_t rightMnum,
                             uint32_t seq) {
  SAFECRACKER_ASSERT(atPositions());
  const DialSequence dial = sequence();
  // The next position's locating readings start before these.
  expectKnown_[0] = true;
  expectKnown_[1] = true;
  expectMnum_[0] = leftMnum;
  expectMnum_[1] = rightMnum;
  if (cycle_ == Cycle::Position) {
    // `pos` is the first number asked for: wheel 1's.
    out_.position(kPhaseManual, cycleMnum_[0], combo_, dial.wheels(), leftMnum,
                  rightMnum, seq);
    enter(Phase::Done);
    return;
  }
  if (slipped(leftMnum, rightMnum, seq)) {
    return;
  }
  if (phase_ == Phase::ContactRegion) {
    leftMnum_ = leftMnum;
    rightMnum_ = rightMnum;
    regionKnown_ = true;
    out_.position(kPhaseContactRegion, middle(dial), combo_, dial.wheels(),
                  leftMnum, rightMnum, seq);
    enter(Phase::WheelCount);
    return;
  }
  // The width of the contact region, going up the dial from the left
  // contact point to the right one.
  const int32_t width = dial.wrap(static_cast<int64_t>(rightMnum) - leftMnum);
  const bool mapping = phase_ == Phase::Mapping;
  int ph = mapping ? kPhaseMapping : kPhaseNarrowing;
  if (phase_ == Phase::WheelId) {
    ph = kPhaseWheelId;
    idWidth_[idWheel_[posIndex_]] = width;
  } else {
    (mapping ? mapWidth_ : narrowWidth_)[posIndex_] = width;
  }
  out_.position(ph, positionMnum(dial), combo_, dial.wheels(), leftMnum,
                rightMnum, seq);
  failedInRow_ = 0;
  if (redo_) {
    deferred_ &= ~(uint64_t{1} << posIndex_);
    out_.redone(ph, positionMnum(dial), wheelUnderTest(), true, deferredCount(),
                seq);
  }
  afterPosition(seq);
}

// The dial slip check (slip_check.h) takes every position of a run, phase 2
// on. When both contact points of a position, or of one of the positions
// that set the reference, have moved the same way, the robot holds with the
// cause dial_slip and the phase starts again from its first position: the
// positions read since the slip may lie in the wrong place, and the next
// reference is taken after the new Set zero. Returns true then.
bool Procedure::slipped(int32_t leftMnum, int32_t rightMnum, uint32_t seq) {
  const DialSequence dial = sequence();
  const int32_t full = dial.fullMnum();
  // kSlipMinScatterMdeg in thousandths of a number, rounded up.
  const int32_t floorMnum = static_cast<int32_t>(
      (int64_t{kSlipMinScatterMdeg} * full + 359999) / 360000);
  const SlipResult r = slip_.add(leftMnum, rightMnum, full, floorMnum);
  if (!r.slipped) {
    return false;
  }
  const int ph =
      phase_ == Phase::ContactRegion ? kPhaseContactRegion : deferPhase();
  out_.dialSlip(ph, positionMnum(dial), r, seq);
  slip_.reset();
  enter(phase_);
  expectKnown_[0] = false;
  expectKnown_[1] = false;
  hold_ = kHoldDialSlip;
  return true;
}

// The design's number of a phase that reads positions and can defer them.
int Procedure::deferPhase() const {
  if (phase_ == Phase::WheelId) {
    return kPhaseWheelId;
  }
  return phase_ == Phase::Mapping ? kPhaseMapping : kPhaseNarrowing;
}

// The wheel a test combination of Wheel identification moves off the gate,
// 1 to the wheel count; 0 in the other phases.
int Procedure::wheelUnderTest() const {
  return phase_ == Phase::WheelId ? idWheel_[posIndex_] + 1 : 0;
}

// Defer (run setting `rd_defer`, off unless the run chooses it; decided 28
// Nov, dashboard design document, "When a reading fails", option C). A
// Mapping or Narrowing position whose reading has failed is logged, left
// out, and read again at the end of its phase, before the widths are
// compared: "Each reading is independent" (Blaze), so a position can be read
// later, and a Mapping position that is left out may be the only one inside
// a gate. A test combination of Wheel identification likewise: "Defers.
// Retries after the other two, before they are compared" (same document,
// "By phase"). Returns false when the robot is to hold instead:
//  - Defer is off, or the phase is the contact region, which every later
//    reading needs;
//  - this is the third position in a row to fail (kDeferInRow): a cause
//    that lasts, such as a gripper that slips, would fail every position;
//  - the position was already deferred and has failed again.
// The count of positions in a row is only reset by a position that is read.
bool Procedure::deferPosition(uint32_t seq) {
  if (settings_.get(Key::ReadDefer) == 0 || phase_ == Phase::ContactRegion) {
    return false;
  }
  SAFECRACKER_ASSERT(phase_ == Phase::Mapping || phase_ == Phase::Narrowing ||
                     phase_ == Phase::WheelId);
  SAFECRACKER_ASSERT(posIndex_ >= 0 && posIndex_ < positionsInPhase());
  const DialSequence dial = sequence();
  const int ph = deferPhase();
  if (redo_) {
    out_.redone(ph, positionMnum(dial), wheelUnderTest(), false,
                deferredCount(), seq);
    return false;
  }
  failedInRow_ = failedInRow_ < kDeferInRow ? failedInRow_ + 1 : kDeferInRow;
  if (failedInRow_ >= kDeferInRow) {
    return false;
  }
  deferred_ |= uint64_t{1} << posIndex_;
  out_.deferred(ph, positionMnum(dial), wheelUnderTest(), deferredCount(),
                kHoldReadingRejected, seq);
  // This position gave no contact points for the next one's locating
  // readings to start before: they start from the middle, as after a hold.
  expectKnown_[0] = false;
  expectKnown_[1] = false;
  afterPosition(seq);
  return true;
}

int Procedure::deferredCount() const {
  int n = 0;
  for (int i = 0; i < kMapPositions; ++i) {
    n += static_cast<int>((deferred_ >> i) & 1u);
  }
  return n;
}

// A position was read or deferred. Goes on to the next position of the
// phase; after the last one to the deferred positions, lowest first; and
// with none left ends the phase.
void Procedure::afterPosition(uint32_t seq) {
  SAFECRACKER_ASSERT(phase_ == Phase::Mapping || phase_ == Phase::Narrowing ||
                     phase_ == Phase::WheelId);
  const bool mapping = phase_ == Phase::Mapping;
  const bool testing = phase_ == Phase::WheelId;
  if (!redo_ && ++posIndex_ < positionsInPhase()) {
    beginPosition();
  } else if (deferred_ != 0) {
    if (!redo_) {
      redo_ = true;
      out_.redo(deferPhase(), deferredCount(), seq);
    }
    posIndex_ = 0;
    for (int i = positionsInPhase() - 1; i >= 0; --i) {
      posIndex_ = ((deferred_ >> i) & 1u) != 0 ? i : posIndex_;
    }
    SAFECRACKER_ASSERT(((deferred_ >> posIndex_) & 1u) != 0);
    // A position that failed before: its locating readings start from the
    // middle of the region, as after a hold.
    expectKnown_[0] = false;
    expectKnown_[1] = false;
    beginPosition();
  } else if (mapping) {
    redo_ = false;
    endMapping(seq);
  } else if (testing) {
    redo_ = false;
    endWheelId(seq);
  } else {
    redo_ = false;
    endNarrowing(seq);
  }
}

// The 40 positions are read. The low point is the centre of the low area
// round the narrowest one (low_point.h), and the Narrowing reads the whole
// hundredths of a turn round it: whole numbers on a dial with 100
// graduations, Blaze's "graduated dial positions".
void Procedure::endMapping(uint32_t seq) {
  const DialSequence dial = sequence();
  const int32_t full = dial.fullMnum();
  highWidth_ = graphMedian(mapWidth_, kMapPositions);
  spreadWidth_ = graphMad(mapWidth_, kMapPositions, highWidth_);
  const LowPoint lp =
      lowPoint(mapWidth_, kMapPositions, true, highWidth_, spreadWidth_);
  if (!lp.found) {
    noLowPoint(kPhaseMapping, lp, seq);
    return;
  }
  const int64_t halves = int64_t{2} * kMapPositions;  // centre2 counts halves
  lowMnum_ = dial.wrap(static_cast<int64_t>(lp.centre2) * full / halves);
  const int32_t step = full / 100;
  narrowMidMnum_ =
      dial.wrap((static_cast<int64_t>(lowMnum_) + step / 2) / step * step);
  out_.lowPoint(kPhaseMapping, true, lowMnum_, lp.lowest, lp.high, seq);
  enter(Phase::Narrowing);
}

// A graph whose narrowest position does not stand out below the Mapping's
// high level shows no gate. The robot holds and asks, and Resume maps the
// wheel pack again.
void Procedure::noLowPoint(int phase, const LowPoint& lp, uint32_t seq) {
  out_.lowPoint(phase, false, 0, lp.lowest, lp.high, seq);
  enter(Phase::Mapping);
  hold_ = kHoldNoLowPoint;
}

// The 11 positions are read. The gate number is the centre of their low
// area, measured from the Mapping's high level and judged against the
// Mapping's scatter: Blaze's "center of the gate" (p. 28). Phase 6 then
// finds the wheel it belongs to.
void Procedure::endNarrowing(uint32_t seq) {
  const DialSequence dial = sequence();
  const LowPoint lp =
      lowPoint(narrowWidth_, kNarrowPositions, false, highWidth_, spreadWidth_);
  if (!lp.found) {
    noLowPoint(kPhaseNarrowing, lp, seq);
    return;
  }
  const int64_t mid2 = int64_t{2} * (kNarrowPositions / 2);
  const int64_t fromMid2 = static_cast<int64_t>(lp.centre2) - mid2;
  gateMnum_ =
      dial.wrap(narrowMidMnum_ + fromMid2 * (dial.fullMnum() / 100) / 2);
  gateKnown_ = true;
  gateWidth_ = lp.lowest;
  out_.lowPoint(kPhaseNarrowing, true, gateMnum_, lp.lowest, lp.high, seq);
  chooseTestNumbers();
  enter(Phase::WheelId);
}

// ------------------------------------------------------ wheel identification

// Phase 6. One test combination for each wheel whose number is not known:
// "three test combinations, one for each wheel" (Blaze p. 28) on a lock with
// no number known, and for the next gate only the wheels still unknown,
// because a known wheel stays on its gate (Blaze p. 29).
//
// The test number is 10 hundredths of a turn off the gate (US 4,905,490:
// "26 or 46" for 36). Of the two, the one whose Mapping position was wider:
// with every wheel on one number the Mapping measures the wheel the fence
// rests on, which is the wheel that owns the gate, so that number holds it
// highest when its test moves it there. A last wheel whose test number lies
// within the travel of a reading takes the other one (beginPosition).
void Procedure::chooseTestNumbers() {
  const DialSequence dial = sequence();
  const int32_t full = dial.fullMnum();
  const int64_t off = int64_t{kTestOffsetCturn} * (full / 100);
  const int32_t up = dial.wrap(gateMnum_ + off);
  const int32_t down = dial.wrap(gateMnum_ - off);
  // The Mapping position nearest each number.
  const int64_t pos = full / kMapPositions;
  const int32_t upWidth = mapWidth_[((up + pos / 2) / pos) % kMapPositions];
  const int32_t downWidth = mapWidth_[((down + pos / 2) / pos) % kMapPositions];
  testMnum_ = downWidth > upWidth ? down : up;
  otherMnum_ = testMnum_ == up ? down : up;
  idCount_ = 0;
  for (int i = 0; i < wheels_; ++i) {
    idTested_[i] = !isKnown_[i];
    idWidth_[i] = 0;
    if (idTested_[i]) {
      idWheel_[idCount_++] = i;
    }
  }
  for (int i = wheels_; i < kMaxWheels; ++i) {
    idTested_[i] = false;
    idWidth_[i] = 0;
  }
  SAFECRACKER_ASSERT(idCount_ >= 2);
}

// The tests are read. The gate belongs to the one wheel whose test reads
// high again (wheel_id.h). That number is kept, and the run maps the wheel
// pack for the next gate with it parked there (phase 7), or searches the
// last number. With no clear result the robot holds and asks, as it does
// for a graph with no low point; Resume dials the tests again.
void Procedure::endWheelId(uint32_t seq) {
  const WheelIdResult r =
      identifyWheel(idWidth_, idTested_, wheels_, highWidth_, gateWidth_);
  out_.wheelId(gateMnum_, idWidth_, idTested_, wheels_, r.clear ? r.wheel : 0,
               highWidth_, gateWidth_, seq);
  if (!r.clear) {
    enter(Phase::WheelId);
    hold_ = kHoldWheelUnclear;
    return;
  }
  know(r.wheel, gateMnum_);
  nextGate();
}

// ------------------------------------------------------------ wheel count

// Phase 3. S&G's procedure with its directions (guide p. 11): the wheels
// are parked by turning right, the opening direction, "at least six times",
// and counted turning left. Counting against the opening direction cannot
// retract the bolt, whatever the wheels hold. The parked number is the one
// opposite the contact region, as S&G's 60 is for contact points at 6 and
// 14.
int32_t Procedure::countParkMnum(const DialSequence& seq) const {
  return seq.outOfTheWay(middle(seq));
}

ProcStep Procedure::countStep() const {
  const DialSequence seq = sequence();
  if (countStep_ == CountStep::Park) {
    return goTo({countParkMnum(seq), seq.openDir(), kCountTurns});
  }
  ProcStep st{};
  st.kind = ProcStep::Kind::Watch;
  // A quarter turn more than the six, so that the dial slows down after the
  // last turn and not in it: a move with no acceleration setting slows down
  // over at most a quarter turn (machine.cpp, accelSps2).
  st.travelMnum =
      -seq.openDir() * (kCountTurns * seq.fullMnum() + seq.fullMnum() / 4);
  // 0.001 rev/s times the graduations is 0.001 number/s.
  st.speedMnps = kCountSpeedMrps * settings_.get(Key::Graduations);
  return st;
}

// One sample of the six turns, as travel from the parked number. The first
// sample comes after the reversal zone, so its own distance from the parked
// number is added to the travel the encoder shows from there.
void Procedure::countSample(const Sample& s) {
  SAFECRACKER_ASSERT(phase_ == Phase::WheelCount &&
                     countStep_ != CountStep::Park);
  if (countStep_ == CountStep::TurnStart) {
    const DialSequence seq = sequence();
    const int32_t full = seq.fullMnum();
    const int64_t past = static_cast<int64_t>(units_.mdegToMnum(s.angleMdeg)) -
                         countParkMnum(seq);
    const int32_t lead = seq.wrap(-seq.openDir() * past);
    // More than half a turn means just short of the parked number.
    countLeadMdeg_ =
        lead > full / 2
            ? 0
            : static_cast<int32_t>(static_cast<int64_t>(lead) * 360000 / full);
    countFromMdeg_ = s.angleMdeg;
    countStep_ = CountStep::Turns;
  }
  const int64_t moved = static_cast<int64_t>(s.angleMdeg) - countFromMdeg_;
  counter_.sample(
      static_cast<int32_t>((moved < 0 ? -moved : moved) + countLeadMdeg_),
      s.raw);
}

// The six turns have ended. The run goes on with the measured count, or
// with the lock profile's when the turns gave no clear count or the run is
// set to use the profile's (count_wheels 0).
void Procedure::endCount(uint32_t seq) {
  SAFECRACKER_ASSERT(phase_ == Phase::WheelCount &&
                     countStep_ != CountStep::Park);
  const DialSequence dial = sequence();
  const WheelCountResult r = counter_.result();
  const bool measure = settings_.get(Key::CountWheels) != 0;
  const int profile = settings_.get(Key::Wheels);
  wheels_ = r.clear && measure ? r.wheels : profile;

  measuredWheels_ = r.clear ? r.wheels : 0;
  for (int t = 0; t < kCountTurns; ++t) {
    const int32_t c = r.level[t];
    countUnm_[t] = c < 0 ? -torque_.countsToUnm(-static_cast<int64_t>(c))
                         : torque_.countsToUnm(c);
  }
  countParkMnum_ = countParkMnum(dial);
  for (int i = 0; i < kMaxWheels; ++i) {
    // Hundredths of a turn against the opening direction, as a dial number.
    const int64_t off =
        static_cast<int64_t>(r.pickupCturn[i]) * (dial.fullMnum() / kCountBins);
    countPickMnum_[i] = dial.wrap(countParkMnum_ - dial.openDir() * off);
    countPickFound_[i] = r.pickupFound[i];
  }
  out_.wheelCount(wheels_, measuredWheels_, countParkMnum_, countUnm_,
                  kCountTurns, countPickMnum_, countPickFound_, seq);
  if (cycle_ == Cycle::WheelCount) {
    // Outside a run nothing goes on with the count, so nothing holds.
    enter(Phase::Done);
    return;
  }
  nextGate();
  if (r.clear && !measure && r.wheels != profile) {
    hold_ = kHoldWheelCount;
  }
}

bool Procedure::chooseCount(int wheels, uint32_t seq) {
  if (hold_ != kHoldWheelCount) {
    return false;
  }
  SAFECRACKER_ASSERT(measuredWheels_ >= kMinWheels);
  if (wheels != measuredWheels_ && wheels != settings_.get(Key::Wheels)) {
    return false;
  }
  wheels_ = wheels;
  // The phase after the count was entered with the profile's count: its
  // moves are worked out again for the count in use.
  nextGate();
  out_.wheelCount(wheels_, measuredWheels_, countParkMnum_, countUnm_,
                  kCountTurns, countPickMnum_, countPickFound_, seq);
  return true;
}

// On to the next phase, after the wheel count and after each Wheel
// identification. The last number is searched once every other number is
// known. Until then the wheel pack is mapped for the next gate, with every
// known wheel on its gate (phase 7, Blaze p. 29).
void Procedure::nextGate() {
  int known = 0;
  for (int i = 0; i < wheels_; ++i) {
    known += isKnown_[i] ? 1 : 0;
  }
  enter(known == wheels_ - 1 ? Phase::LastNumber : Phase::Mapping);
}

}  // namespace safecracker
