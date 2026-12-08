// The skipped-step test: the dial turns in steps of rising speed until the
// motor skips steps, which gives the maximum dial speed, and the speed at
// which it skipped is compared with the motor model's prediction.
// Design: docs/firmware-architecture.md, "The skipped-step test as built".
// This file holds the test's numbers and its arithmetic; the Machine runs the
// moves (machine_stall.cpp).
#pragma once
#include <stdint.h>

#include "safecracker/motor_model.h"

namespace safecracker {

// The first test speed: 1 rev/s, the speed of the closest automatic dialers
// (dial speeds document, limit 5). It is also where the motor maker's
// full-step curve dips by resonance (same document, limit 1), so the test
// covers that speed.
constexpr int32_t kStallStartMrps = 1000;
// The rise from one test speed to the next: 0.1 rev/s, the step in which the
// dial speeds document gives its limits and the torque-limited rapid speed
// is rounded (machine.h, kRapidStepMrps). It is also the resolution of the
// result: the motor skips somewhere above the last clean speed and at or
// below the first one that skipped.
constexpr int32_t kStallStepMrps = 100;
// Every test move is two full turns. With the quarter-turn rule a move
// speeds up over its first quarter turn and slows down over its last one,
// so at least one whole turn runs at the test speed, and the lock's torque
// has gone through all its positions once. Whole turns bring the dial back
// to the same angle, where the encoder's own nonlinearity cancels.
constexpr int32_t kStallTurns = 2;
// The maximum dial speed is set this far below the highest speed that ran
// clean: 15%. Ellis' Print Tuning Guide: "~15% lower often works for me",
// applied to the result of the extended test, the highest value that passed
// (https://ellis3dp.com/Print-Tuning-Guide/articles/determining_max_speeds_accels.html).
// Grbl asks for "a setting a 10-20% below" the speed at which the steppers
// stall (https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md);
// 15% of the last clean speed is 16 to 19% below the first speed that
// skipped at the test speeds, inside Grbl's range.
constexpr int32_t kStallBackoffPermille = 150;
// The AS5600's own error, which the following error must allow for: "System
// INL" of +/-1 degree (datasheet; design, "Following error").
constexpr int32_t kEncoderInlMdeg = 1000;
// One encoder sample period, 1 ms: the encoder angle of a sample is up to
// this old when the pulse counter is read (design, "Following error").
constexpr int32_t kEncoderPeriodUs = 1000;
// After each test move the robot waits this long at standstill before it
// compares the dial with the steps: 1 s, as Ellis' TEST_SPEED macro waits
// "G4 P1000" after its moves end (M400) and before it reads the position
// (https://github.com/AndrewEllis93/Print-Tuning-Guide/blob/main/macros/TEST_SPEED.cfg).
// The physics needs far less: the encoder's filter settles in 2.2 ms at the
// AS5600's default, a sample takes 1 ms, and the rotor's ringing after the
// quarter-turn slow-down is far below the loss the test looks for. Rotor and
// dial at 1,068 g.cm2 slowing at 40 rev/s2 need 27 mN.m, which deflects a
// 0.44 N.m motor with 50 rotor teeth (stiffness about 22 N.m/rad) by 0.07
// degrees, 1/50 of the loss limit, ringing at 72 Hz or more.
constexpr int64_t kStallSettleUs = 1000000;

// How the test ended.
enum class StallEnd : uint8_t {
  Ferr,       // the following error check stopped the motor during a move
  Lost,       // the dial at rest was behind the steps by the loss limit
  Top,        // no skipped step up to the top speed
  Stopped,    // the host stopped, held or aborted the robot
  Heartbeat,  // the host went quiet
  Fault,      // another fault ended the test
  Refused,    // the step generator refused a move
};
const char* stallEndName(StallEnd e);

// What the comparison with the motor model found.
enum class ModelCheck : uint8_t {
  Ok,         // the motor skipped at or above the model's speed, within a step
  Over,       // the motor skipped clearly below it: the model overstates
  Unchecked,  // no skip up to a top speed below the model's speed
};
const char* modelCheckName(ModelCheck c);

// The top test speed: the speed above which the following error check
// cannot tell a stall from the encoder's lag (dial speeds document, limit
// 2). The following error at speed v is the lag v x (encoder latency + one
// sample period), plus the encoder's nonlinearity and the drive's windup and
// play (design, "Following error"). The top is the fastest speed at which
// that stays inside the limit, rounded down to a test step, and never above
// `backEmfMrps`. 0: not even the first test speed fits.
int32_t stallTopMrps(int32_t ferrLimitMdeg, int32_t encLatencyUs,
                     int32_t playMdeg, int32_t backEmfMrps);
// The same with the following error limit's speed ramp: `ferrMinMdeg` at
// rest rising to `ferrLimitMdeg` at `maxSpeedMrps` (ferrLimitAt in
// sampler.h). The top is the fastest test speed up to which the limit
// stays above the lag, nonlinearity and play at every test speed. With
// `ferrMinMdeg` 0 it is the function above.
int32_t stallTopMrps(int32_t ferrLimitMdeg, int32_t ferrMinMdeg,
                     int32_t maxSpeedMrps, int32_t encLatencyUs,
                     int32_t playMdeg, int32_t backEmfMrps);

// The fastest speed the motor can turn at all: where its back EMF alone
// takes the whole supply, so no current flows and it gives no torque. It is
// the model with the whole supply usable, at no load.
int32_t backEmfLimitMrps(const MotorModel& m, int32_t runCurrentMa);

// The dial travel behind the steps that counts as skipped steps: half of
// the smallest loss a stall makes. A stalled motor "always means the loss
// of four full steps" (TMC2209 datasheet rev 1.09, section 11.3), one turn
// of the electrical cycle: 360 degrees / rotor teeth, 7.2 degrees on a
// 50-tooth motor. Half of it lies as far from no loss as from one stall.
int32_t stallLossLimitMdeg(const MotorModel& m);

// The acceleration of a test move at `mrps`: the rapid move's own rule, a
// slow-down over the last quarter turn, a = v x v / (2 x 0.25 rev), and
// never above the maximum acceleration (design, "Speeds and
// accelerations"). In 0.001 rev/s2.
int32_t stallAccelMrps2(int32_t mrps, int32_t maxAccelMrps2);

// The maximum dial speed the test proposes: kStallBackoffPermille below
// `cleanMrps`, rounded down to a test step. 0 when nothing ran clean.
int32_t stallMaxMrps(int32_t cleanMrps);

// What the test measured, and what the motor model makes of it.
struct StallInputs {
  StallEnd end;
  int32_t skipMrps;   // the speed that skipped; 0 when none did
  int32_t cleanMrps;  // the fastest speed that ran clean; 0 when none did
  int32_t topMrps;
  int32_t runCurrentMa;
  int32_t torqueUnm;  // the highest load cell torque of the test's moves
};
struct StallVerdict {
  // The speed at which the model says the motor stops giving the test's
  // torque: 0 when the run current cannot give it at any speed.
  int32_t predMrps;
  ModelCheck check;
  // With Over: the model's usable share of the supply, fitted again so that
  // the model gives the torque up to the last clean speed and no faster.
  // 0 otherwise, or when nothing ran clean.
  int32_t fittedPermille;
};
// Only Ferr, Lost and Top have a result; the others leave check Unchecked.
StallVerdict judgeStallTest(const MotorModel& m, const StallInputs& in);

// The usable share of the supply, in 0.001, at which the model's fastest
// speed for `torqueUnm` is `targetMrps`: found by bisection, as the dial
// speeds document's script fits it to the maker's curve. Rounded down, so
// the model never says more than was measured. 1000 when even the whole
// supply does not take the model past the target.
int32_t fitUsableSupplyPermille(const MotorModel& m, int32_t runCurrentMa,
                                int64_t torqueUnm, int32_t targetMrps);

}  // namespace safecracker
