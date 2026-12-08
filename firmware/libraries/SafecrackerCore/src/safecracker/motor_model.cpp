#include "safecracker/motor_model.h"

#include <math.h>

#include "safecracker/assert.h"

namespace safecracker {
namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr double kRootTwo = 1.4142135623730951;

// Mechanical speed in rad/s at which the supply can still push the RMS
// coil current `amps`. Per coil the supply meets three voltages: the
// resistance drop and the back EMF in phase with the current, and the
// inductance drop a quarter cycle ahead:
//   (R x I + c x w)^2 + (p x L x w x I)^2 = V^2
// with c the back EMF constant, holding torque / (2 x rated current)
// (TMC2209 datasheet rev 1.09, section 6, p. 44). Solved for w. Below 0:
// the supply cannot push the current even at standstill.
double speedForCurrent(const MotorModel& m, double amps) {
  const double r = (m.resistanceMohm + m.driverMohm) / 1000.0;
  const double c = (m.holdingTorqueUnm / 1e6) / (2.0 * m.ratedCurrentMa / 1e3);
  const double x = m.polePairs * (m.inductanceUh / 1e6) * amps;
  const double v =
      (m.usableSupplyPermille / 1000.0) * (m.supplyMv / 1000.0) / kRootTwo;
  const double qa = c * c + x * x;
  const double qb = 2.0 * r * amps * c;
  const double qc = r * amps * r * amps - v * v;
  if (qc >= 0.0) {
    return -1.0;
  }
  return (-qb + sqrt(qb * qb - 4.0 * qa * qc)) / (2.0 * qa);
}

// The largest RMS coil current the supply can push at the mechanical speed
// `w` in rad/s: the same equation as speedForCurrent, solved for the
// current. 0: the back EMF alone takes the whole supply.
double currentForSpeed(const MotorModel& m, double w) {
  const double r = (m.resistanceMohm + m.driverMohm) / 1000.0;
  const double c = (m.holdingTorqueUnm / 1e6) / (2.0 * m.ratedCurrentMa / 1e3);
  const double x = m.polePairs * (m.inductanceUh / 1e6) * w;
  const double v =
      (m.usableSupplyPermille / 1000.0) * (m.supplyMv / 1000.0) / kRootTwo;
  const double qa = r * r + x * x;
  const double qb = 2.0 * r * c * w;
  const double qc = c * w * c * w - v * v;
  if (qc >= 0.0) {
    return 0.0;
  }
  return (-qb + sqrt(qb * qb - 4.0 * qa * qc)) / (2.0 * qa);
}

}  // namespace

int64_t torqueAtSpeedUnm(const MotorModel& m, int32_t runCurrentMa,
                         int32_t mrps) {
  SAFECRACKER_ASSERT(m.ratedCurrentMa > 0 && m.pulloutTorqueUnm > 0);
  if (runCurrentMa <= 0) {
    return 0;
  }
  const double w = (mrps < 0 ? -mrps : mrps) / 1000.0 * kTwoPi;
  const double maxMa = currentForSpeed(m, w) * 1000.0;
  const double ma = maxMa < runCurrentMa ? maxMa : runCurrentMa;
  return static_cast<int64_t>(ma * m.pulloutTorqueUnm / m.ratedCurrentMa);
}

SpeedForTorque fastestSpeedForTorque(const MotorModel& m, int32_t runCurrentMa,
                                     int64_t torqueUnm) {
  // The model is compiled in with the board configuration.
  SAFECRACKER_ASSERT(m.ratedCurrentMa > 0 && m.pulloutTorqueUnm > 0);
  SAFECRACKER_ASSERT(m.holdingTorqueUnm > 0 && m.supplyMv > 0);
  SpeedForTorque out{0, false, 0};
  if (runCurrentMa <= 0 || torqueUnm <= 0 || m.pulloutTorqueUnm <= 0) {
    return out;  // a setting or a measurement, so not an assertion
  }
  // Below the speed where the supply runs short, torque follows the current.
  const double neededMa =
      static_cast<double>(torqueUnm) * m.ratedCurrentMa / m.pulloutTorqueUnm;
  out.neededMa =
      neededMa > INT32_MAX ? INT32_MAX : static_cast<int32_t>(ceil(neededMa));
  out.reached = neededMa <= runCurrentMa;
  const double amps = (out.reached ? neededMa : runCurrentMa) / 1000.0;
  const double w = speedForCurrent(m, amps);
  if (w <= 0.0) {
    return out;
  }
  const double mrps = w / kTwoPi * 1000.0;
  out.mrps = mrps > INT32_MAX ? INT32_MAX : static_cast<int32_t>(mrps);
  return out;
}

}  // namespace safecracker
