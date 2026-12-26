// The skipped-step test: rising speeds until the motor skips steps
// (docs/firmware-architecture.md, "The skipped-step test as built"). The
// numbers and the arithmetic are in stall_test.h; this file runs the moves.
//
// The test turns one way only. A lead-in of wheels + 1 turns picks up every
// wheel, as a Reset does (Sparrows manual p. 1), so each test move carries
// the whole wheel pack. Then one move of kStallTurns at each test speed,
// from kStallStartMrps up in steps of kStallStepMrps. After each move the
// robot waits kStallSettleUs at standstill and compares the dial with the
// steps, as Ellis' TEST_SPEED compares the position before and after the
// moves ("Ensure that the difference between these numbers has not exceeded
// a full step"). A move whose stall keeps the dial back while the steps go
// on is stopped sooner by the following error check, which is the fault
// following_error with the cause "stall_test".
#include "safecracker/assert.h"
#include "safecracker/machine.h"

namespace safecracker {

namespace {
int64_t iabs64(int64_t v) { return v < 0 ? -v : v; }
}  // namespace

// The motor model as the torque-limited rapid speed uses it: the compiled
// fit, or the usable share of the supply that a skipped-step test fitted
// again (setting motor_kv_pm).
MotorModel Machine::runModel() const {
  MotorModel m = cfg_.motor;
  if (settings_.isSet(Key::MotorKvPm)) {
    m.usableSupplyPermille = settings_.get(Key::MotorKvPm);
  }
  return m;
}

// Why the test cannot start now, or nullptr; `top` is its top speed.
const char* Machine::stallRefusal(int32_t& top) const {
  if (state_ != State::Execute || mode_ != UnitMode::Manual) {
    return "wrong_state";
  }
  if (manualBusy()) {
    return kBusy;
  }
  // The step count cannot show a skipped step: it is the steps.
  if (d_.angle.fromSteps()) {
    return "no_angle_sensor";
  }
  const int32_t runMa = settings_.get(Key::RunCurrentMa);
  top = stallTopMrps(
      settings_.get(Key::FerrLimitMdeg),
      settings_.isSet(Key::FerrMinMdeg) ? settings_.get(Key::FerrMinMdeg) : 0,
      settings_.get(Key::MaxSpeedMrps), settings_.get(Key::EncLatencyUs),
      settings_.get(Key::RevPlayMdeg), backEmfLimitMrps(runModel(), runMa));
  // Below the first test speed the following error limit is too small to
  // tell a stall from the encoder's lag.
  return top == 0 ? "ferr_lim_low" : nullptr;
}

void Machine::cmdStallTest(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::StallTest);
  SAFECRACKER_ASSERT(m.dir == 1 || m.dir == -1);  // the parser's check
  int32_t top = 0;
  const char* why = stallRefusal(top);
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::Commands);  // stallRefusal's
  owner_ = ExecuteOwner::StallTest;
  stall_ = StallRun{};
  stall_.dir = m.dir;
  stall_.mrps = kStallStartMrps;
  stall_.topMrps = top;
  out_.ack(m.id, true, nullptr);
  stallNextMove();
}

// Every pass. The test moves on when its move has ended and the dial has
// been at rest for kStallSettleUs.
void Machine::stallService(int64_t now) {
  if (owner_ != ExecuteOwner::StallTest) {
    return;
  }
  if (state_ != State::Execute) {
    stallFinish(StallEnd::Stopped, 0);  // Stop or Hold; Abort ends it sooner
    return;
  }
  // The host commanded the test, so it stops when the host goes quiet, as a
  // move the host commands does.
  if (!stall_.hostQuiet && now - lastHostUs_ > kHeartbeatTimeoutUs) {
    stall_.hostQuiet = true;
    if (move_.kind == MoveKind::Test && !move_.stopping) {
      move_.stopping = true;
      move_.why = "heartbeat";
      d_.stepper.stopMove();
    }
  }
  if (stall_.hostQuiet && stall_.step != StallRun::Step::Moving) {
    stallFinish(StallEnd::Heartbeat, 0);
    return;
  }
  switch (stall_.step) {
    case StallRun::Step::StartMove:
      stallNextMove();
      return;
    case StallRun::Step::Moving:
      stallMoved(now);
      return;
    case StallRun::Step::Settling:
      if (now - stall_.restSinceUs >= kStallSettleUs) {
        stall_.step = StallRun::Step::StartMove;
        stallAtRest();
      }
      return;
  }
  SAFECRACKER_ASSERT(false);
}

// A test move is under way: the lowest motor supply, and the move's end.
void Machine::stallMoved(int64_t now) {
  SAFECRACKER_ASSERT(stall_.step == StallRun::Step::Moving);
  const int32_t mv = d_.stepper.supplyMv();
  if (mv >= 0 && (stall_.minSupplyMv < 0 || mv < stall_.minSupplyMv)) {
    stall_.minSupplyMv = mv;
  }
  if (move_.kind == MoveKind::None) {  // tickManual ended it
    stall_.step = StallRun::Step::Settling;
    stall_.restSinceUs = now;
  }
}

// The dial has been at rest for the settling time: how far is it behind the
// steps since the lead-in ended? The encoder's nonlinearity cancels, because
// every test move is whole turns, and so does the play, because every move
// turns the same way.
void Machine::stallAtRest() {
  const int32_t ferr = d_.sampler.followingErrorMdeg();
  if (stall_.lead) {
    stall_.lead = false;
    stall_.ferr0Mdeg = ferr;
    stall_.peakUnm = stall_.stepUnm;
    return;
  }
  const int64_t lost = iabs64(static_cast<int64_t>(ferr) - stall_.ferr0Mdeg);
  const int32_t lostMdeg =
      lost > INT32_MAX ? INT32_MAX : static_cast<int32_t>(lost);
  out_.stallStep(lastSeq_, stall_.mrps, lostMdeg, stall_.stepUnm);
  if (lostMdeg > stallLossLimitMdeg(cfg_.motor)) {
    // A stall that the following error check did not catch is still a
    // stall: the dial holder may have slipped (Machine::loseDialPosition).
    loseDialPosition("stall_test");
    zeroLostDue_ = false;
    out_.dialZero(lastSeq_, false, 0, lostBy());
    stallFinish(StallEnd::Lost, stall_.mrps);
    return;
  }
  // The model is judged by the torque of the moves that ran clean: the
  // slip of a move that skipped shakes the load cell.
  stall_.cleanMrps = stall_.mrps;
  if (stall_.stepUnm > stall_.peakUnm) {
    stall_.peakUnm = stall_.stepUnm;
  }
  if (stall_.mrps + kStallStepMrps > stall_.topMrps) {
    stallFinish(StallEnd::Top, 0);
    return;
  }
  stall_.mrps += kStallStepMrps;
}

// The next move: the lead-in, or two turns at the next test speed. A save
// to flash comes first, because no move starts during one.
void Machine::stallNextMove() {
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::StallTest);
  SAFECRACKER_ASSERT(stall_.step == StallRun::Step::StartMove);
  SAFECRACKER_ASSERT(stall_.mrps >= kStallStartMrps);
  if (save_.step != SaveStep::None) {
    return;
  }
  const int64_t turns =
      stall_.lead ? settings_.get(Key::Wheels) + 1 : kStallTurns;
  const int64_t mdeg = static_cast<int64_t>(stall_.dir) *
                       settings_.get(Key::DialSign) * turns * 360000;
  const int64_t spr = cfg_.stepsPerRev;
  const int64_t speed = static_cast<int64_t>(stall_.mrps) * spr;
  const int64_t accel = static_cast<int64_t>(stallAccelMrps2(
                            stall_.mrps, settings_.get(Key::MaxAccelMrps2))) *
                        spr / 1000;
  stall_.stepUnm = 0;
  const Status s =
      beginMove(MoveKind::Test, 0, static_cast<int32_t>(mdeg),
                speed > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(speed),
                accel < 1 ? 1 : static_cast<uint32_t>(accel));
  if (owner_ != ExecuteOwner::StallTest) {
    return;  // the driver check before the move found a fault
  }
  if (s != Status::Ok) {
    stallFinish(StallEnd::Refused, 0);
    return;
  }
  stall_.step = StallRun::Step::Moving;
}

// A sample of a test move: the highest torque of the move, in both
// directions from the run's tare, as the running torque is taken.
void Machine::stallSample(const Sample& s) {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Test);
  const int32_t unm =
      countsToUnm(iabs64(static_cast<int64_t>(s.raw) - runTare_));
  if (unm > stall_.stepUnm) {
    stall_.stepUnm = unm;
  }
}

// A fault ends the test. The following error during a test move is the
// stall the test looks for, at the speed of that move.
void Machine::stallAborted() {
  if (owner_ != ExecuteOwner::StallTest) {
    return;
  }
  const bool stalled =
      fault_ == Fault::FollowingError && stall_.step == StallRun::Step::Moving;
  stallFinish(stalled ? StallEnd::Ferr : StallEnd::Fault,
              stalled ? stall_.mrps : 0);
}

// The result, with the model's prediction for the test's torque at the run
// current: for the supply the model assumes, which the torque-limited rapid
// speed uses, and for the lowest supply measured during the moves, so that
// a supply below the assumed one can be told from a model that is wrong.
void Machine::stallFinish(StallEnd end, int32_t skipMrps) {
  SAFECRACKER_ASSERT(owner_ == ExecuteOwner::StallTest);
  const MotorModel model = runModel();
  const StallInputs in{end,
                       skipMrps,
                       stall_.cleanMrps,
                       stall_.topMrps,
                       settings_.get(Key::RunCurrentMa),
                       stall_.peakUnm};
  const StallVerdict v = judgeStallTest(model, in);
  StallReport r{};
  r.dir = stall_.dir;
  r.runCurrentMa = in.runCurrentMa;
  r.end = stallEndName(end);
  r.skipMrps = skipMrps;
  r.cleanMrps = stall_.cleanMrps;
  r.topMrps = stall_.topMrps;
  r.torqueUnm = stall_.peakUnm;
  r.supplyMv = stall_.minSupplyMv;
  r.predMrps = v.predMrps;
  r.predVmMrps = -1;
  if (stall_.minSupplyMv > 0) {
    MotorModel atSupply = model;
    atSupply.supplyMv = stall_.minSupplyMv;
    r.predVmMrps = judgeStallTest(atSupply, in).predMrps;
  }
  r.model = modelCheckName(v.check);
  const bool result =
      end == StallEnd::Ferr || end == StallEnd::Lost || end == StallEnd::Top;
  r.maxMrps = result ? stallMaxMrps(stall_.cleanMrps) : 0;
  r.kvPermille = v.fittedPermille;
  stall_ = StallRun{};
  owner_ = ExecuteOwner::Commands;
  out_.stallTest(lastSeq_, r);
}

}  // namespace safecracker
