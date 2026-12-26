// The manipulation procedure as a sequencer: it decides the next step, and
// the state machine carries it out. Design: docs/firmware-architecture.md,
// "Manipulation procedure". Dialing rules and their sources:
// docs/firmware/dialing-procedure.md.
//
// The state machine asks step() what to do, commands the move, and reports
// back with moveDone(), readingDone() or watchDone(). This class commands no
// motion and reads no clock, so every phase can be tested with scripted
// readings.
//
// Written so far:
//  - phase 1, Trial combinations: each combination of the run's list is
//    dialed and ended with a Final turn;
//  - phase 2, Contact region: all wheels parked opposite the contact region,
//    then the readings at its middle;
//  - phase 3, Wheel count: all wheels parked, six turns the other way, and
//    the rises in running torque counted (wheel_count.h);
//  - phase 4, Mapping: the contact region read with the wheels on each of 40
//    numbers round the dial, and the low point of that graph;
//  - phase 5, Narrowing: the same at the 11 numbers round the low point,
//    which gives the gate number (low_point.h);
//  - phase 6, Wheel identification: one test combination for each wheel
//    whose number is not known, with that wheel moved off the gate number;
//    the one whose contact region widens again owns it (wheel_id.h);
//  - phase 7, Remaining wheels: the found wheel stays on its gate, and
//    phases 4 to 6 run again for the next gate;
//  - phase 8, Last number: once every number but one is known, trial
//    combinations with the last one at 40 places round the dial.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/hal.h"
#include "safecracker/low_point.h"
#include "safecracker/moves.h"
#include "safecracker/protocol.h"
#include "safecracker/reading.h"
#include "safecracker/run_store.h"
#include "safecracker/settings.h"
#include "safecracker/slip_check.h"
#include "safecracker/wheel_count.h"

namespace safecracker {

// Repeats of a reading whose fit is rejected, before the robot holds and
// asks. Marlin retries a failed bed levelling as often (G29_MAX_RETRIES 3),
// and Voron's Klipper configuration sets samples_tolerance_retries to 3;
// Klipper's own default is 0. A reading that found no contact point is not
// repeated (Procedure::readingDone).
constexpr int32_t kMaxRepeats = 3;
// The shortest free-running line of a repeated reading: the shortest one the
// short back-off review refits a logged reading with (1.5 degrees). A
// reading's baseline takes the first degree of it (reading.h).
constexpr int32_t kMinBackoffMdeg = 1500;
// Defer (run setting rd_defer): the position at which this many positions in
// a row have failed is not deferred, and the robot holds. The dashboard
// design document's rule ("When a reading fails", option C): "Escalates to
// Hold after 3 consecutive rejected positions, or when a deferred retry
// fails". OpenPnP's test branch disables a feeder after 3 failed cycles
// (same section).
constexpr int kDeferInRow = 3;
// The most readings at one position on one side (setting rd_per_pt).
constexpr int kMaxReadings = 9;
// Cause of a hold the procedure asks for, sent as `why` with the Holding and
// Held state lines (machine.h, kHoldCommand).
constexpr char kHoldReadingRejected[] = "reading_rejected";
// The result of a reading whose fit gave a contact point that one of the
// false-contact checks then rejected, sent as `fit` in the `reading` event
// (Procedure::checkShape).
constexpr char kFitLineCheck[] = "line_check";
constexpr char kFitSlopeCheck[] = "slope_check";
// The run is set to go on with the lock profile's wheel count, and the six
// turns gave another one: "A measured value disagrees with your override:
// hold, and ask on the dashboard" (design, user requirement U6). Resume goes
// on with the profile's count.
constexpr char kHoldWheelCount[] = "wheel_count";
// A Mapping or a Narrowing whose graph shows no low point: no position is
// narrower than the Mapping's high level. Resume maps the wheel pack again.
constexpr char kHoldNoLowPoint[] = "no_low_point";
// The test combinations of a Wheel identification do not show which wheel
// owns the gate: no test, or more than one, reads high. Resume dials the
// tests again.
constexpr char kHoldWheelUnclear[] = "wheel_unclear";
// Both contact points of a position have moved the same way from where the
// run first measured them: the dial has slipped against the motor, which the
// angle sensor on the motor cannot see (slip_check.h). The state machine
// clears the dial position, so Unhold is refused until Set zero, and the
// phase starts again from its first position, because the positions read
// since the slip may lie in the wrong place. The checkpoint stores no hold
// for it (kProcedureHoldNone): a restored run starts the phase again, after
// the Set zero that the lost dial position asks for.
constexpr char kHoldDialSlip[] = "dial_slip";
// The most trial combinations the run's list holds. A size of the list in
// memory and nothing more: no source sets it.
constexpr int kMaxTrials = 16;
// Phase 8 tries the last number in two passes round the dial. The first is
// the Sparrows manual's "You test from 0-100 in 2 1/2 increments" (p. 9): 40
// places, the fortieths of a turn, which open a lock whose dialing tolerance
// is +-1.25 or wider. Locks range "between +-.75 and +-1.25 in each dialed
// number, depending on the lock model" (Blaze 2004, p. 5), and on a +-0.75
// lock the 2.5 steps miss 2 gate positions in 5. The second pass tries the
// 40 places halfway between, so the two together step 1.25 and open any
// lock of +-0.625 or wider (docs/firmware/procedures.md, "Searching the last
// number").
constexpr int kLastNumberPass = 40;
constexpr int kLastNumberTrials = 2 * kLastNumberPass;
// Mapping reads the contact region at "40 positions, at intervals of 2.5
// dial graduations (e.g., at 0, 2.5, 5, 7.5, 10, 12.5, etc)" (Blaze 2004,
// p. 28): fortieths of a turn.
constexpr int kMapPositions = 40;
// Narrowing reads "the eleven graduated dial positions +-5 from the
// identified low point" (Blaze p. 28): hundredths of a turn, 5 either side.
constexpr int kNarrowPositions = 11;
static_assert(kMapPositions <= kMaxGraph, "a graph holds the Mapping");
static_assert(kMapPositions <= 64 && kNarrowPositions <= 64,
              "one bit for each position in Procedure::deferred_");
// Wheel identification moves the wheel under test this many hundredths of a
// turn off the gate number: "the test number is spaced ten digits from the
// true number, i.e., 26 or 46" (US 4,905,490, a dial with 100 graduations).
constexpr int kTestOffsetCturn = 10;
// The phases as the design numbers them, sent with each `trial`, `position`
// and `low_point` event.
constexpr int kPhaseTrials = 1;
constexpr int kPhaseContactRegion = 2;
constexpr int kPhaseMapping = 4;
constexpr int kPhaseNarrowing = 5;
constexpr int kPhaseWheelId = 6;
constexpr int kPhaseLastNumber = 8;
// The phase number sent with the `trial` and `position` events of a Manual
// cycle: a step of the procedure that a Manual-mode command runs on its own,
// outside a run, whose phases the design numbers from 1.
constexpr int kPhaseManual = 0;

// The steps of the procedure that a Manual-mode command runs on its own
// (docs/firmware-architecture.md, "Manual cycles"): one trial combination
// with its Final turn, one position, or the wheel count. A CNC control runs
// a stored probing cycle the same way from its manual data input.
enum class Cycle : uint8_t { None, Trial, Position, WheelCount };
static_assert(kMaxCombination == kMaxWheels, "one number for each wheel");

// Dial numbers for dial angles. The state machine knows the dial position.
class DialUnits {
 public:
  virtual ~DialUnits() = default;
  // The dial number at the opening index, in thousandths of a number, for a
  // cumulative dial angle in 0.001 degree.
  virtual int32_t mdegToMnum(int32_t mdeg) const = 0;
  // Angle travel after a reversal before samples count again, in 0.001
  // degree: the reversal zone. It is longer when the dial angle comes from
  // the step count (Machine::reversalMdeg).
  virtual int32_t reversalMdeg() const = 0;
};

// Torque in load cell counts, which only the state machine can convert.
class TorqueLevels {
 public:
  virtual ~TorqueLevels() = default;
  // The torque limit, as a distance from the reference tare value: the limit
  // is measured from that value (sampler.h).
  virtual int32_t torqueLimitCounts() const = 0;
  // A torque in micronewton metres, as load cell counts, and back.
  virtual int32_t unmToCounts(int64_t unm) const = 0;
  virtual int32_t countsToUnm(int64_t counts) const = 0;
};

// What the state machine does next.
struct ProcStep {
  enum class Kind : uint8_t {
    GoToNumber,  // the move "Go to number", at the rapid speed
    Reading,     // the move "Reading", at the measurement feed rate
    Watch,       // a watched travel: the watched part of the move "Final
                 // turn", or the six turns of the wheel count
    Hold,        // hold the run and ask on the dashboard
    Complete,    // the procedure is finished
  };
  Kind kind = Kind::Complete;
  // GoToNumber: the dial number in thousandths, the direction (0: the
  // shorter way) and the full turns before it, as the `goto` command.
  int32_t mnum = 0;
  int32_t dir = 0;
  int32_t turns = 0;
  // Reading: the side of the contact region (0 left, 1 right).
  int side = 0;
  // Reading and Watch: the travel in thousandths of a dial number, negative
  // toward lower numbers.
  int32_t travelMnum = 0;
  // Watch: the speed in thousandths of a number per second; the state
  // machine never turns faster than the rapid speed. Every sample of the
  // move goes to watchSample().
  int32_t speedMnps = 0;
  // Hold: the cause.
  const char* why = nullptr;
};

// The outcome of the reading that step() asked for.
struct ReadingOutcome {
  bool contact = false;        // the load rose by the stop setting
  bool ok = false;             // the fit gave a contact point
  const char* fit = "";        // the fit's status name, for the host
  int32_t breakpointMdeg = 0;  // the contact point, when ok
  uint32_t seq = 0;            // the newest sample's sequence number
  uint32_t firstSeq = 0;       // the first sample of the reading's move
  ReadingShape shape = {};     // the fit's lines and the confirmation travel
  int32_t noiseCounts = 0;     // the load cell noise of the run's tare; 0:
                               // not known
};

// The procedure's part of the checkpoint (checkpoint.h, ProcedureBlock):
// its layout version and its length. docs/firmware/dialing-procedure.md,
// "What a checkpoint must hold", has the layout.
constexpr uint16_t kProcedureBlockVersion = 1;
constexpr size_t kProcedureBlockBytes = 626;
static_assert(kProcedureBlockBytes <= kProcedureBlockMax,
              "the checkpoint has room for the procedure's block");
// The hold the procedure was asking for, as the block stores it.
constexpr uint8_t kProcedureHoldNone = 0;
constexpr uint8_t kProcedureHoldReadingRejected = 1;
constexpr uint8_t kProcedureHoldNoLowPoint = 2;
constexpr uint8_t kProcedureHoldWheelUnclear = 3;
constexpr uint8_t kProcedureHoldWheelCount = 4;

struct ProcedureSaved;

class Procedure : public ProcedureCheck {
 public:
  Procedure(const Settings& settings, Reporter& out, const DialUnits& units,
            const TorqueLevels& torque);

  // The checkpoint. save() can be called whenever the motor is still. A
  // position or a trial combination that was not finished is not stored:
  // "a run resumes at the first unfinished position" (design, "Checkpoints
  // and resume").
  //  - save() fills `b` with the run's progress: the phase and the place
  //    in it, everything the phases have found, the positions Defer has
  //    left out, the hold being asked for, and the run's list of trial
  //    combinations.
  //  - accepts() says whether restore() can take `b`. It changes nothing
  //    and does not depend on the settings (run_store.h, planResume).
  //  - restore() puts the procedure where save() left it, with the run's
  //    settings already back in force. step() then gives the first move of
  //    the unfinished position or trial combination, or the hold that was
  //    being asked for. False, with nothing changed: accepts() refuses the
  //    block, or one of its dial numbers is not on the dial of the settings.
  void save(ProcedureBlock& b) const;
  bool accepts(const ProcedureBlock& b) const override;
  bool restore(const ProcedureBlock& b);

  // The run's list of trial combinations (phase 1), in thousandths of a
  // number. The list stays until it is cleared, as the run settings do.
  // False: the list is full, or the count is not 2 to kMaxCombination.
  bool addTrial(const int32_t* mnum, int count);
  void clearTrials() { trialCount_ = 0; }
  int trialCount() const { return trialCount_; }
  // Why a run cannot start with the present settings and list, as the
  // reason of the refused Start, or nullptr.
  const char* startRefusal() const;

  // Why the Manual cycle `c` cannot start with the numbers `mnum` (one per
  // wheel, in thousandths of a number; none for the wheel count) and the
  // present settings, as the reason of the refused command, or nullptr. The
  // reasons are those of a refused Start.
  const char* cycleRefusal(Cycle c, const int32_t* mnum, int count) const;
  // A Manual cycle starts. step() then gives its moves, and Complete at its
  // end, or Hold with the cause where a run would hold. Its `trial`,
  // `position` and `wheel_count` events are those of a run, with phase
  // kPhaseManual. The run's list of trial combinations is left as it is.
  void startCycle(Cycle c, const int32_t* mnum, int count);
  // The Manual cycle has ended, completed or not.
  void endCycle();
  Cycle cycle() const { return cycle_; }

  // A run starts.
  void start();
  // The run goes on after a hold: the interrupted side of a position starts
  // again with a reading from the middle of the contact region, and an
  // interrupted trial combination is dialed again from its Reset.
  void resume();
  // What the state machine does now. The same answer until moveDone(),
  // readingDone() or watchDone() reports the step's end.
  ProcStep step() const;
  // The GoToNumber of step() has ended at its target.
  void moveDone();
  // The Reading of step() has ended. Reports it to the host, then repeats
  // it, moves on to the next reading, completes the position or asks for a
  // hold.
  void readingDone(const ReadingOutcome& o);
  // One good sample of the Watch of step(). True: the dial has met the hard
  // stop and the move must stop now.
  bool watchSample(const Sample& s);
  // The Watch of step() has ended, at the hard stop or at the end of its
  // travel. Reports the trial combination or the wheel count to the host.
  void watchDone(uint32_t seq);
  // The wheel count the run goes on with: the lock profile's until phase 3
  // has measured one.
  int wheels() const { return wheels_; }
  // The hold with the cause wheel_count offers two counts: the lock
  // profile's and the measured one ("A measured value disagrees with your
  // override: hold, and ask on the dashboard", design, U6). True when the
  // run is held for that cause and `wheels` is one of the two: the run then
  // goes on with it after resume(), and the `wheel_count` event is sent
  // again with the count in use. Without this call, resume() goes on with
  // the profile's count.
  bool chooseCount(int wheels, uint32_t seq);

  // The number found for wheel `k`, 1 to the wheel count. Phase 6 calls it
  // for each gate it identifies; the tests call it to start from a state.
  void know(int k, int32_t mnum);
  // The number found for wheel `k`. False: none yet.
  bool known(int k, int32_t& mnum) const {
    if (k < 1 || k > wheels_ || !isKnown_[k - 1]) {
      return false;
    }
    mnum = known_[k - 1];
    return true;
  }
  // A Final turn of this run ended at the hard stop.
  bool opened() const { return opened_; }
  // The gate number the last Narrowing found, in thousandths of a number.
  // False: none yet.
  bool gate(int32_t& mnum) const {
    mnum = gateMnum_;
    return gateKnown_;
  }

 private:
  // The checkpoint stores the phase by these values (procedure_block.cpp):
  // a change to them is a new kProcedureBlockVersion.
  enum class Phase : uint8_t {
    Trials = 0,
    ContactRegion = 1,
    WheelCount = 2,
    Mapping = 3,
    Narrowing = 4,
    WheelId = 5,
    LastNumber = 6,
    Done = 7
  };
  // The steps of a trial combination (phases 1 and 8): the Go to number of
  // each wheel, then the parts of the Final turn (moves.h, FinalTurnPlan).
  enum class TrialStep : uint8_t {
    Dial,       // the Go to number of the wheel `dialed_`
    WatchLast,  // the watched travel from the last number
    ToZone,     // the rapid move to the start of the watch zone
    WatchZone   // the watched travel of the zone
  };
  // The steps of a position (phases 2, 4, 5 and 6): the wheels are dialed,
  // the dial turns into the middle of the contact region, and each reading
  // then turns from its start toward one side of the region
  // (dialing-procedure.md, "The four moves" and "Short back-off").
  enum class PositionStep : uint8_t {
    Dial,     // the move `dialed_` of the moveCount_ that dial the wheels
    Enter,    // the first turn into the region, the opening way
    ToStart,  // the move to where the next reading starts
    Read      // the reading
  };
  // The steps of the wheel count (phase 3).
  enum class CountStep : uint8_t {
    Park,       // the wheels are parked
    TurnStart,  // the six turns have begun; their first sample has not come
    Turns       // the samples of the turns are counted
  };

  DialSequence sequence() const;
  const char* combinationRefusal(const int32_t* mnum, int count) const;
  const char* settingsRefusal() const;
  void resetRun();
  int32_t middle(const DialSequence& seq) const;
  void capture(ProcedureSaved& v) const;
  void apply(const ProcedureSaved& v);
  bool fitsDial(const ProcedureSaved& v) const;
  uint8_t holdCode() const;
  void setHold(uint8_t code);
  void enter(Phase p);
  void beginTrial();
  void beginWatch();
  void endTrial(bool opened, uint32_t seq);
  int trialsInPhase() const;
  void watchZone(const DialSequence& seq, int32_t& startMnum,
                 int32_t& regionMnum, int32_t& zoneMnum) const;
  ProcStep trialStep() const;
  ProcStep watchStep(int32_t travelMnum) const;
  void trialMoveDone();
  // A position: the wheels dialed to their numbers, the turn into the
  // contact region, and the readings of both contact points. Phases 2, 4
  // and 5 are made of positions.
  bool atPositions() const;
  int positionsInPhase() const;
  int32_t positionMnum(const DialSequence& seq) const;
  void beginPosition();
  ProcStep positionStep() const;
  void positionMoveDone();
  int32_t backoffMdeg() const;
  const char* checkShape(const ReadingOutcome& o, FitReport& report) const;
  void afterReading(uint32_t seq);
  bool deferPosition(uint32_t seq);
  int deferredCount() const;
  int deferPhase() const;
  int wheelUnderTest() const;
  void afterPosition(uint32_t seq);
  int32_t readingStart(const DialSequence& seq, int32_t& travelMnum) const;
  void positionDone(int32_t leftMnum, int32_t rightMnum, uint32_t seq);
  bool slipped(int32_t leftMnum, int32_t rightMnum, uint32_t seq);
  void endMapping(uint32_t seq);
  void endNarrowing(uint32_t seq);
  void chooseTestNumbers();
  void endWheelId(uint32_t seq);
  void nextGate();
  void noLowPoint(int phase, const LowPoint& lp, uint32_t seq);
  ProcStep countStep() const;
  int32_t countParkMnum(const DialSequence& seq) const;
  void countSample(const Sample& s);
  void endCount(uint32_t seq);

  const Settings& settings_;
  Reporter& out_;
  const DialUnits& units_;
  const TorqueLevels& torque_;

  // The run's list of trial combinations.
  int32_t trials_[kMaxTrials][kMaxCombination] = {};
  int8_t trialLen_[kMaxTrials] = {};
  int trialCount_ = 0;

  Phase phase_ = Phase::Done;
  // The Manual cycle in course, and the numbers it was given.
  Cycle cycle_ = Cycle::None;
  int32_t cycleMnum_[kMaxCombination] = {};
  int wheels_ = kMinWheels;
  bool opened_ = false;
  const char* hold_ = nullptr;  // cause of the hold asked for, or nullptr

  // The trial combination being dialed (phases 1 and 8).
  int trialIndex_ = 0;
  int32_t combo_[kMaxCombination] = {};
  DialMove moves_[kMaxCombination];
  FinalTurnPlan plan_;
  TrialStep trialStep_ = TrialStep::Dial;
  // The moves of moves_ carried out while a trial combination or a
  // position dials the wheels.
  int dialed_ = 0;
  FinalTurn final_;
  // The highest rise above its baseline of the watched parts of this
  // trial's Final turn, in load cell counts; -1 while no baseline is known.
  int32_t trialPeak_ = -1;
  // The largest distance of those parts' baselines from the reference tare
  // value, in load cell counts; -1 while no baseline is known.
  int32_t trialBase_ = -1;

  // The position being read (phases 2, 4, 5 and 6). Its moves are in moves_,
  // and dialed_ counts those carried out.
  PositionStep posStep_ = PositionStep::Dial;
  int posIndex_ = 0;   // which position of the phase
  int moveCount_ = 0;  // moves that dial the wheels to their numbers
  int side_ = 0;
  int index_ = 0;
  int repeats_ = 0;
  int32_t cp_[2][kMaxReadings] = {};
  // Short back-off. The next reading on this side only locates the contact
  // point, and the median leaves it out.
  bool locating_ = false;
  // The contact point the next reading on each side starts before: the last
  // position's, then this position's locating reading. Not known at the
  // start of a run, after a hold, and after a locating reading is rejected:
  // the reading then starts from the middle of the region.
  bool expectKnown_[2] = {};
  int32_t expectMnum_[2] = {};
  // False-contact checks. The rising slope of each kept reading, in load
  // cell counts per degree, and the earlier slope the next reading on each
  // side is held against: the median of the last position's, and until a
  // position is complete the first accepted reading's. 0: none yet.
  int32_t slope_[2][kMaxReadings] = {};
  int32_t slopeRef_[2] = {};
  // Defer. One bit for each position of the phase that was left out and is
  // still to be read again; how many positions in a row have failed; and
  // whether the phase is reading its deferred positions again.
  uint64_t deferred_ = 0;
  int failedInRow_ = 0;
  bool redo_ = false;
  // The dial slip check: the run's positions, phase 2 on.
  SlipCheck slip_;
  bool regionKnown_ = false;
  int32_t leftMnum_ = 0;  // the contact points phase 2 found
  int32_t rightMnum_ = 0;

  // The graphs of contact region widths (phases 4 and 5), in thousandths of
  // a number, and what they gave.
  int32_t mapWidth_[kMapPositions] = {};
  int32_t narrowWidth_[kNarrowPositions] = {};
  int32_t highWidth_ = 0;      // the Mapping's high level
  int32_t spreadWidth_ = 0;    // and its median absolute deviation
  int32_t lowMnum_ = 0;        // the Mapping's low point
  int32_t narrowMidMnum_ = 0;  // the middle one of the Narrowing's numbers
  bool gateKnown_ = false;
  int32_t gateMnum_ = 0;   // the gate number the Narrowing gave
  int32_t gateWidth_ = 0;  // and the Narrowing's narrowest width

  // Wheel identification (phase 6): the wheels under test, wheel 1 first,
  // as indexes from 0, and the width each test gave, by wheel. The wheel
  // under test goes on testMnum_, or on otherMnum_ when it is the last wheel
  // and a reading would push it from testMnum_.
  int idWheel_[kMaxWheels] = {};
  int idCount_ = 0;
  int32_t idWidth_[kMaxWheels] = {};
  bool idTested_[kMaxWheels] = {};
  int32_t testMnum_ = 0;
  int32_t otherMnum_ = 0;

  // The wheel count (phase 3).
  CountStep countStep_ = CountStep::Park;
  WheelCount counter_;
  // What the last wheel count gave, for the event chooseCount() sends.
  int measuredWheels_ = 0;  // 0: no clear count
  int32_t countParkMnum_ = 0;
  int32_t countUnm_[kCountTurns] = {};
  int32_t countPickMnum_[kMaxWheels] = {};
  bool countPickFound_[kMaxWheels] = {};
  int32_t countFromMdeg_ = 0;  // the dial angle of the turns' first sample
  int32_t countLeadMdeg_ = 0;  // and its travel from the parked number

  // Numbers found so far, by wheel.
  bool isKnown_[kMaxCombination] = {};
  int32_t known_[kMaxCombination] = {};
};

}  // namespace safecracker
