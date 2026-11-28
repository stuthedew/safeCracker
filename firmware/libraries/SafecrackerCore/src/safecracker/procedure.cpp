#include "safecracker/procedure.h"

#include "safecracker/assert.h"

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
  const int32_t grad = settings_.get(Key::Graduations);
  const int64_t full = static_cast<int64_t>(grad) * 1000;
  for (int t = 0; t < trialCount_; ++t) {
    // One number for each wheel (Blaze 2004 p. 15).
    if (trialLen_[t] != settings_.get(Key::Wheels)) {
      return "trial_wheels";
    }
    for (int i = 0; i < trialLen_[t]; ++i) {
      if (trials_[t][i] < 0 || trials_[t][i] >= full) {
        return "trial_out_of_range";
      }
    }
  }
  // 0.001 number/s over the graduations is 0.001 rev/s.
  if (settings_.isSet(Key::FinalMnps) &&
      settings_.get(Key::FinalMnps) >
          static_cast<int64_t>(settings_.get(Key::MaxSpeedMrps)) * grad) {
    return "over_limit:fin_mnps";
  }
  return nullptr;
}

DialSequence Procedure::sequence() const {
  return DialSequence(wheels_, settings_.get(Key::OpenUp) != 0 ? 1 : -1,
                      settings_.get(Key::Graduations) * 1000);
}

int32_t Procedure::middle(const DialSequence& seq) const {
  return seq.wrap(settings_.get(Key::CrMidMnum));
}

void Procedure::start() {
  wheels_ = settings_.get(Key::Wheels);
  opened_ = false;
  hold_ = nullptr;
  regionKnown_ = false;
  for (int i = 0; i < kMaxCombination; ++i) {
    isKnown_[i] = false;
  }
  enter(trialCount_ > 0 ? Phase::Trials : Phase::ContactRegion);
}

void Procedure::resume() {
  hold_ = nullptr;
  if (phase_ == Phase::Trials || phase_ == Phase::LastNumber ||
      phase_ == Phase::WheelCount) {
    // Where the wheels stand after a stop in the middle of a move is not
    // known for sure. A combination is dialed again from its Reset, and the
    // wheel count parks the wheels again and starts its turns over.
    stage_ = 0;
  } else if (phase_ == Phase::ContactRegion) {
    if (!entered_) {
      parked_ = false;
    }
    atMid_ = false;
  }
}

void Procedure::enter(Phase p) {
  phase_ = p;
  if (p == Phase::Trials || p == Phase::LastNumber) {
    trialIndex_ = 0;
    beginTrial();
  } else if (p == Phase::ContactRegion) {
    parked_ = false;
    entered_ = false;
    atMid_ = false;
    side_ = 0;
    index_ = 0;
    repeats_ = 0;
  } else if (p == Phase::WheelCount) {
    stage_ = 0;
  }
}

int Procedure::trialsInPhase() const {
  return phase_ == Phase::Trials ? trialCount_ : kLastNumberTrials;
}

// Works out the moves of the trial combination `trialIndex_` of the phase.
void Procedure::beginTrial() {
  SAFECRACKER_ASSERT(phase_ == Phase::Trials || phase_ == Phase::LastNumber);
  SAFECRACKER_ASSERT(trialIndex_ >= 0 && trialIndex_ < trialsInPhase());
  const DialSequence seq = sequence();
  const int n = seq.wheels();
  for (int i = 0; i < n; ++i) {
    if (phase_ == Phase::Trials) {
      combo_[i] = trials_[trialIndex_][i];
    } else if (isKnown_[i]) {
      combo_[i] = known_[i];
    } else {
      combo_[i] = static_cast<int32_t>(static_cast<int64_t>(trialIndex_) *
                                       seq.fullMnum() / kLastNumberTrials);
    }
  }
  seq.combination(combo_, moves_);
  int32_t start = 0;
  int32_t region = 0;
  int32_t zone = 0;
  watchZone(seq, start, region, zone);
  plan_ = seq.finalTurn(combo_[n - 1], start, region, zone);
  stage_ = 0;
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
  const int n = wheels_;
  SAFECRACKER_ASSERT(stage_ >= 0 && stage_ <= n + 2);
  if (stage_ < n) {
    return goTo(moves_[stage_]);
  }
  if (stage_ == n + 1) {
    return goTo(plan_.toStart);
  }
  ProcStep st{};
  st.kind = ProcStep::Kind::Watch;
  st.travelMnum = stage_ == n ? plan_.firstMnum : plan_.travelMnum;
  // The watch speed is the measurement feed rate unless the lock profile
  // sets one (dial speeds document, stage 6).
  st.speedMnps = settings_.isSet(Key::FinalMnps) ? settings_.get(Key::FinalMnps)
                                                 : settings_.get(Key::FeedMnps);
  return st;
}

// Phase 2. Every wheel is parked opposite the contact region with a Reset
// against the opening direction, so that the turn into the region and the
// readings move no wheel (Blaze p. 28; dialing-procedure.md, "The four
// moves"). Each reading then starts from the middle of the region and turns
// toward one side of it.
ProcStep Procedure::regionStep() const {
  SAFECRACKER_ASSERT(side_ >= 0 && side_ <= 1);
  const DialSequence seq = sequence();
  const int32_t mid = middle(seq);
  if (!parked_) {
    return goTo(seq.park(seq.outOfTheWay(mid)));
  }
  if (!atMid_) {
    // The first turn into the region goes the opening way. Later returns
    // are shorter than the reading's travel and take the shorter way.
    return goTo(entered_ ? DialMove{mid, 0, 0} : seq.toContactRegion(mid));
  }
  const int32_t span = settings_.get(Key::CrSpanMnum);
  ProcStep st{};
  st.kind = ProcStep::Kind::Reading;
  st.side = side_;
  st.travelMnum = side_ == 0 ? -span : span;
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
      return regionStep();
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
  if (phase_ == Phase::ContactRegion) {
    SAFECRACKER_ASSERT(!atMid_);
    if (!parked_) {
      parked_ = true;
    } else {
      entered_ = true;
      atMid_ = true;
    }
    return;
  }
  if (phase_ == Phase::WheelCount) {
    SAFECRACKER_ASSERT(stage_ == 0);
    stage_ = 1;
    int32_t rise = torque_.unmToCounts(settings_.get(Key::CountRiseUnm));
    rise = rise < 1 ? 1 : rise;
    counter_.begin(static_cast<int32_t>(settings_.get(Key::LcRefTare)), rise);
    countStarted_ = false;
    return;
  }
  const int n = wheels_;
  SAFECRACKER_ASSERT(stage_ < n || stage_ == n + 1);
  ++stage_;
  if (stage_ == n && plan_.firstMnum == 0) {
    ++stage_;  // the last number lies before the watch zone
  }
  if (stage_ == n || stage_ == n + 2) {
    beginWatch();
  }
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
  const int n = wheels_;
  SAFECRACKER_ASSERT(phase_ == Phase::Trials || phase_ == Phase::LastNumber);
  SAFECRACKER_ASSERT(stage_ == n || stage_ == n + 2);
  // The turn ended at the hard stop of the retracted bolt, or at the end of
  // the watch zone without one.
  if (final_.stopped()) {
    endTrial(true, seq);
  } else if (stage_ == n && plan_.rapid) {
    ++stage_;  // on to the start of the zone
  } else {
    endTrial(false, seq);
  }
}

// Reports the trial combination, then ends the run, dials the next one or
// goes on to the next phase.
void Procedure::endTrial(bool opened, uint32_t seq) {
  out_.trial(phase_ == Phase::Trials ? kPhaseTrials : kPhaseLastNumber, combo_,
             wheels_, opened, opened ? units_.mdegToMnum(final_.stopMdeg()) : 0,
             seq);
  if (opened) {
    opened_ = true;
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

void Procedure::readingDone(const ReadingOutcome& o) {
  const int n = settings_.get(Key::ReadingsPerPoint);
  SAFECRACKER_ASSERT(phase_ == Phase::ContactRegion && atMid_);
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  SAFECRACKER_ASSERT(index_ >= 0 && index_ < kMaxReadings);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  out_.reading(side_, index_, o.fit, o.ok,
               o.ok ? units_.mdegToMnum(o.breakpointMdeg) : 0, o.seq);
  atMid_ = false;
  if (o.ok) {
    cp_[side_][index_++] = o.breakpointMdeg;
    repeats_ = 0;
  } else if (!o.contact || ++repeats_ > kMaxRepeats) {
    // Hold and ask on the dashboard. A reading that found no contact point
    // is not repeated: the same move would end the same way, and a CNC
    // controller reports a probing move that met nothing at once (Grbl alarm
    // 5, LinuxCNC G38.2, Klipper "No trigger on probe after full movement").
    // A reading whose fit is rejected is repeated first (kMaxRepeats).
    repeats_ = 0;
    out_.event("reading_rejected", o.seq);
    hold_ = kHoldReadingRejected;
    return;
  }
  if (index_ >= n) {
    index_ = 0;
    ++side_;
  }
  if (side_ < 2) {
    return;
  }
  // Keep the median of the readings on each side.
  leftMnum_ = units_.mdegToMnum(median(cp_[0], n));
  rightMnum_ = units_.mdegToMnum(median(cp_[1], n));
  regionKnown_ = true;
  out_.position(middle(sequence()), leftMnum_, rightMnum_, o.seq);
  enter(Phase::WheelCount);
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
  SAFECRACKER_ASSERT(stage_ == 0 || stage_ == 1);
  const DialSequence seq = sequence();
  if (stage_ == 0) {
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
  SAFECRACKER_ASSERT(phase_ == Phase::WheelCount && stage_ == 1);
  if (!countStarted_) {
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
    countStarted_ = true;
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
  SAFECRACKER_ASSERT(phase_ == Phase::WheelCount && stage_ == 1);
  const DialSequence dial = sequence();
  const WheelCountResult r = counter_.result();
  const bool measure = settings_.get(Key::CountWheels) != 0;
  const int profile = settings_.get(Key::Wheels);
  wheels_ = r.clear && measure ? r.wheels : profile;

  int32_t unm[kCountTurns];
  for (int t = 0; t < kCountTurns; ++t) {
    const int32_t c = r.level[t];
    unm[t] = c < 0 ? -torque_.countsToUnm(-static_cast<int64_t>(c))
                   : torque_.countsToUnm(c);
  }
  int32_t pick[kMaxWheels] = {};
  const int32_t park = countParkMnum(dial);
  for (int i = 0; i < r.wheels; ++i) {
    // Hundredths of a turn against the opening direction, as a dial number.
    const int64_t off =
        static_cast<int64_t>(r.pickupCturn[i]) * (dial.fullMnum() / kCountBins);
    pick[i] = dial.wrap(park - dial.openDir() * off);
  }
  out_.wheelCount(wheels_, r.clear ? r.wheels : 0, park, unm, kCountTurns, pick,
                  r.pickupFound, seq);
  afterCount();
  if (r.clear && !measure && r.wheels != profile) {
    hold_ = kHoldWheelCount;
  }
}

// On to the next phase. The last number is searched once every other number
// is known; phases 4 to 7, which find them, are not written.
void Procedure::afterCount() {
  int known = 0;
  for (int i = 0; i < wheels_; ++i) {
    known += isKnown_[i] ? 1 : 0;
  }
  enter(known == wheels_ - 1 ? Phase::LastNumber : Phase::Done);
}

}  // namespace safecracker
