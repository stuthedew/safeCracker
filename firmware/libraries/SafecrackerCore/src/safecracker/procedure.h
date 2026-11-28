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
//  - phase 8, Last number: once every number but one is known, trial
//    combinations with the last one at 40 places round the dial.
// Phases 4 to 7 are not written yet. Until they are, nothing in the firmware
// supplies the known numbers (know()), so a run ends after phase 3.
#pragma once
#include <stdint.h>

#include "safecracker/hal.h"
#include "safecracker/moves.h"
#include "safecracker/protocol.h"
#include "safecracker/settings.h"
#include "safecracker/wheel_count.h"

namespace safecracker {

// Repeats of a reading whose fit is rejected, before the robot holds and
// asks. Marlin retries a failed bed levelling as often (G29_MAX_RETRIES 3),
// and Voron's Klipper configuration sets samples_tolerance_retries to 3;
// Klipper's own default is 0. A reading that found no contact point is not
// repeated (Procedure::readingDone).
constexpr int32_t kMaxRepeats = 3;
// The most readings at one position on one side (setting rd_per_pt).
constexpr int kMaxReadings = 9;
// Cause of a hold the procedure asks for, sent as `why` with the Holding and
// Held state lines (machine.h, kHoldCommand).
constexpr char kHoldReadingRejected[] = "reading_rejected";
// The run is set to go on with the lock profile's wheel count, and the six
// turns gave another one: "A measured value disagrees with your override:
// hold, and ask on the dashboard" (design, user requirement U6). Resume goes
// on with the profile's count.
constexpr char kHoldWheelCount[] = "wheel_count";
// The most trial combinations the run's list holds. A size of the list in
// memory and nothing more: no source sets it.
constexpr int kMaxTrials = 16;
// Phase 8 tries the last number at this many places round the dial: "You
// test from 0-100 in 2 1/2 increments" (Sparrows manual p. 9), which is 40
// on a dial with 100 graduations.
constexpr int kLastNumberTrials = 40;
// The phases as the design numbers them, sent with each `trial` event.
constexpr int kPhaseTrials = 1;
constexpr int kPhaseLastNumber = 8;
static_assert(kMaxCombination == kMaxWheels, "one number for each wheel");

// Dial numbers for dial angles. The state machine knows the dial position.
class DialUnits {
 public:
  virtual ~DialUnits() = default;
  // The dial number at the opening index, in thousandths of a number, for a
  // cumulative dial angle in 0.001 degree.
  virtual int32_t mdegToMnum(int32_t mdeg) const = 0;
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
};

class Procedure {
 public:
  Procedure(const Settings& settings, Reporter& out, const DialUnits& units,
            const TorqueLevels& torque);

  // The run's list of trial combinations (phase 1), in thousandths of a
  // number. The list stays until it is cleared, as the run settings do.
  // False: the list is full, or the count is not 2 to kMaxCombination.
  bool addTrial(const int32_t* mnum, int count);
  void clearTrials() { trialCount_ = 0; }
  int trialCount() const { return trialCount_; }
  // Why a run cannot start with the present settings and list, as the
  // reason of the refused Start, or nullptr.
  const char* startRefusal() const;

  // A run starts.
  void start();
  // The run goes on after a hold: the interrupted reading starts again from
  // the middle of the contact region, and an interrupted trial combination
  // is dialed again from its Reset.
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

  // The number found for wheel `k`, 1 to the wheel count. Phases 6 and 7
  // will call it; until they are written only the tests do.
  void know(int k, int32_t mnum);
  // A Final turn of this run ended at the hard stop.
  bool opened() const { return opened_; }

 private:
  enum class Phase : uint8_t {
    Trials,
    ContactRegion,
    WheelCount,
    LastNumber,
    Done
  };

  DialSequence sequence() const;
  int32_t middle(const DialSequence& seq) const;
  void enter(Phase p);
  void beginTrial();
  void beginWatch();
  void endTrial(bool opened, uint32_t seq);
  int trialsInPhase() const;
  void watchZone(const DialSequence& seq, int32_t& startMnum,
                 int32_t& regionMnum, int32_t& zoneMnum) const;
  ProcStep trialStep() const;
  ProcStep regionStep() const;
  ProcStep countStep() const;
  int32_t countParkMnum(const DialSequence& seq) const;
  void countSample(const Sample& s);
  void endCount(uint32_t seq);
  void afterCount();

  const Settings& settings_;
  Reporter& out_;
  const DialUnits& units_;
  const TorqueLevels& torque_;

  // The run's list of trial combinations.
  int32_t trials_[kMaxTrials][kMaxCombination] = {};
  int8_t trialLen_[kMaxTrials] = {};
  int trialCount_ = 0;

  Phase phase_ = Phase::Done;
  int wheels_ = kMinWheels;
  bool opened_ = false;
  const char* hold_ = nullptr;  // cause of the hold asked for, or nullptr

  // The trial combination being dialed (phases 1 and 8).
  int trialIndex_ = 0;
  int32_t combo_[kMaxCombination] = {};
  DialMove moves_[kMaxCombination];
  FinalTurnPlan plan_;
  // 0 to wheels - 1: the Go to number for that wheel. Then the parts of
  // the Final turn (moves.h, FinalTurnPlan): wheels, the watched travel from
  // the last number; wheels + 1, the rapid move to the start of the watch
  // zone; wheels + 2, the watched travel of the zone.
  int stage_ = 0;
  FinalTurn final_;

  // The contact region (phase 2).
  bool parked_ = false;   // every wheel is parked opposite the region
  bool entered_ = false;  // the dial has turned into the region since
  bool atMid_ = false;    // the dial is at the middle of the region
  int side_ = 0;
  int index_ = 0;
  int repeats_ = 0;
  int32_t cp_[2][kMaxReadings] = {};
  bool regionKnown_ = false;
  int32_t leftMnum_ = 0;  // the contact points phase 2 found
  int32_t rightMnum_ = 0;

  // The wheel count (phase 3). stage_ 0: the wheels are being parked; 1: the
  // six turns.
  WheelCount counter_;
  bool countStarted_ = false;  // the first sample of the turns has come
  int32_t countFromMdeg_ = 0;  // its dial angle
  int32_t countLeadMdeg_ = 0;  // and its travel from the parked number

  // Numbers found so far, by wheel.
  bool isKnown_[kMaxCombination] = {};
  int32_t known_[kMaxCombination] = {};
};

}  // namespace safecracker
