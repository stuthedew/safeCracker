// Torque the stepper motor can give at a speed, and from it the fastest speed
// that still gives a wanted torque. The model and its numbers are those of
// the dial speeds document ("Torque-limited speed", limit 1) and its script
// dial-speeds/speed_limits.py: one coil as a resistance and an inductance
// against the supply and the motor's back EMF, fitted to the maker's
// pull-out torque curve.
#pragma once
#include <stdint.h>

namespace safecracker {

struct MotorModel {
  // The maker's data sheet values, per coil.
  int32_t resistanceMohm;
  int32_t inductanceUh;
  int32_t ratedCurrentMa;
  int32_t holdingTorqueUnm;
  // The flat, low-speed part of the maker's pull-out torque curve at the
  // rated current.
  int32_t pulloutTorqueUnm;
  int32_t polePairs;  // rotor teeth: 50 on a 1.8 degree motor
  // Share of the supply voltage that drives the coil, fitted so that the
  // model meets the maker's curve where the torque falls off.
  int32_t usableSupplyPermille;
  // The driver's supply at its motor supply pin, and the resistance of the
  // two driver transistors in the coil's path.
  int32_t supplyMv;
  int32_t driverMohm;
};

// STEPPERONLINE 17HS19-1684D on a TMC2209 at 11.5 V: the motor, driver and
// supply of the dial speeds document.
//  - Motor: 1.68 A, 1.65 ohm, 2.8 mH, 0.44 N.m holding torque
//    (https://www.omc-stepperonline.com/download/17HS19-1684D.pdf).
//  - Pull-out torque: about 0.37 N.m from 150 to 450 RPM at 24 V
//    (https://www.omc-stepperonline.com/download/17HS19-1684D_Torque_Curve.pdf).
//  - Usable supply 0.737: the script's fit to that curve at 600 RPM.
//  - Driver: 170 mOhm high side + 170 mOhm low side (TMC2209 datasheet
//    rev 1.09, p. 1).
//  - Supply: about 11.5 V at the driver, a 12 V adapter less the supply
//    module's diode drop (docs/breadboard-wiring.md, circuit v2).
constexpr MotorModel kMotor17Hs19OnTmc2209{1650, 2800, 1680,  440000, 370000,
                                           50,   737,  11500, 340};

struct SpeedForTorque {
  // Fastest speed at which the motor still gives the torque, 0.001 rev/s.
  // 0: the model has no answer (a value that is not positive).
  int32_t mrps;
  // False: the run current is too low to give the torque at any speed. The
  // speed is then the fastest one at which the motor still gets its whole
  // run current, because below that speed its torque does not rise further.
  bool reached;
  // The run current that gives the torque at low speed, mA.
  int32_t neededMa;
};

// The torque is the whole torque the motor must give: the load's torque
// times the safety factor.
SpeedForTorque fastestSpeedForTorque(const MotorModel& m, int32_t runCurrentMa,
                                     int64_t torqueUnm);

// The other way round: the torque the motor can give at `mrps` with the run
// current, in uN.m. The simulator's motor uses it; the robot's speeds come
// from fastestSpeedForTorque.
int64_t torqueAtSpeedUnm(const MotorModel& m, int32_t runCurrentMa,
                         int32_t mrps);

}  // namespace safecracker
