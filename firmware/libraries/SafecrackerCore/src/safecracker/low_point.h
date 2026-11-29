// The low point of a graph of contact region widths (phases 4 and 5).
// Rules and sources: docs/firmware/dialing-procedure.md, "4. Mapping" and
// "5. Narrowing".
//
// "at 'low points' in the wheel pack the range between the left and right
// contact points narrows" (Blaze 2004, p. 24), and the low point is where a
// gate is: "This, of course, tells us the location of the low point (the
// gate)" (p. 28). The width is the right contact point minus the left one,
// so it does not depend on which side a source calls left.
#pragma once
#include <stdint.h>

namespace safecracker {

struct LowPoint {
  // False: the narrowest position does not stand out from the scatter of
  // the graph, so the graph shows no low point.
  bool found = false;
  // Twice the index of the centre of the low area, so that a centre between
  // two positions is a whole number. On a graph that goes round the dial it
  // can lie below 0 or above twice the last index; the caller wraps it.
  int32_t centre2 = 0;
  int32_t high = 0;    // the high level the low area is measured from
  int32_t lowest = 0;  // the narrowest width
};

// The most positions of one graph: the 40 of Mapping.
constexpr int kMaxGraph = 40;

// The median of `n` widths, 1 to kMaxGraph: the high level of a graph, where
// most positions show no gate.
int32_t graphMedian(const int32_t* width, int n);

// The median absolute deviation of `n` widths from `median`: the scatter of
// a graph, which a few narrow positions do not change.
int32_t graphMad(const int32_t* width, int n, int32_t median);

// True when a width `below` the high level stands out from a graph whose
// median absolute deviation is `mad`. Iglewicz and Hoaglin's rule, as the
// NIST handbook gives it (section 1.3.5.17, Detection of Outliers): the
// modified Z-score is 0.6745 (x - median) / MAD, and "modified Z-scores
// with an absolute value of greater than 3.5 be labeled as potential
// outliers". With a MAD of 0 more than half the widths are equal, and any
// narrower one stands out.
bool standsOut(int32_t below, int32_t mad);

// Finds the low area round the narrowest of `n` widths and gives its centre.
//  - There is a low point when the narrowest width stands out below `high`
//    (standsOut) on a graph with the scatter `mad`.
//  - The low area is the run of positions next to the narrowest one whose
//    width is at or below the level halfway between `high` and the narrowest
//    width. Its centre is the mean of its first and last position. Blaze
//    asks for "the center of the gate" (p. 28); no lock source gives a
//    level. The rule is the centre of the full width at half maximum, an
//    analog from two other fields of measurement. IEEE Std 181 measures a
//    pulse so: its duration between the two 50% reference level instants,
//    and "pulse center instant is the average of two instants used to
//    calculate the pulse duration" (Paulter, Larson and Blair, IEEE Trans.
//    Instrum. Meas. 53(4), 2004). Spectral peak tracking does the same:
//    with the threshold at 3 dB the method "coincides with the evaluation
//    of the center of the FWHM" (Tosi, Sensors 17(10):2368, 2017, section
//    3.1.2). What does not fit is in docs/firmware/dialing-procedure.md,
//    "4. Mapping", The low point.
//  - `round`: the positions go round the whole dial, so the run can pass
//    from the last position to the first.
LowPoint lowPoint(const int32_t* width, int n, bool round, int32_t high,
                  int32_t mad);

}  // namespace safecracker
