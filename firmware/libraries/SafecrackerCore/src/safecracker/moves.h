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
//  - The last number lies before the watch zone: a rapid move to the start
//    of the zone, then the zone is watched.
//  - It lies inside the zone, in the contact region or before it: the rest
//    of the zone is watched from there.
//  - It lies inside the zone past the contact region: the rest of the zone
//    is watched from there, and if no hard stop came, the dial goes on at
//    the rapid speed to the start of the zone and the whole zone is watched.
//    The lock can only open after the dial has passed the contact region
//    (Blaze 2004 pp. 9-10), which from there is most of a turn away. The
//    first part is watched all the same, so that no travel inside the zone
//    is ever at the rapid speed.
struct FinalTurnPlan {
  int32_t firstMnum = 0;   // watched travel from the last number; 0: none
  bool rapid = false;      // then toStart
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

// The watched part of a Final turn. The turn ends when the load is as far
// from the reference tare value as the stop level: the dial has met the hard
// stop of the retracted bolt (S&G: "until it comes to a positive stop,
// indicating the bolt has retracted"). The level lies between the highest
// running torque of the run and the torque limit, so a wrong combination
// passes the drive cam gate below it and an opening stays below the limit.
class FinalTurn {
 public:
  // The stop level, as a distance from the reference tare value in load cell
  // counts: halfway between the two. Preliminary and without a source; the
  // first logged opening sets it.
  static int32_t level(int32_t runningPeakCounts, int32_t limitCounts);

  void begin(int32_t tareCounts, int32_t levelCounts);
  // One good sample of the turn. True when the move must stop now.
  bool sample(const Sample& s);
  // The turn met the hard stop.
  bool stopped() const { return stopped_; }
  // The dial angle of the sample that ended the turn.
  int32_t stopMdeg() const { return stopMdeg_; }

 private:
  int32_t tare_ = 0;
  int32_t level_ = 0;
  bool watching_ = false;
  bool stopped_ = false;
  int32_t stopMdeg_ = 0;
};

}  // namespace safecracker
