// The wheel count (phase 3): how many wheels the lock has, from the running
// torque of six turns. Rules and sources: docs/firmware/dialing-procedure.md,
// "3. Wheel count".
//
// S&G's technician procedure is the source (Mechanical Safe Lock Guide,
// p. 11): "Turn the dial right (clockwise) at least six times, stopping at 60
// on the last turn", then turn left; the drive cam picks up one more wheel
// each time the dial passes 60, "the fourth turn of the dial will reveal
// nothing" on a three-wheel lock, and "You should check another revolution
// of the dial to be sure you are not dealing with a four-wheel lock". The
// technician hears each pickup. The robot reads the running torque, which
// rises with each wheel the cam carries.
//
// Nothing here commands motion. The procedure parks the wheels, turns the
// dial and hands over every sample of the turns (procedure.h).
#pragma once
#include <stdint.h>

#include "safecracker/moves.h"

namespace safecracker {

// Turns of the count: the first carries no wheel, each later one carries one
// more, so six turns show the pickups of up to four wheels and one turn
// after them with no new one (S&G's extra revolution).
constexpr int kCountTurns = 6;
// The turns are read in hundredths of a turn, the unit of S&G's pickup
// tolerance (kPickupTolCturn): one number on a dial with 100 graduations.
constexpr int kCountBins = 100;
// Dial speed of the count, in 0.001 rev/s. A pickup is located to judge it
// against S&G's 2 hundredths of a turn, and a measurement is taken with a
// resolution of a quarter of the tolerance or better: ANSI/NCSL Z540.3
// "requires that the measurement's 'test uncertainty ratio' or TUR, shall be
// greater than or equal to 4:1" (NASA-HDBK-8739.19-4, section 3.5). Half a
// hundredth of a turn between samples at the load cell's 80 samples per
// second is 0.4 rev/s.
constexpr int32_t kCountSpeedMrps = 400;

struct WheelCountResult {
  // The rises gave a count the procedure handles (kMinWheels to kMaxWheels).
  bool clear = false;
  int wheels = 0;
  // Mean load of each turn in load cell counts, measured from the reference
  // tare value in the direction the load grows.
  int32_t level[kCountTurns] = {};
  // Where each pickup came, in hundredths of a turn after the parked number
  // (negative: before it), for pickup 1 to `wheels`. S&G: a healthy pickup
  // comes within 2 numbers after the last one; "ten to twelve numbers
  // before" is a fly that does not move.
  bool pickupFound[kMaxWheels] = {};
  int8_t pickupCturn[kMaxWheels] = {};
};

class WheelCount {
 public:
  // The six turns start. `minRiseCounts` is the smallest rise from one turn
  // to the next that counts as a pickup.
  void begin(int32_t refTareCounts, int32_t minRiseCounts);
  // One sample. `travelMdeg` is the dial's travel since it left the parked
  // number, in 0.001 degree, always positive. Samples past the six turns
  // are ignored.
  void sample(int32_t travelMdeg, int32_t raw);
  // The count, once the turns have ended. Turns cut short give no clear
  // count.
  WheelCountResult result();

 private:
  void closeTurn();
  int32_t ripple(int bin) const;
  bool locate(int pickup, int32_t sign, const int32_t* level,
              int8_t& cturn) const;

  int32_t refTare_ = 0;
  int32_t minRise_ = 1;
  int turn_ = 0;  // the turn being filled; kCountTurns when all are closed
  // The turn being filled: load from the reference tare value, by bin.
  int64_t sum_[kCountBins] = {};
  uint16_t n_[kCountBins] = {};
  // Closed turns: the mean of each bin (kEmpty: no sample) and of the turn.
  static constexpr int32_t kEmpty = INT32_MIN;
  int32_t bin_[kCountTurns][kCountBins] = {};
  int32_t mean_[kCountTurns] = {};
  bool hasMean_[kCountTurns] = {};
};

}  // namespace safecracker
