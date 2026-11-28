// Simulated wheel pack: a three-wheel (or N-wheel) lever-fence combination
// lock for the software-in-the-loop simulator. Its only input is the dial's
// angle; its output is the torque the lock puts on the dial. The model, its
// sources and what it leaves out are in docs/firmware/lock-simulator.md.
//
// Units: the dial angle is in degrees, unwrapped, and grows as the dial
// numbers at the index grow. Dial numbers run from 0 to `graduations`. A
// positive torque opposes positive motion.
//
// Wheel 1 is the wheel farthest from the drive cam and holds the first
// number of the combination; wheel N is next to the cam and holds the last
// (Blaze 2004, p. 15). The cam drives wheel N, wheel N drives wheel N-1, and
// so on, each through a drive pin and fly with lost motion between them.
//
// Every value is a simulator input, not a measurement of a real lock. The
// design note gives the source of each default, or marks it an assumption
// and names the bench test that would supply it.
#pragma once
#include <math.h>

#include <array>

namespace sim {

constexpr int kMaxWheels = 6;

struct WheelParams {
  // The combination number of this wheel: the dial number that puts its
  // gate under the fence when the wheel was last carried in the positive
  // direction.
  double gateNum;
  // How high this wheel holds the fence when its gate is away from the
  // fence, as the width it adds to the contact region over the open state,
  // in dial numbers. The highest wheel sets the fence. 0: the fence never
  // rests on this wheel, as on a lever that opens on fewer numbers.
  double heightNum;
  // Running torque the wheel adds while the cam carries it.
  double dragMnm;
  // Where the wheel sits when the model starts, as a dial number.
  double startNum;
};

struct LockModelParams {
  int wheelCount = 3;
  // Index 0 is wheel 1. The default combination is the Sparrows manual's
  // "fictional code of 35 / 80 / 53" (p. 1). Heights follow Blaze's
  // Figure 16: the highest wheel narrows the contact region by 0.75 number
  // when its gate is under the fence.
  std::array<WheelParams, kMaxWheels> wheels = {{{35.0, 5.0, 40.0, 0.0},
                                                 {80.0, 5.75, 40.0, 0.0},
                                                 {53.0, 6.5, 40.0, 0.0},
                                                 {0.0, 0.0, 0.0, 0.0},
                                                 {0.0, 0.0, 0.0, 0.0},
                                                 {0.0, 0.0, 0.0, 0.0}}};
  double graduations = 100.0;
  // Contact points with no gate under the fence, as dial numbers. The low
  // one is met turning toward lower numbers, the high one turning toward
  // higher numbers (Blaze's Figure 16, S&G 6730: 5.5 and 12.5).
  double lowContactNum = 5.5;
  double highContactNum = 12.5;
  // Contact region width with every gate under the fence.
  double openWidthNum = 0.5;
  // Share of a narrowing that moves the high contact point; the rest moves
  // the low one (Blaze's Figure 16: 0.5 of 0.75).
  double highSideShare = 2.0 / 3.0;
  // Half-width of the gate in which the fence drops fully: the dialing
  // tolerance (UL Group 2 allows up to +-1.25, Blaze p. 6).
  double toleranceNum = 1.25;
  // Half-width beyond which the fence no longer drops at all. Between the
  // two the drop falls off linearly (Blaze p. 28, note 8).
  double indicationNum = 2.5;
  // Fixed-fly offset of each drive pin and fly: a wheel carried in the
  // negative direction stops this many numbers below its driver, so wheel 1
  // of three stops three times this below the dial. 0 is a movable fly (Blaze
  // p. 11, p. 28 note 9).
  double flyOffsetNum = 0.0;
  // Running torque with no wheel carried: dial, spindle, cam and lever.
  double camDragMnm = 30.0;
  // Torque rise per degree past a contact point.
  double lowSlopeMnmPerDeg = 0.55;
  double highSlopeMnmPerDeg = 0.55;
  // Dial travel past a contact point before the nose is back on the cam's
  // rim and the torque falls back to drag.
  double rampDeg = 6.0;
  // Direction of the final turn that retracts the bolt: +1 or -1. Blaze's
  // final turn is clockwise, which dials toward lower numbers (p. 15, p. 26).
  int openDir = -1;
  // Dial travel from the contact point to the hard stop while the bolt
  // retracts, and the stiffness of the hard stop.
  double boltTravelDeg = 20.0;
  double hardSlopeMnmPerDeg = 200.0;
  // Standard deviation of the torque noise per load cell sample. The model
  // itself is noise-free; World adds this at each load cell sample.
  double noiseMnm = 0.11;
  double startDialDeg = 0.0;
};

// True if the model can run with these values.
inline bool validLockParams(const LockModelParams& p) {
  if (p.wheelCount < 1 || p.wheelCount > kMaxWheels) return false;
  if (!(p.graduations > 0) || !(p.openWidthNum >= 0)) return false;
  if (!(p.highSideShare >= 0 && p.highSideShare <= 1)) return false;
  if (!(p.toleranceNum >= 0) || !(p.indicationNum >= p.toleranceNum)) {
    return false;
  }
  if (!(p.flyOffsetNum >= 0 && p.flyOffsetNum < p.graduations / 2)) {
    return false;
  }
  if (!(p.camDragMnm >= 0) || !(p.rampDeg > 0) || !(p.boltTravelDeg >= 0)) {
    return false;
  }
  if (!(p.lowSlopeMnmPerDeg > 0) || !(p.highSlopeMnmPerDeg > 0) ||
      !(p.hardSlopeMnmPerDeg > 0)) {
    return false;
  }
  if (p.openDir != 1 && p.openDir != -1) return false;
  for (int i = 0; i < p.wheelCount; ++i) {
    const WheelParams& w = p.wheels[static_cast<size_t>(i)];
    if (!(w.heightNum >= 0) || !(w.dragMnm >= 0)) return false;
  }
  return true;
}

// The Sparrows manual's worked example (pp. 2-6, 10), with lever #1, which
// opens on two numbers: contact points 31 and 41, wheel 3 graphed first with
// a gate at 82, wheel 2 at 25. Both contact points move 1 number in at the
// gate (p. 5).
inline LockModelParams sparrowsManualExample() {
  LockModelParams p;
  p.wheels[0] = {0.0, 0.0, 40.0, 0.0};
  p.wheels[1] = {25.0, 7.5, 40.0, 0.0};
  p.wheels[2] = {82.0, 9.5, 40.0, 0.0};
  p.lowContactNum = 31.0;
  p.highContactNum = 41.0;
  p.highSideShare = 0.5;
  return p;
}

class LockModel {
 public:
  explicit LockModel(const LockModelParams& p) : p_(p) { reset(); }

  // Wheels at their start numbers, dial at its start angle, at rest.
  void reset() {
    dialDeg_ = p_.startDialDeg;
    dir_ = 0;
    carriedDragMnm_ = 0;
    carried_ = 0;
    seated_ = false;
    double driverDeg = dialDeg_;
    for (int i = p_.wheelCount - 1; i >= 0; --i) {
      const double wheelDeg = wheel(i).startNum * degPerNum();
      // Slack is driver minus wheel, kept in [-lostMotion, 0].
      double slack = fmod(driverDeg - wheelDeg, 360.0);
      if (slack > 0) slack -= 360.0;
      if (slack < -lostMotionDeg()) slack = -lostMotionDeg();
      slack_[static_cast<size_t>(i)] = slack;
      driverDeg -= slack;
    }
  }

  // Turns the dial to `dialDeg` and returns the torque the lock then puts
  // on it. The direction of the last motion stays until the dial moves the
  // other way or relax() is called.
  double turnTo(double dialDeg) {
    const double delta = dialDeg - dialDeg_;
    if (delta != 0) {
      const double fromNum = dialNum();
      dir_ = delta > 0 ? 1 : -1;
      carry(delta);
      dialDeg_ = dialDeg;
      updateSeat(fromNum, delta);
    }
    return torqueMnm();
  }

  // The torque turnTo(dialDeg) would return, without moving anything.
  double peekTorque(double dialDeg) const {
    LockModel copy = *this;
    return copy.turnTo(dialDeg);
  }

  // The dial is no longer driven: the drag in the drive relaxes.
  void relax() { dir_ = 0; }

  double torqueMnm() const {
    if (dir_ == 0) return 0;
    return dir_ * (p_.camDragMnm + carriedDragMnm_) + contactMnm();
  }

  // What a test can check the robot's results against.
  double dialDeg() const { return dialDeg_; }
  double dialNum() const { return wrapPositive(dialDeg_ / degPerNum()); }
  // Wheel `n`, 1 to wheelCount, as the dial number it sits at.
  double wheelNum(int n) const {
    return wrapPositive(wheelDeg(n - 1) / degPerNum());
  }
  // Wheels moving with the cam in the last motion.
  int carriedWheels() const { return carried_; }
  // Fence height, as contact region width over the open state.
  double fenceNum() const {
    double fence = 0;
    for (int i = 0; i < p_.wheelCount; ++i) {
      fence = fmax(fence, wheelFenceNum(i));
    }
    return fence;
  }
  bool gatesAligned() const { return fenceNum() <= 0; }
  // The nose is fully down in the cam gate, so a turn the opening way
  // retracts the bolt.
  bool noseSeated() const { return seated_; }
  double lowContactNum() const {
    return wrapPositive(p_.lowContactNum + (1 - p_.highSideShare) * dropNum());
  }
  double highContactNum() const {
    return wrapPositive(p_.highContactNum - p_.highSideShare * dropNum());
  }
  const LockModelParams& params() const { return p_; }

 private:
  const WheelParams& wheel(int i) const {
    return p_.wheels[static_cast<size_t>(i)];
  }
  double degPerNum() const { return 360.0 / p_.graduations; }
  double lostMotionDeg() const { return 360.0 - p_.flyOffsetNum * degPerNum(); }
  // x as a dial number in [0, graduations).
  double wrapPositive(double x) const {
    double r = fmod(x, p_.graduations);
    if (r < 0) r += p_.graduations;
    return r;
  }
  // x as a dial number in [-graduations/2, graduations/2).
  double wrapSigned(double x) const {
    return wrapPositive(x + p_.graduations / 2) - p_.graduations / 2;
  }

  // Wheel index i (0 = wheel 1) in degrees: the dial minus every slack
  // between the cam and that wheel.
  double wheelDeg(int i) const {
    double deg = dialDeg_;
    for (int k = p_.wheelCount - 1; k >= i; --k) {
      deg -= slack_[static_cast<size_t>(k)];
    }
    return deg;
  }

  // Passes a motion of the cam down the wheel pack. Each coupling takes up
  // its slack first; what is left moves the wheel and goes on to the next.
  void carry(double deltaDeg) {
    double d = deltaDeg;
    int carried = 0;
    double drag = 0;
    for (int i = p_.wheelCount - 1; i >= 0 && d != 0; --i) {
      double& slack = slack_[static_cast<size_t>(i)];
      slack += d;
      if (slack > 0) {
        d = slack;
        slack = 0;
      } else if (slack < -lostMotionDeg()) {
        d = slack + lostMotionDeg();
        slack = -lostMotionDeg();
      } else {
        d = 0;
      }
      if (d != 0) {
        ++carried;
        drag += wheel(i).dragMnm;
      }
    }
    carried_ = carried;
    carriedDragMnm_ = drag;
  }

  // How high wheel i holds the fence: its full height away from the gate,
  // nothing within the tolerance, and a linear fall in between.
  double wheelFenceNum(int i) const {
    const WheelParams& w = wheel(i);
    // The gate is fixed to the wheel. With a fixed fly, a wheel carried in
    // the negative direction sits flyOffsetNum below the dial number, which
    // the slack already holds (lostMotionDeg).
    const double off = fabs(wrapSigned(wheelDeg(i) / degPerNum() - w.gateNum));
    if (off <= p_.toleranceNum) return 0;
    if (off >= p_.indicationNum) return w.heightNum;
    return w.heightNum * (off - p_.toleranceNum) /
           (p_.indicationNum - p_.toleranceNum);
  }
  // How much the contact region has narrowed from the no-gate state.
  double dropNum() const {
    double top = 0;
    for (int i = 0; i < p_.wheelCount; ++i) top = fmax(top, wheel(i).heightNum);
    return top - fenceNum();
  }

  // The nose drops fully only when the cam gate comes under it with every
  // wheel gate under the fence (Blaze pp. 9-10, 13): the dial must reach
  // the contact region. The nose then stays down while the bolt retracts,
  // and leaves when the dial turns back out over the other wall.
  void updateSeat(double fromNum, double deltaDeg) {
    if (!gatesAligned()) {
      seated_ = false;
      return;
    }
    const double low = lowContactNum();
    const double high = highContactNum();
    const double width = wrapPositive(high - low);
    const double sweptNum = fabs(deltaDeg) / degPerNum();
    const double toRegion = deltaDeg > 0 ? wrapPositive(low - fromNum)
                                         : wrapPositive(fromNum - high);
    if (wrapPositive(fromNum - low) <= width || toRegion <= sweptNum) {
      seated_ = true;
    }
    const double x = dialNum();
    const double outNum =
        p_.openDir < 0 ? wrapSigned(x - high) : wrapSigned(low - x);
    if (outNum * degPerNum() > p_.rampDeg) seated_ = false;
  }

  // Torque from the nose against a side of the cam gate.
  double contactMnm() const {
    const double x = dialNum();
    const bool open = seated_;
    if (dir_ > 0) {
      const double past = wrapSigned(x - highContactNum()) * degPerNum();
      return riseMnm(past, p_.highSlopeMnmPerDeg, open && p_.openDir > 0);
    }
    const double past = wrapSigned(lowContactNum() - x) * degPerNum();
    return -riseMnm(past, p_.lowSlopeMnmPerDeg, open && p_.openDir < 0);
  }
  double riseMnm(double pastDeg, double slope, bool retracting) const {
    if (pastDeg < 0) return 0;
    if (retracting) {
      return slope * fmin(pastDeg, p_.boltTravelDeg) +
             p_.hardSlopeMnmPerDeg * fmax(0.0, pastDeg - p_.boltTravelDeg);
    }
    return pastDeg <= p_.rampDeg ? slope * pastDeg : 0;
  }

  LockModelParams p_;
  double dialDeg_ = 0;
  std::array<double, kMaxWheels> slack_{};
  int dir_ = 0;
  int carried_ = 0;
  double carriedDragMnm_ = 0;
  bool seated_ = false;
};

}  // namespace sim
