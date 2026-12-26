// The moves every phase of the procedure is built from: Reset, Go to number
// and the Final turn. The fourth move, Reading, is reading.h. Rules and
// their sources: docs/firmware/dialing-procedure.md, "The dialing sequence"
// and "The four moves".
//
// Nothing here commands motion. DialSequence works out which turns dial a
// number onto a wheel, and FinalTurn says when the turn that opens the lock
// has met the hard stop.
#pragma once
#include <stdint.h>

#include "safecracker/hal.h"

namespace safecracker {

// Wheel counts the procedure handles. The six turns of the wheel count
// confirm up to 4 wheels (S&G Mechanical Safe Lock Guide, p. 11), and the
// Sparrows vault has a lever for "authentic two wheel safes" (manual p. 8).
constexpr int kMinWheels = 2;
constexpr int kMaxWheels = 4;
// Pickup tolerance: S&G treats a wheel picked up within 2 numbers of the
// last one as healthy (guide p. 11). In hundredths of a turn.
constexpr int32_t kPickupTolCturn = 2;

// One turn to a dial number, as ProcStep's GoToNumber carries it: the number
// in thousandths, the direction (+1 toward higher numbers, -1 toward lower)
// and the full turns before the part turn that reaches the number.
struct DialMove {
  int32_t mnum = 0;
  int32_t dir = 0;
  int32_t turns = 0;
};

// The Final turn of a trial combination, in up to three parts. Every part
// goes in the opening direction, and travel is negative toward lower
// numbers.
//  - The last number lies in the contact region or in the watch margin
//    before it: the rest of the zone is watched from there.
//  - It lies anywhere else: a rapid move to the start of the zone, then the
//    zone is watched. The lock can only open once the dial has reached the
//    contact region, because the bolt moves only when "the cam gate moves
//    under the lever nose" (Blaze 2004 pp. 9-10), and "The final turn runs
//    fast to 1 number before the contact region" (dial speeds document,
//    stage 6).
// The whole Final turn stays the pickup tolerance short of one turn from the
// last number, so the drive cam never picks the last wheel up again: the
// load would step up by that wheel's running torque. A lock whose last
// number obeys its maker's rule stops the dial before that. The rule keeps
// the last number out of the "forbidden zone", the part of the dial past the
// contact region (Blaze 2004 p. 15; Sparrows manual p. 11: "Never select
// 0 - 20 for the final number").
// Exactly one part is watched: firstMnum, or, with `rapid`, travelMnum.
struct FinalTurnPlan {
  int32_t firstMnum = 0;   // watched travel from the last number; 0: none
  bool rapid = false;      // otherwise toStart
  DialMove toStart;        // in the opening direction, no full turn
  int32_t travelMnum = 0;  // then the watched travel of the zone; 0: none
};

// The dialing sequence of one lock. Every source gives the same one: the
// last number is dialed against the opening direction, directions alternate
// from there back to the first number, and wheel k stops on its number the
// (wheels + 2 - k)th time it comes to the index (Blaze 2004 p. 15; S&G,
// AMSEC and Sparrows instructions; S&G four-wheel instructions).
class DialSequence {
 public:
  // `openDir` is the direction of the turn that opens the lock; `fullMnum`
  // is one turn in thousandths of a number (graduations x 1000).
  DialSequence(int wheels, int32_t openDir, int32_t fullMnum);

  int wheels() const { return wheels_; }
  // The direction in which wheel k is dialed. Wheel 1 carries the first
  // number and wheel wheels() the last (Blaze p. 15).
  int32_t wheelDir(int k) const;
  // Reset: wheels + 1 full turns, then on to the number, so that every wheel
  // is parked on it (Sparrows manual p. 1).
  DialMove reset(int32_t mnum, int32_t dir) const;
  // The Reset before readings with all wheels on one number: against the
  // opening direction, so that the turn into the contact region moves no
  // wheel (Blaze p. 28).
  DialMove park(int32_t mnum) const { return reset(mnum, -openDir_); }
  // Go to number for wheel k, 2 or higher, once wheel k - 1 is on its
  // number: the full turns pick up wheels wheels() down to k, and the part
  // turn carries wheel k to the number.
  DialMove wheelMove(int k, int32_t mnum) const;
  // The moves that dial a combination of wheels() numbers, first number
  // first: a Reset, then one Go to number for each further wheel. `out` has
  // room for wheels() moves.
  void combination(const int32_t* mnum, DialMove* out) const;
  // The turn from the last number to a number in the contact region: in the
  // opening direction and less than one turn, so no wheel moves.
  DialMove toContactRegion(int32_t mnum) const;
  // The Final turn after the last number `lastMnum`. The watch zone starts
  // at `startMnum` and is `zoneMnum` long in the opening direction, less
  // than a full turn: the lock stops the dial before that (S&G: "It will
  // not be a full revolution"). The contact region ends `regionMnum` into
  // the zone.
  FinalTurnPlan finalTurn(int32_t lastMnum, int32_t startMnum,
                          int32_t regionMnum, int32_t zoneMnum) const;
  // True when a reading with all wheels parked on `mnum` would move them:
  // the number lies within the reading's travel of `spanMnum` either side
  // of the middle, or within the pickup tolerance of it (Blaze p. 26).
  bool readingDisturbs(int32_t mnum, int32_t midMnum, int32_t spanMnum) const;
  // The number opposite the contact region, where the last wheel is parked
  // out of the way at such a position.
  int32_t outOfTheWay(int32_t midMnum) const;
  // The distance from one number to another going in the opening
  // direction: 0 up to one turn less 1.
  int32_t ahead(int32_t fromMnum, int32_t toMnum) const;
  // The dial number, 0 up to one turn less 1, of any count of thousandths.
  int32_t wrap(int64_t mnum) const;
  int32_t openDir() const { return openDir_; }
  int32_t fullMnum() const { return full_; }

 private:
  int wheels_;
  int32_t openDir_;
  int32_t full_;
};

// The watched part of a Final turn. The turn ends when the load has risen by
// the stop rise above the turn's own baseline: the dial has met the hard stop
// of the retracted bolt (S&G: "until it comes to a positive stop, indicating
// the bolt has retracted").
//  - The baseline is the mean load over the first degree of watched travel,
//    as in a reading (reading.h): Klipper's load cell probe "tares itself
//    with the current reading" when a move starts and measures its trigger
//    force "from that tare value", with a separate safety limit from the
//    reference tare value. Until the baseline is known, and always, the
//    torque limit is the safety stop.
//  - The stop rise is the run setting fin_stop_unm. Not set, it is half the
//    room between the baseline and the torque limit. That half has no
//    source and is preliminary: the first logged opening sets fin_stop_unm
//    (dialing-procedure.md, "How the Final turn sees the hard stop").
class FinalTurn {
 public:
  // A watched part starts. `riseCounts` is the stop rise in load cell
  // counts, or 0 for half the room below the torque limit, which is
  // `limitCounts` either side of `refTareCounts`.
  void begin(int32_t riseCounts, int32_t refTareCounts, int32_t limitCounts);
  // One sample of the turn, past the reversal zone. True when the move must
  // stop now.
  bool sample(const Sample& s);
  // The turn met the hard stop.
  bool stopped() const { return phase_ == Phase::Stopped; }
  // The dial angle of the sample that ended the turn.
  int32_t stopMdeg() const { return stopMdeg_; }
  // The stop rise in use, once the baseline is known; 0 before.
  int32_t riseCounts() const { return baseKnown() ? rise_ : 0; }
  // Whether the baseline is known.
  bool baseKnown() const {
    return phase_ == Phase::Watch || phase_ == Phase::Stopped;
  }
  // The highest rise above the baseline, either way, of the samples after
  // it: the load of a turn that met no stop, which fin_stop_unm must stay
  // above (dialing-procedure.md, "How large the rise is"). 0 before.
  int32_t peakCounts() const { return peak_; }
  // How far the baseline lies from the reference tare value, either way: the
  // torque limit leaves the stop rise and its overshoot the rest of its
  // room (dialing-procedure.md, "The ceiling"). 0 before it is known.
  int32_t baseOffsetCounts() const;

 private:
  enum class Phase : uint8_t {
    Idle,      // no watched part has started
    Baseline,  // the first degree: the mean load is the baseline
    Watch,     // waits for the load to rise by the stop rise
    Stopped    // it has: the turn met the hard stop
  };
  void baselineSample(const Sample& s);
  bool watchSample(const Sample& s);

  int32_t rise_ = 0;
  int32_t refTare_ = 0;
  int32_t limit_ = 0;
  Phase phase_ = Phase::Idle;
  int32_t baseStartMdeg_ = 0;
  int32_t baseN_ = 0;
  int64_t baseSum_ = 0;
  int32_t base_ = 0;
  int32_t peak_ = 0;
  int32_t stopMdeg_ = 0;
};

}  // namespace safecracker
