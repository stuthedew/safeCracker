// The manipulation procedure as a sequencer: it decides the next step, and
// the state machine carries it out. Design: docs/firmware-architecture.md,
// "Manipulation procedure".
//
// The state machine asks step() what to do, commands the move, and reports
// back with moveDone() or readingDone(). This class commands no motion and
// reads no clock, so every phase can be tested with scripted readings.
//
// Written so far: the readings at one position, the middle of the contact
// region (phase 2). The reset move and the other phases are not written yet.
#pragma once
#include <stdint.h>

#include "safecracker/protocol.h"
#include "safecracker/settings.h"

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

// Dial numbers for dial angles. The state machine knows the dial position.
class DialUnits {
 public:
  virtual ~DialUnits() = default;
  // The dial number at the opening index, in thousandths of a number, for a
  // cumulative dial angle in 0.001 degree.
  virtual int32_t mdegToMnum(int32_t mdeg) const = 0;
};

// What the state machine does next.
struct ProcStep {
  enum class Kind : uint8_t {
    GoToNumber,  // the move "Go to number", at the rapid speed
    Reading,     // the move "Reading", at the measurement feed rate
    Hold,        // hold the run and ask on the dashboard
    Complete,    // the procedure is finished
  };
  Kind kind = Kind::Complete;
  // GoToNumber: the dial number in thousandths, the direction (0: the
  // shorter way) and the full turns before it, as the `goto` command.
  int32_t mnum = 0;
  int32_t dir = 0;
  int32_t turns = 0;
  // Reading: the side of the contact region (0 left, 1 right), and the
  // travel in thousandths of a dial number, negative toward lower numbers.
  int side = 0;
  int32_t travelMnum = 0;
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
  Procedure(const Settings& settings, Reporter& out, const DialUnits& units);

  // A run starts.
  void start();
  // The run goes on after a hold: the interrupted step starts again.
  void resume();
  // What the state machine does now. The same answer until moveDone() or
  // readingDone() reports the step's end.
  ProcStep step() const;
  // The GoToNumber of step() has ended at its target.
  void moveDone();
  // The Reading of step() has ended. Reports it to the host, then repeats
  // it, moves on to the next reading, completes the position or asks for a
  // hold.
  void readingDone(const ReadingOutcome& o);

 private:
  const Settings& settings_;
  Reporter& out_;
  const DialUnits& units_;

  bool atMid_ = false;          // the dial is at the middle of the region
  bool done_ = false;           // the position is complete
  const char* hold_ = nullptr;  // cause of the hold asked for, or nullptr
  int side_ = 0;
  int index_ = 0;
  int repeats_ = 0;
  int32_t cp_[2][kMaxReadings] = {};
};

}  // namespace safecracker
