// The dial slip check: whether the dial has moved against the motor during
// a run. Rules and sources: docs/firmware/dialing-procedure.md, "Dial slip
// check".
//
// The angle sensor reads the motor's rear shaft, so a slip at either joint
// of the dial holder does not show in it. The contact region does: it
// "remains at about the same dial location regardless of the state of the
// wheel pack" (Blaze 2004, p. 26), because the drive cam turns with the dial.
// A wheel gate under the fence only narrows the region: "at 'low points' in
// the wheel pack the range between the left and right contact points
// narrows" (p. 24), and on the vault "both the left and right contact points
// move in to each other" (Sparrows manual, p. 5). One side may move more
// than the other, or alone (Blaze p. 26). A slip moves both contact points
// the same way by the same amount. So a position whose two contact points
// have both moved the same way, each by more than its scatter allows, is a
// slip; a gate never does that.
//
// The reference is the run's first measurements: the median of each contact
// point over the first kSlipRefPositions positions (phase 2 and the first
// Mapping, which goes round the whole dial). The scatter of each side is the
// median absolute deviation of the same positions. A position stands out on
// a side when its modified Z-score, 0.6745 (x - median) / MAD, is beyond 3.5:
// the rule of Iglewicz and Hoaglin that the NIST handbook gives (section
// 1.3.5.17, Detection of Outliers), and that the low point already uses
// (low_point.h). Comparing with fixed values, and not with the position
// before, catches small slips that add up as soon as their sum stands out.
#pragma once
#include <stdint.h>

namespace safecracker {

// Positions that set the reference: phase 2 and the 40 of the first
// Mapping, so that the scatter covers a whole turn of the wheels.
constexpr int kSlipRefPositions = 41;

// The smallest scatter the check uses, in 0.001 degree: the standard
// uncertainty of the coarser angle source, the step count at 16 microsteps
// of a 1.8 degree motor, 112.5 / sqrt(12) = 32 (a reading's resolution as a
// rectangular distribution, GUM 4.3.7 and F.2.2.1). A MAD of 0, which a
// noise-free simulation gives, would otherwise make any change stand out.
constexpr int32_t kSlipMinScatterMdeg = 32;

struct SlipResult {
  bool slipped = false;
  // Only when slipped: how far each contact point stands from its
  // reference, and their mean, the size of the slip, in thousandths of a
  // number, positive toward higher numbers.
  int32_t leftMnum = 0;
  int32_t rightMnum = 0;
  int32_t shiftMnum = 0;
  // The reference and the limit (3.5 scatters, as a distance) of each side.
  int32_t refMnum[2] = {0, 0};
  int32_t limitMnum[2] = {0, 0};
  // Which position, counted from 0 since reset(), stood out. When the
  // reference is set, the positions that set it are checked too, so this
  // can be an earlier one.
  int index = 0;
};

class SlipCheck {
 public:
  // Forgets every position: at the start of a run, and when a run is
  // restored, which follows a new Set zero after a slip.
  void reset();
  // One position's contact points, in thousandths of a number, on a dial
  // of `fullMnum` thousandths of a number for a turn. `floorMnum` is the
  // smallest scatter, kSlipMinScatterMdeg in thousandths of a number.
  SlipResult add(int32_t leftMnum, int32_t rightMnum, int32_t fullMnum,
                 int32_t floorMnum);
  bool referenceSet() const { return count_ >= kSlipRefPositions; }
  int count() const { return count_; }

 private:
  SlipResult check(int index, int32_t leftMnum, int32_t rightMnum,
                   int32_t fullMnum) const;
  int32_t first_[2][kSlipRefPositions] = {};
  int32_t ref_[2] = {0, 0};
  int32_t mad_[2] = {0, 0};
  int count_ = 0;
};

// `a - b` on a dial of `fullMnum`, the short way round: above -fullMnum / 2
// and at most fullMnum / 2.
int32_t dialDiff(int32_t a, int32_t b, int32_t fullMnum);

}  // namespace safecracker
