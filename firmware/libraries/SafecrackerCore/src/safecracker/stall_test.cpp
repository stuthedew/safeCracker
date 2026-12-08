#include "safecracker/stall_test.h"

#include "safecracker/assert.h"

namespace safecracker {

const char* stallEndName(StallEnd e) {
  switch (e) {
    case StallEnd::Ferr:
      return "ferr";
    case StallEnd::Lost:
      return "lost";
    case StallEnd::Top:
      return "top";
    case StallEnd::Stopped:
      return "stopped";
    case StallEnd::Heartbeat:
      return "heartbeat";
    case StallEnd::Fault:
      return "fault";
    case StallEnd::Refused:
      return "refused";
  }
  return "fault";
}

const char* modelCheckName(ModelCheck c) {
  switch (c) {
    case ModelCheck::Ok:
      return "ok";
    case ModelCheck::Over:
      return "over";
    case ModelCheck::Unchecked:
      return "unchecked";
  }
  return "unchecked";
}

int32_t stallTopMrps(int32_t ferrLimitMdeg, int32_t encLatencyUs,
                     int32_t playMdeg, int32_t backEmfMrps) {
  SAFECRACKER_ASSERT(encLatencyUs >= 0 && playMdeg >= 0);  // setting ranges
  const int64_t room =
      static_cast<int64_t>(ferrLimitMdeg) - kEncoderInlMdeg - playMdeg;
  if (room <= 0) {
    return 0;
  }
  // Lag in mdeg = (mrps / 1000) x 360,000 mdeg/rev x (us / 1e6)
  //             = mrps x us x 360 / 1e6.
  const int64_t lagUs = static_cast<int64_t>(encLatencyUs) + kEncoderPeriodUs;
  int64_t top = room * 1000000 / (lagUs * 360);
  top = top / kStallStepMrps * kStallStepMrps;
  if (backEmfMrps > 0 && top > backEmfMrps) {
    top = static_cast<int64_t>((backEmfMrps + kStallStepMrps - 1) /
                               kStallStepMrps) *
          kStallStepMrps;
  }
  return top < kStallStartMrps ? 0 : static_cast<int32_t>(top);
}

int32_t stallTopMrps(int32_t ferrLimitMdeg, int32_t ferrMinMdeg,
                     int32_t maxSpeedMrps, int32_t encLatencyUs,
                     int32_t playMdeg, int32_t backEmfMrps) {
  const int32_t flat =
      stallTopMrps(ferrLimitMdeg, encLatencyUs, playMdeg, backEmfMrps);
  if (ferrMinMdeg <= 0 || maxSpeedMrps <= 0 || flat == 0) {
    return flat;
  }
  // The ramp never exceeds the flat limit, so the flat top bounds the
  // search.
  const int64_t lagUs = static_cast<int64_t>(encLatencyUs) + kEncoderPeriodUs;
  int32_t top = 0;
  for (int32_t v = kStallStartMrps; v <= flat; v += kStallStepMrps) {
    const int64_t limit =
        v >= maxSpeedMrps ? ferrLimitMdeg
                          : ferrMinMdeg + (static_cast<int64_t>(ferrLimitMdeg) -
                                           ferrMinMdeg) *
                                              v / maxSpeedMrps;
    const int64_t error = kEncoderInlMdeg + playMdeg +
                          static_cast<int64_t>(v) * lagUs * 360 / 1000000;
    if (error > limit) {
      break;
    }
    top = v;
  }
  return top;
}

int32_t backEmfLimitMrps(const MotorModel& m, int32_t runCurrentMa) {
  MotorModel whole = m;
  whole.usableSupplyPermille = 1000;
  // 1 uN.m: the smallest torque the model takes, so practically no load.
  return fastestSpeedForTorque(whole, runCurrentMa, 1).mrps;
}

int32_t stallLossLimitMdeg(const MotorModel& m) {
  SAFECRACKER_ASSERT(m.polePairs > 0);  // compiled in; a divisor
  return 360000 / m.polePairs / 2;
}

int32_t stallAccelMrps2(int32_t mrps, int32_t maxAccelMrps2) {
  SAFECRACKER_ASSERT(mrps > 0 && maxAccelMrps2 > 0);
  // a = v^2 / (2 x 0.25 rev) = 2 v^2; in thousandths: 2 x mrps^2 / 1000.
  const int64_t a = 2LL * mrps * mrps / 1000;
  return a > maxAccelMrps2 ? maxAccelMrps2 : static_cast<int32_t>(a);
}

int32_t stallMaxMrps(int32_t cleanMrps) {
  if (cleanMrps <= 0) {
    return 0;
  }
  const int64_t v =
      static_cast<int64_t>(cleanMrps) * (1000 - kStallBackoffPermille) / 1000;
  return static_cast<int32_t>(v / kStallStepMrps * kStallStepMrps);
}

int32_t fitUsableSupplyPermille(const MotorModel& m, int32_t runCurrentMa,
                                int64_t torqueUnm, int32_t targetMrps) {
  SAFECRACKER_ASSERT(targetMrps > 0);
  MotorModel trial = m;
  // The fastest speed rises with the usable share, so the largest share
  // whose speed is not above the target is found by bisection.
  int32_t lo = 0;
  int32_t hi = 1001;
  while (hi - lo > 1) {
    const int32_t mid = (lo + hi) / 2;
    trial.usableSupplyPermille = mid;
    const SpeedForTorque f =
        fastestSpeedForTorque(trial, runCurrentMa, torqueUnm);
    if (f.mrps <= targetMrps) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return lo;
}

namespace {

bool hasResult(StallEnd e) {
  return e == StallEnd::Ferr || e == StallEnd::Lost || e == StallEnd::Top;
}

}  // namespace

StallVerdict judgeStallTest(const MotorModel& m, const StallInputs& in) {
  SAFECRACKER_ASSERT(in.cleanMrps >= 0 && in.skipMrps >= 0);
  StallVerdict v{0, ModelCheck::Unchecked, 0};
  const SpeedForTorque f =
      fastestSpeedForTorque(m, in.runCurrentMa, in.torqueUnm);
  // Not reached: the run current cannot give the torque at any speed, so the
  // model says the motor skips at once.
  v.predMrps = f.reached ? f.mrps : 0;
  if (!hasResult(in.end)) {
    return v;
  }
  if (in.end == StallEnd::Top) {
    // Nothing skipped up to the top: the motor reaches at least the top. The
    // model is confirmed only when it said the motor would skip there.
    v.check = v.predMrps <= in.topMrps ? ModelCheck::Ok : ModelCheck::Unchecked;
    return v;
  }
  // The motor skipped above the last clean speed and at or below
  // skipMrps. Clearly lower than the model: lower by at least one test step,
  // the result's own resolution (design, "The skipped-step test").
  if (in.skipMrps + kStallStepMrps > v.predMrps) {
    v.check = ModelCheck::Ok;
    return v;
  }
  v.check = ModelCheck::Over;
  if (in.cleanMrps > 0) {
    v.fittedPermille =
        fitUsableSupplyPermille(m, in.runCurrentMa, in.torqueUnm, in.cleanMrps);
  }
  return v;
}

}  // namespace safecracker
