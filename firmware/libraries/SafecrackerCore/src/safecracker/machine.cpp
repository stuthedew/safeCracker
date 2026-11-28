#include "safecracker/machine.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace {

int64_t iabs(int64_t v) { return v < 0 ? -v : v; }

// Settings every enable of the driver needs: the protections and the motion
// values. None has a default (F20).
const Key kRobotKeys[] = {
    Key::LcCountsPerMnm, Key::LcRefTare,    Key::LcTareTol,
    Key::StepSign,       Key::DialSign,     Key::RunCurrentMa,
    Key::HoldCurrentMa,  Key::Chopper,      Key::TorqueLimitUnm,
    Key::FerrLimitMdeg,  Key::FeedMnps,     Key::ResetSpeedMrps,
    Key::AccelSps2,      Key::LcBadMax,     Key::LcAgeMs,
    Key::EncAgeMs,       Key::MoveMarginMs, Key::Graduations,
};
// Added for a run (Production mode).
const Key kRunKeys[] = {
    Key::ResumeTolMdeg, Key::ReadingsPerPoint, Key::CrMidMnum,
    Key::CrSpanMnum,    Key::ReadStopUnm,
};

int32_t median(const int32_t* v, int n) {
  SAFECRACKER_ASSERT(v != nullptr);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  int32_t sorted[kMaxReadings];
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j > 0 && sorted[j - 1] > v[i]) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v[i];
  }
  if (n % 2 == 1) {
    return sorted[n / 2];
  }
  return static_cast<int32_t>(
      (static_cast<int64_t>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2);
}

}  // namespace

const char* resetReasonName(ResetReason r) {
  SAFECRACKER_ASSERT(r <= ResetReason::Other);
  switch (r) {
    case ResetReason::PowerOn:
      return "power_on";
    case ResetReason::Software:
      return "software";
    case ResetReason::Watchdog:
      return "watchdog";
    case ResetReason::Panic:
      return "panic";
    case ResetReason::Brownout:
      return "brownout";
    case ResetReason::Other:
      return "other";
  }
  return "?";
}

Machine::Machine(const Deps& deps, const MachineConfig& config)
    : d_(deps), cfg_(config), out_(deps.links) {
  d_.sampler.setFaultSink(this);
  memset(cp_, 0, sizeof(cp_));
}

void Machine::begin(ResetReason reason, const char* assertPlace) {
  settings_.load(d_.store);  // all settings are in memory from here on
  resetReason_ = reason;
  char hash[65];
  passwordSet_ = updatePasswordHash(hash, sizeof(hash));
  (void)snprintf(assertPlace_, sizeof(assertPlace_), "%s",
                 assertPlace == nullptr ? "" : assertPlace);
  d_.stepper.disable();  // F10: safe state at power-up
  if (reason == ResetReason::PowerOn || reason == ResetReason::Software) {
    state_ = State::Stopped;
    autoReset_ = true;  // Stopped, then Resetting and Idle, without a command
  } else {
    // Watchdog reset, panic, brownout or an unexplained restart is a fault.
    fault_ = Fault::ResetReason;
    faultBits_ = faultBit(Fault::ResetReason);
    faultState_ = State::Stopped;
    d_.stepper.faultReaction();
    state_ = State::Aborted;
  }
  stateT0_ = d_.clock.nowUs();
  out_.state(state_, mode_, lastSeq_);
}

void Machine::faultRaised(Fault f) {
  SAFECRACKER_ASSERT(f != Fault::None && f < Fault::Count);
  pendingFaults_.fetch_or(faultBit(f));
}

// ---------------------------------------------------------------- units

int32_t Machine::mnumToMdeg(int64_t mnum) const {
  SAFECRACKER_ASSERT(grad() > 0);
  return static_cast<int32_t>(mnum * 360 / grad());
}

int32_t Machine::mdegToMnum(int32_t mdeg) const {
  SAFECRACKER_ASSERT(grad() > 0);
  const int64_t rel =
      (static_cast<int64_t>(mdeg) - zeroMdeg_) * settings_.get(Key::DialSign);
  const int64_t inTurn = ((rel % 360000) + 360000) % 360000;
  return static_cast<int32_t>(inTurn * grad() / 360);
}

int32_t Machine::dialMnum() const {
  if (!zeroSet_ || !settings_.isSet(Key::Graduations) ||
      !settings_.isSet(Key::DialSign)) {
    return 0;
  }
  return mdegToMnum(d_.sampler.angleMdeg());
}

// Encoder travel to reach dial number `toMnum`. dir: +1 through rising
// numbers, -1 through falling numbers, 0 the shorter way.
int32_t Machine::deltaToNumber(int32_t toMnum, int32_t dir,
                               int32_t turns) const {
  SAFECRACKER_ASSERT(grad() > 0);
  const int64_t full = static_cast<int64_t>(grad()) * 1000;
  const int64_t cur = mdegToMnum(d_.sampler.angleMdeg());
  int64_t d = ((toMnum - cur) % full + full) % full;
  if (dir < 0) {
    if (d != 0) {
      d -= full;
    }
    d -= static_cast<int64_t>(turns) * full;
  } else {
    if (dir == 0 && d > full / 2) {
      d -= full;
    }
    d += static_cast<int64_t>(turns) * full;
  }
  return mnumToMdeg(d) * settings_.get(Key::DialSign);
}

uint32_t Machine::feedMHz(int32_t mnps) const {
  SAFECRACKER_ASSERT(grad() > 0);
  const int64_t mHz = static_cast<int64_t>(mnps) * cfg_.stepsPerRev / grad();
  return mHz > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(mHz);
}

int32_t Machine::unmToCounts(int64_t unm) const {
  SAFECRACKER_ASSERT(unm >= 0);
  const int64_t c = unm * settings_.get(Key::LcCountsPerMnm) / 1000;
  return c > INT32_MAX ? INT32_MAX : static_cast<int32_t>(c);
}

// -------------------------------------------------------- state machine

void Machine::enter(State s) {
  state_ = s;
  step_ = 0;
  stateT0_ = d_.clock.nowUs();
  out_.state(s, mode_, lastSeq_);
}

void Machine::complete() {
  State next = state_;
  if (onStateComplete(state_, mode_, next)) {
    enter(next);
  }
}

void Machine::abortWith(uint32_t bits) {
  SAFECRACKER_ASSERT(bits != 0);
  faultBits_ |= bits;
  if (!inCleared(state_)) {
    return;  // already Aborting or Aborted: the first fault stays on record
  }
  d_.stepper.faultReaction();
  fault_ = Fault::None;
  for (uint8_t i = 1; i < static_cast<uint8_t>(Fault::Count); ++i) {
    if ((bits & (1u << i)) != 0) {
      fault_ = static_cast<Fault>(i);
      break;
    }
  }
  faultState_ = state_;
  enter(State::Aborting);
}

// A fault detected in the Procedure task: fault reaction here, then Abort.
void Machine::fail(Fault f) {
  SAFECRACKER_ASSERT(f != Fault::None && f < Fault::Count);
  d_.stepper.faultReaction();
  abortWith(faultBit(f));
}

bool Machine::startAllowed(Key& missing, const char*& why) const {
  why = startHold_;
  if (why != nullptr) {
    return false;  // an update is being written or awaits confirmation
  }
  if (!settings_.require(kRobotKeys, sizeof(kRobotKeys) / sizeof(kRobotKeys[0]),
                         missing)) {
    return false;
  }
  if (mode_ == UnitMode::Production) {
    if (!settings_.require(kRunKeys, sizeof(kRunKeys) / sizeof(kRunKeys[0]),
                           missing)) {
      return false;
    }
    if (!zeroSet_) {
      why = "dial_position_not_set";
      return false;
    }
    // A stop rise below one load cell count could never be reached.
    if (unmToCounts(settings_.get(Key::ReadStopUnm)) < 1) {
      why = "stop_too_small";
      return false;
    }
  }
  return true;
}

void Machine::command(Command c, uint32_t id, bool fromHost) {
  // The firmware's own commands carry no id, so they get no reply.
  SAFECRACKER_ASSERT(fromHost || id == 0);
  // Stop pressed again in Stopping: the driver is disabled at once.
  if (c == Command::Stop && state_ == State::Stopping) {
    d_.stepper.forceStop();
    d_.stepper.disable();
    if (fromHost) {
      out_.ack(id, true, nullptr);
    }
    return;
  }
  const Transition t = onCommand(state_, mode_, c);
  if (!t.accepted) {
    if (fromHost) {
      out_.ack(id, false, "wrong_state");
    }
    return;
  }
  if (c == Command::Start) {
    Key missing = Key::Count;
    const char* why = nullptr;
    if (!startAllowed(missing, why)) {
      char text[40];
      if (why == nullptr) {
        const int n = snprintf(text, sizeof(text), "not_set:%s",
                               Settings::def(missing).name);
        why = (n > 0 && n < static_cast<int>(sizeof(text))) ? text : "not_set";
      }
      if (fromHost) {
        out_.ack(id, false, why);
      }
      return;
    }
  }
  if (fromHost) {
    out_.ack(id, true, nullptr);
  }
  if (c == Command::Abort) {
    d_.stepper.faultReaction();
    fault_ = Fault::None;
    faultState_ = state_;
  }
  enter(t.next);
}

// --------------------------------------------------------------- moves

// Sets the speed and the acceleration, then commands the motion of the move
// in move_.
Status Machine::commandMotion(int32_t steps, uint32_t feed, uint32_t accel) {
  SAFECRACKER_ASSERT(move_.kind != MoveKind::None);
  SAFECRACKER_ASSERT(accel > 0);
  Status s = d_.stepper.setAcceleration(accel);
  if (s == Status::Ok) {
    s = d_.stepper.setSpeedInMilliHz(move_.slowStart ? feed : move_.speedMHz);
  }
  if (s != Status::Ok || move_.dir == 0) {
    return s;
  }
  if (move_.kind == MoveKind::Jog) {
    return move_.dir * settings_.get(Key::StepSign) > 0
               ? d_.stepper.runForward()
               : d_.stepper.runBackward();
  }
  return d_.stepper.move(steps);
}

// Motion timeout: the expected time of the move plus the margin.
int64_t Machine::moveDeadline(int64_t now, int32_t steps, uint32_t feed,
                              uint32_t accel) const {
  SAFECRACKER_ASSERT(move_.speedMHz > 0 && feed > 0 && accel > 0);
  if (move_.kind == MoveKind::Jog) {
    return INT64_MAX;
  }
  int64_t expected = iabs(steps) * 1000000000LL / move_.speedMHz;
  if (move_.slowStart) {
    const int64_t slowSteps =
        static_cast<int64_t>(kReversalMdeg) * 2 * cfg_.stepsPerRev / 360000 + 1;
    expected += slowSteps * 1000000000LL / feed;
  }
  expected +=
      2LL * move_.speedMHz * 1000 / accel;  // 2 x (speed / acceleration)
  return now + expected +
         static_cast<int64_t>(settings_.get(Key::MoveMarginMs)) * 1000;
}

Status Machine::beginMove(MoveKind kind, uint32_t id, int32_t deltaMdeg,
                          uint32_t speedMHz) {
  SAFECRACKER_ASSERT(kind != MoveKind::None);
  if (move_.kind != MoveKind::None) {
    return Status::Refused;
  }
  if (!checkDriver()) {  // driver flags are read before every move
    return Status::IoError;
  }
  if (speedMHz == 0) {
    return Status::Invalid;
  }
  const int64_t now = d_.clock.nowUs();
  const int64_t num = static_cast<int64_t>(deltaMdeg) * cfg_.stepsPerRev *
                      settings_.get(Key::StepSign);
  const int32_t steps =
      static_cast<int32_t>((num + (num >= 0 ? 180000 : -180000)) / 360000);
  const int32_t dir = deltaMdeg > 0 ? 1 : (deltaMdeg < 0 ? -1 : 0);
  const uint32_t feed = feedMHz(settings_.get(Key::FeedMnps));
  const uint32_t accel = static_cast<uint32_t>(settings_.get(Key::AccelSps2));

  move_ = Move{};
  move_.kind = kind;
  move_.id = id;
  move_.s0 = d_.sampler.nextSeq();
  move_.startMdeg = d_.sampler.angleMdeg();
  move_.dir = dir;
  move_.speedMHz = speedMHz;
  // Every reversal starts at the measurement feed rate, and its first degree
  // is marked as not for fitting. The first move after an enable counts as a
  // reversal, because the state of the backlash is not known.
  if (dir != 0 && dir != lastDir_) {
    d_.sampler.markReversal();
    move_.slowStart = speedMHz > feed;
  }
  d_.flashMutex.lock();  // held for the whole of every move
  flashHeld_ = true;
  const Status s = commandMotion(steps, feed, accel);
  if (s != Status::Ok) {
    d_.flashMutex.unlock();
    flashHeld_ = false;
    move_.kind = MoveKind::None;
    return s;
  }
  if (dir != 0) {
    lastDir_ = dir;
  }
  move_.deadlineUs = moveDeadline(now, steps, feed, accel);
  return Status::Ok;
}

bool Machine::moveFinished(int64_t now) {
  if (move_.kind == MoveKind::None) {
    return true;
  }
  SAFECRACKER_ASSERT(move_.speedMHz > 0);  // beginMove refuses a speed of 0
  if (move_.slowStart && iabs(static_cast<int64_t>(d_.sampler.angleMdeg()) -
                              move_.startMdeg) >= kReversalMdeg) {
    move_.slowStart = false;
    const Status s = d_.stepper.setSpeedInMilliHz(move_.speedMHz);
    if (s != Status::Ok && s != Status::Latched) {
      fail(Fault::DriverComm);
      return false;
    }
  }
  if (now > move_.deadlineUs) {
    fail(Fault::MotionTimeout);
    return false;
  }
  if (!move_.stopping) {
    // Motion the host commands directly stops when the host goes quiet, and
    // a jog stops when its button is no longer held.
    if (move_.id != 0 && now - lastHostUs_ > kHeartbeatTimeoutUs) {
      move_.why = "heartbeat";
      move_.stopping = true;
    } else if (move_.kind == MoveKind::Jog && now > move_.holdUntilUs) {
      move_.why = "released";
      move_.stopping = true;
    }
    if (move_.stopping) {
      move_.collecting = false;
      d_.stepper.stopMove();
    }
  }
  return !d_.stepper.isRunning();
}

// The outcome of the reading that has just ended. A reading that reached the
// end of its travel without the load rising found no contact point, and is
// not fitted. A CNC probing move ends the same way: "If the probe is not
// tripped before the destination is reached G38.2 and G38.4 will signal an
// error" (LinuxCNC G-code reference, G38.n).
const char* Machine::readingResult(FitResult& r, bool& ok) const {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Read);
  SAFECRACKER_ASSERT(nPoints_ <= kFitMaxPoints);
  ok = false;
  if (!move_.triggered) {
    return "no_contact";
  }
  if (move_.overflow) {
    return "too_long";
  }
  r = fitContactPoint(points_, nPoints_);
  ok = r.status == FitStatus::Ok;
  return fitStatusName(r.status);
}

void Machine::reportMoveDone(const char* why) {
  SAFECRACKER_ASSERT(why != nullptr);
  SAFECRACKER_ASSERT(move_.kind != MoveKind::None && move_.id != 0);
  const bool measured =
      strcmp(why, "target") == 0 || strcmp(why, "torque_stop") == 0;
  if (move_.kind == MoveKind::Read && measured) {
    FitResult r{};
    bool ok = false;
    const char* fit = readingResult(r, ok);
    out_.doneReading(move_.id, why, move_.s0, lastSeq_, fit, ok,
                     ok ? mdegToMnum(r.breakpointMdeg) : 0);
  } else {
    out_.done(move_.id, why, move_.s0, lastSeq_);
  }
}

void Machine::endMove(const char* why) {
  if (move_.kind == MoveKind::None) {
    return;
  }
  // beginMove took the flash mutex, and it is held for the whole move.
  SAFECRACKER_ASSERT(flashHeld_);
  d_.flashMutex.unlock();
  flashHeld_ = false;
  if (move_.id != 0) {
    reportMoveDone(why);
  }
  move_.kind = MoveKind::None;
}

// ------------------------------------------------------ state activities

bool Machine::selfTestNow(bool& drv, bool& enc, bool& lc) {
  DriverStatus ds{};
  drv = d_.stepper.readStatus(ds) == Status::Ok;  // driver communication
  enc = d_.angle.selfTest() == Status::Ok;        // magnet status
  lc = d_.loadCell.selfTest() == Status::Ok;
  return drv && enc && lc;
}

bool Machine::checkDriver() {
  DriverStatus ds{};
  if (d_.stepper.readStatus(ds) != Status::Ok) {
    fail(Fault::DriverComm);
    return false;
  }
  if (ds.anyError()) {
    fail(Fault::Driver);
    return false;
  }
  if (ds.overtempWarning && !otpwReported_) {
    out_.event("otpw", lastSeq_);  // warning only
  }
  otpwReported_ = ds.overtempWarning;
  return true;
}

Status Machine::enableDriver() {
  // Start was accepted, so every setting read here has a value.
  SAFECRACKER_ASSERT(state_ == State::Starting);
  SamplerLimits lim{};
  lim.refTare = settings_.get(Key::LcRefTare);
  lim.torqueLimitCounts = unmToCounts(settings_.get(Key::TorqueLimitUnm));
  lim.ferrLimitMdeg = settings_.get(Key::FerrLimitMdeg);
  lim.stepSign = settings_.get(Key::StepSign);
  lim.stepsPerRev = cfg_.stepsPerRev;
  lim.lcBadMax = settings_.get(Key::LcBadMax);
  lim.lcAgeUs = static_cast<int64_t>(settings_.get(Key::LcAgeMs)) * 1000;
  lim.encAgeUs = static_cast<int64_t>(settings_.get(Key::EncAgeMs)) * 1000;
  lim.lcLatencyUs = settings_.get(Key::LcLatencyUs);
  lim.encLatencyUs = settings_.get(Key::EncLatencyUs);
  d_.sampler.configure(lim);

  DriverConfig dc{};
  dc.runCurrentMa = settings_.get(Key::RunCurrentMa);
  dc.holdCurrentMa = settings_.get(Key::HoldCurrentMa);
  dc.chopper = settings_.get(Key::Chopper);
  dc.toff = settings_.get(Key::ScToff);
  dc.tbl = settings_.get(Key::ScTbl);
  dc.hstrt = settings_.get(Key::ScHstrt);
  dc.hend = settings_.get(Key::ScHend);
  Status s = d_.angle.configure(settings_.get(Key::EncFilter));
  if (s == Status::Ok) {
    s = d_.stepper.configure(dc);
  }
  if (s == Status::Ok) {
    s = d_.stepper.enable();
  }
  if (s != Status::Ok) {
    return s;
  }
  d_.sampler.syncFollowing();
  lastDriverPollUs_ = d_.clock.nowUs();
  lastDir_ = 0;
  return Status::Ok;
}

void Machine::tickResetting(int64_t now) {
  SAFECRACKER_ASSERT(step_ == 0 || step_ == 1);
  if (step_ == 0) {
    d_.stepper.disable();  // no hazardous motion in this state
    stCount_ = 0;
    step_ = 1;
    return;
  }
  if (now - stateT0_ < kSelfTestUs) {
    return;
  }
  bool drv = false, enc = false, lc = false;
  (void)selfTestNow(drv, enc, lc);
  lc = lc && stCount_ > 0;  // load cell samples arrived
  out_.selfTest(drv, enc, lc, stCount_ > 0 ? stMax_ - stMin_ : 0, lastSeq_);
  if (drv && enc && lc) {
    complete();
  } else {
    fail(Fault::SelfTest);
  }
}

void Machine::tickStarting() {
  static_assert(kTareSamples > 0, "the tare is a mean over these samples");
  SAFECRACKER_ASSERT(step_ == 0 || step_ == 1);
  if (step_ == 0) {
    if (enableDriver() != Status::Ok) {
      fail(Fault::DriverComm);
      return;
    }
    tareSum_ = 0;
    tareN_ = 0;
    step_ = 1;
    return;
  }
  if (tareN_ < kTareSamples) {
    return;  // onSample() is still collecting the tare
  }
  // This tare sets only the zero of the logged torque. It must lie close to
  // the reference tare value, or Starting refuses to go on.
  runTare_ = static_cast<int32_t>(tareSum_ / tareN_);
  const int32_t tol = unmToCounts(settings_.get(Key::LcTareTol));
  if (iabs(static_cast<int64_t>(runTare_) - settings_.get(Key::LcRefTare)) >
      tol) {
    fail(Fault::Tare);
    return;
  }
  out_.eventValue("tare", lastSeq_, "counts", runTare_);
  procStep_ = 0;
  side_ = 0;
  index_ = 0;
  repeats_ = 0;
  complete();
}

void Machine::tickManual(int64_t now) {
  if (move_.kind != MoveKind::None && moveFinished(now) &&
      state_ == State::Execute) {
    endMove(move_.why);
  }
}

// Readings at one position: the steps of "One reading" in the design. The
// reset move and the other phases of the procedure are not written yet.
// Turns toward one side of the contact region at the measurement feed rate.
Status Machine::procStartReading() {
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  nPoints_ = 0;
  const int32_t span = mnumToMdeg(settings_.get(Key::CrSpanMnum)) *
                       settings_.get(Key::DialSign) * (side_ == 0 ? -1 : 1);
  const Status s =
      beginMove(MoveKind::Read, 0, span, feedMHz(settings_.get(Key::FeedMnps)));
  move_.collecting = true;
  move_.stopCounts = unmToCounts(settings_.get(Key::ReadStopUnm));
  return s;
}

// Fits the reading that has just ended, then repeats it, moves on to the
// next reading, or completes the position.
void Machine::procFinishReading() {
  const int32_t mid = settings_.get(Key::CrMidMnum);
  const int n = settings_.get(Key::ReadingsPerPoint);
  SAFECRACKER_ASSERT(side_ == 0 || side_ == 1);
  SAFECRACKER_ASSERT(index_ >= 0 && index_ < kMaxReadings);
  SAFECRACKER_ASSERT(n >= 1 && n <= kMaxReadings);
  FitResult r{};
  bool ok = false;
  const char* fit = readingResult(r, ok);
  endMove(move_.why);
  out_.reading(side_, index_, fit, ok, ok ? mdegToMnum(r.breakpointMdeg) : 0,
               lastSeq_);
  procStep_ = 0;
  if (ok) {
    cp_[side_][index_++] = r.breakpointMdeg;
    repeats_ = 0;
  } else if (++repeats_ > kMaxRepeats) {
    // A reading that keeps being rejected: hold and ask on the dashboard.
    repeats_ = 0;
    out_.event("reading_rejected", lastSeq_);
    command(Command::Hold, 0, false);
    return;
  }
  if (index_ >= n) {
    index_ = 0;
    ++side_;
  }
  if (side_ >= 2) {
    // Keep the median of the readings on each side.
    out_.position(mid, mdegToMnum(median(cp_[0], n)),
                  mdegToMnum(median(cp_[1], n)), lastSeq_);
    complete();
  }
}

void Machine::tickProcedure(int64_t now) {
  SAFECRACKER_ASSERT(procStep_ >= 0 && procStep_ <= 3);
  Status s = Status::Ok;
  switch (procStep_) {
    case 0:  // go to the middle of the contact region
      s = beginMove(MoveKind::Goto, 0,
                    deltaToNumber(settings_.get(Key::CrMidMnum), 0, 0),
                    resetMHz());
      procStep_ = 1;
      break;
    case 1:
      if (moveFinished(now) && state_ == State::Execute) {
        endMove("target");
        procStep_ = 2;
      }
      break;
    case 2:
      s = procStartReading();
      procStep_ = 3;
      break;
    case 3:
      if (moveFinished(now) && state_ == State::Execute) {
        procFinishReading();
      }
      break;
    default:
      procStep_ = 0;
      break;
  }
  if (s != Status::Ok && state_ == State::Execute) {
    fail(Fault::DriverComm);
  }
}

void Machine::tickClearing() {
  // The fault condition must be gone before the latch is reset.
  if (d_.stepper.stopButtonPressed()) {
    fail(Fault::StopButton);
    return;
  }
  if (d_.angle.selfTest() != Status::Ok) {
    fail(Fault::Encoder);
    return;
  }
  d_.stepper.resetLatch();
  // A driver that reset itself is back at its reset values, so the whole
  // configuration is written again.
  Key missing = Key::Count;
  if (settings_.require(kRobotKeys, sizeof(kRobotKeys) / sizeof(kRobotKeys[0]),
                        missing)) {
    DriverConfig dc{};
    dc.runCurrentMa = settings_.get(Key::RunCurrentMa);
    dc.holdCurrentMa = settings_.get(Key::HoldCurrentMa);
    dc.chopper = settings_.get(Key::Chopper);
    dc.toff = settings_.get(Key::ScToff);
    dc.tbl = settings_.get(Key::ScTbl);
    dc.hstrt = settings_.get(Key::ScHstrt);
    dc.hend = settings_.get(Key::ScHend);
    if (d_.stepper.configure(dc) != Status::Ok) {
      fail(Fault::DriverComm);
      return;
    }
  }
  if (!checkDriver()) {
    return;
  }
  fault_ = Fault::None;
  faultBits_ = 0;
  complete();
}

// Checks that run on every tick, whatever the state.
void Machine::tickSupervision(int64_t now) {
  const uint32_t bits = pendingFaults_.exchange(0);
  if (bits != 0) {
    abortWith(bits);
  }
  if (d_.stepper.enabled()) {
    if (d_.stepper.stopButtonPressed()) {
      fail(Fault::StopButton);
    } else if (now - lastDriverPollUs_ >= kDriverPollUs) {
      lastDriverPollUs_ = now;
      (void)checkDriver();  // a fault found here has already raised Abort
    }
  }
  if (autoReset_ && state_ == State::Stopped) {
    autoReset_ = false;
    command(Command::Reset, 0, false);
  }
  // The driver is enabled only in the states whose row in the design's
  // state table allows it. Anywhere else, an enabled driver is a defect.
  SAFECRACKER_ASSERT(!d_.stepper.enabled() || state_ == State::Starting ||
                     state_ == State::Execute || state_ == State::Holding ||
                     state_ == State::Held || state_ == State::Unholding ||
                     state_ == State::Completing || state_ == State::Stopping);
}

// Holding: controlled stop with the driver left enabled (stop category 2).
// Stopping: controlled stop, then the driver is disabled (stop category 1).
void Machine::tickControlledStop(bool disable) {
  SAFECRACKER_ASSERT(state_ == State::Holding || state_ == State::Stopping);
  if (step_ == 0) {
    d_.stepper.stopMove();
    step_ = 1;
  } else if (!d_.stepper.isRunning()) {
    endMove(disable ? "stopped" : "held");
    if (disable) {
      d_.stepper.disable();
    } else {
      holdMdeg_ = d_.sampler.angleMdeg();
    }
    complete();
  }
}

void Machine::tickUnholding() {
  SAFECRACKER_ASSERT(state_ == State::Unholding);
  bool drv = false, enc = false, lc = false;
  const bool moved = iabs(static_cast<int64_t>(d_.sampler.angleMdeg()) -
                          holdMdeg_) > settings_.get(Key::ResumeTolMdeg);
  if (!selfTestNow(drv, enc, lc) || moved) {
    out_.selfTest(drv, enc, lc, 0, lastSeq_);
    fail(Fault::SelfTest);
  } else {
    procStep_ = 0;  // the interrupted reading starts again
    complete();
  }
}

void Machine::tick() {
  const int64_t now = d_.clock.nowUs();
  tickSupervision(now);
  switch (state_) {
    case State::Resetting:
      tickResetting(now);
      break;
    case State::Starting:
      tickStarting();
      break;
    case State::Execute:
      if (mode_ == UnitMode::Manual) {
        tickManual(now);
      } else {
        tickProcedure(now);
      }
      break;
    case State::Holding:
      tickControlledStop(false);
      break;
    case State::Unholding:
      tickUnholding();
      break;
    case State::Completing:
      d_.stepper.disable();
      complete();
      break;
    case State::Stopping:
      tickControlledStop(true);
      break;
    case State::Aborting:
      // Uncontrolled stop (stop category 0): the fault reaction has run.
      endMove("fault");
      out_.fault(fault_, faultBits_, faultState_, lastSeq_, now,
                 d_.sampler.angleMdeg(), d_.sampler.lastRaw());
      complete();
      break;
    case State::Clearing:
      tickClearing();
      break;
    default:
      break;  // Stopped, Idle, Held, Complete, Aborted: waiting for a command
  }
}

void Machine::onSample(const Sample& s) {
  lastSeq_ = s.seq;
  recent_[s.seq % kResendSamples] = s;
  if (recentCount_ < kResendSamples) {
    ++recentCount_;
  }
  out_.sample(s);
  if ((s.flags & kFlagBad) != 0) {
    return;
  }
  if (state_ == State::Resetting && step_ == 1) {
    if (stCount_ == 0 || s.raw < stMin_) stMin_ = s.raw;
    if (stCount_ == 0 || s.raw > stMax_) stMax_ = s.raw;
    ++stCount_;
  }
  if (state_ == State::Starting && step_ == 1 && tareN_ < kTareSamples) {
    tareSum_ += s.raw;
    ++tareN_;
  }
  // A sample taken before the move began can still arrive here, because it
  // waits up to 1 ms for its dial angle. It is not part of the reading.
  if (move_.kind == MoveKind::Read && move_.collecting && s.seq >= move_.s0 &&
      (s.flags & (kFlagUnpaired | kFlagNotForFit)) == 0) {
    readingSample(s);
  }
}

// One sample of a reading, past the reversal zone. It goes to the fit. The
// first degree of travel sets the reading's baseline; after that the reading
// ends when the load is the stop setting away from the baseline. Until the
// baseline is known, and always, the torque limit protects the lock.
void Machine::readingSample(const Sample& s) {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Read && move_.collecting);
  SAFECRACKER_ASSERT(move_.stopCounts > 0);
  if (nPoints_ < kFitMaxPoints) {
    points_[nPoints_++] = {s.angleMdeg, s.raw};
  } else {
    move_.overflow = true;
  }
  if (!move_.baseSet) {
    if (move_.baseN == 0) {
      move_.baseStartMdeg = s.angleMdeg;
    }
    move_.baseSum += s.raw;
    ++move_.baseN;
    if (iabs(static_cast<int64_t>(s.angleMdeg) - move_.baseStartMdeg) >=
        kBaselineMdeg) {
      move_.baseCounts = static_cast<int32_t>(move_.baseSum / move_.baseN);
      move_.baseSet = true;
    }
    return;
  }
  if (iabs(static_cast<int64_t>(s.raw) - move_.baseCounts) >=
      move_.stopCounts) {
    move_.collecting = false;
    move_.triggered = true;
    move_.stopping = true;
    move_.why = "torque_stop";
    d_.stepper.stopMove();
  }
}

// ------------------------------------------------------------- host link

void Machine::sendHello() {
  SAFECRACKER_ASSERT(cfg_.fwVersion != nullptr);
  HelloInfo h{};
  h.fw = cfg_.fwVersion;
  h.simulated = cfg_.simulated;
  h.angleName = d_.angle.name();
  h.angleCountsPerRev = d_.angle.countsPerRev();
  h.angleLatencyUs = settings_.get(Key::EncLatencyUs);
  h.loadName = d_.loadCell.name();
  h.loadLatencyUs = settings_.get(Key::LcLatencyUs);
  h.logName = d_.log.name();
  h.logSurvivesPowerLoss = d_.log.survivesPowerLoss();
  h.resetReason = resetReasonName(resetReason_);
  out_.hello(h);
  if (assertPlace_[0] != '\0') {
    // The restart that `reset` names followed a failed assertion.
    out_.eventText("assert", lastSeq_, "at", assertPlace_);
  }
}

void Machine::reportSettings() {
  for (size_t i = 0; i < kKeyCount; ++i) {
    const Key k = static_cast<Key>(i);
    out_.setting(Settings::def(k), settings_.isSet(k), settings_.get(k));
  }
}

void Machine::onNetwork(const NetworkInfo& n) {
  SAFECRACKER_ASSERT(n.host != nullptr);
  const bool changed = n.online != net_.online || n.port != net_.port ||
                       strcmp(n.ip, net_.ip) != 0;
  net_ = n;
  if (changed) {
    out_.network(net_.online, net_.ip, net_.host, net_.port, lastSeq_);
  }
}

// Sends again the samples from `from` on that are still in RAM.
void Machine::resend(uint32_t from) {
  if (recentCount_ == 0) {
    return;
  }
  SAFECRACKER_ASSERT(recentCount_ <= kResendSamples);
  const uint32_t oldest =
      lastSeq_ >= recentCount_ - 1
          ? lastSeq_ - static_cast<uint32_t>(recentCount_ - 1)
          : 0;
  uint32_t seq = from > oldest ? from : oldest;
  for (size_t i = 0; i < kResendSamples && seq <= lastSeq_; ++i, ++seq) {
    const Sample& s = recent_[seq % kResendSamples];
    if (s.seq == seq) {
      out_.sample(s);
    }
  }
}

void Machine::handleLine(const char* line, size_t len, size_t link) {
  // `link` is the number LinkSwitch::add gave the caller. The line itself
  // comes from outside and is checked by the parser.
  SAFECRACKER_ASSERT(link < d_.links.count());
  Message m{};
  const ParseResult parsed = parser_.parse(line, len, m);
  if (link != d_.links.active()) {
    // "The firmware takes commands from whichever link sent the latest
    // hello and streams data to it" (dashboard document).
    if (parsed != ParseResult::Ok || m.type != MsgType::Hello) {
      ++ignoredLines_;
      return;
    }
    d_.links.select(link);
  }
  if (parsed != ParseResult::Ok) {
    ++badLines_;
    // A command that cannot be understood is refused, not met with silence,
    // when its id can be read. Grbl answers every line it cannot parse with
    // "error:x" (Grbl interface, "Grbl Response Messages").
    if (m.type == MsgType::Cmd && m.hasId) {
      out_.ack(m.id, false, "bad_command");
    }
    return;
  }
  lastHostUs_ = d_.clock.nowUs();
  switch (m.type) {
    case MsgType::Hello:
      sendHello();
      out_.state(state_, mode_, lastSeq_);
      if (faultBits_ != 0) {
        out_.fault(fault_, faultBits_, faultState_, lastSeq_, lastHostUs_,
                   d_.sampler.angleMdeg(), d_.sampler.lastRaw());
      }
      reportSettings();
      if (net_.port != 0) {
        out_.network(net_.online, net_.ip, net_.host, net_.port, lastSeq_);
      }
      reportUpdateStatus();
      break;
    case MsgType::Ping:
      out_.pong(m.n);
      break;
    case MsgType::Resend:
      resend(m.from);
      break;
    case MsgType::Cmd:
      handleCommand(m);
      break;
  }
}

void Machine::cmdMode(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Mode);
  if (!modeChangeAllowed(state_)) {
    out_.ack(m.id, false, "wrong_state");
    return;
  }
  mode_ = m.mode;
  out_.ack(m.id, true, nullptr);
  out_.state(state_, mode_, lastSeq_);
}

void Machine::cmdSetting(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Set || m.op == Op::Unset);
  // Settings change only in Idle.
  if (state_ != State::Idle) {
    out_.ack(m.id, false, "wrong_state");
    return;
  }
  Key k = Key::Count;
  if (!Settings::find(m.key, k)) {
    out_.ack(m.id, false, "unknown_key");
    return;
  }
  if (m.op == Op::Unset) {
    settings_.unset(k);
  } else if (settings_.set(k, m.value) != Status::Ok) {
    out_.ack(m.id, false, "out_of_range");
    return;
  }
  if (Settings::def(k).layer == Layer::Robot) {
    d_.flashMutex.lock();  // flash is written only under the flash mutex
    const Status s = settings_.save(k, d_.store);
    d_.flashMutex.unlock();
    if (s != Status::Ok) {
      out_.ack(m.id, false, "store_failed");
      return;
    }
  }
  out_.ack(m.id, true, nullptr);
  out_.setting(Settings::def(k), settings_.isSet(k), settings_.get(k));
}

namespace {

// The hash is kept as eight 32-bit words, because the settings store holds
// 32-bit numbers.
constexpr int kHashWords = 8;
constexpr const char* kHashKeys[kHashWords] = {"upd_k0", "upd_k1", "upd_k2",
                                               "upd_k3", "upd_k4", "upd_k5",
                                               "upd_k6", "upd_k7"};

uint32_t hexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return static_cast<uint32_t>(c - '0');
  }
  const char lower = static_cast<char>(c | 0x20);
  SAFECRACKER_ASSERT(lower >= 'a' && lower <= 'f');  // the parser checked it
  return static_cast<uint32_t>(lower - 'a') + 10;
}

}  // namespace

void Machine::holdStart(const char* why) {
  SAFECRACKER_ASSERT(!updating_);  // an update in course keeps its own hold
  startHold_ = why;
}

bool Machine::updateAllowed() const {
  return (state_ == State::Idle || state_ == State::Stopped) &&
         !d_.stepper.enabled() && startHold_ == nullptr;
}

bool Machine::updateBegin() {
  if (!updateAllowed()) {
    return false;
  }
  SAFECRACKER_ASSERT(!updating_);  // an update in course holds Start
  d_.flashMutex.lock();  // flash is written only under the flash mutex
  updating_ = true;
  startHold_ = "updating";
  updatePct_ = -1;
  out_.update(lastSeq_, "start", -1, nullptr);
  return true;
}

// One event for each 10% of the image.
void Machine::updateProgress(uint32_t done, uint32_t total) {
  if (!updating_ || total == 0 || done > total) {
    return;
  }
  const int32_t pct =
      static_cast<int32_t>(static_cast<uint64_t>(done) * 10 / total) * 10;
  if (pct != updatePct_) {
    updatePct_ = pct;
    out_.update(lastSeq_, "receiving", pct, nullptr);
  }
}

void Machine::updateEnd(bool ok, const char* why) {
  if (!updating_) {
    // Refused before the first write: a wrong password. The failure is
    // still reported, as authentication failures always are (OWASP Logging
    // Cheat Sheet).
    if (!ok) {
      out_.update(lastSeq_, "failed", -1, why != nullptr ? why : "unknown");
    }
    return;
  }
  SAFECRACKER_ASSERT(startHold_ != nullptr);  // set by updateBegin
  updating_ = false;
  d_.flashMutex.unlock();
  if (ok) {
    // Start stays refused: the restart into the new firmware follows.
    out_.update(lastSeq_, "written", -1, nullptr);
  } else {
    startHold_ = nullptr;
    out_.update(lastSeq_, "failed", -1, why != nullptr ? why : "unknown");
  }
}

void Machine::onUpdateResult(UpdateResult r) {
  updateResult_ = r;
  reportUpdateStatus();
}

void Machine::reportUpdateStatus() {
  out_.updateStatus(lastSeq_, updateResultName(updateResult_), passwordSet_,
                    updateKeyId_);
}

bool Machine::updatePasswordHash(char* out, size_t size) {
  SAFECRACKER_ASSERT(out != nullptr && size >= 65);
  for (int i = 0; i < kHashWords; ++i) {
    int32_t word = 0;
    if (!d_.store.get(kHashKeys[i], word)) {
      out[0] = '\0';
      return false;
    }
    (void)snprintf(out + static_cast<size_t>(i) * 8, 9, "%08x",
                   static_cast<unsigned>(word));
  }
  return true;
}

// The password protects the firmware itself, so its hash is accepted only
// on the USB link (link 0): a device on the network cannot replace it and
// then send its own firmware. Returns the reason for a refusal.
const char* Machine::cmdUpdatePassword(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::UpdatePassword);
  if (d_.links.active() != 0) {
    return "usb_only";
  }
  if (!updateAllowed()) {
    return startHold_ != nullptr ? startHold_ : "wrong_state";
  }
  Status s = Status::Ok;
  d_.flashMutex.lock();  // flash is written only under the flash mutex
  for (int i = 0; i < kHashWords && s == Status::Ok; ++i) {
    if (m.sha256[0] == '\0') {
      s = d_.store.remove(kHashKeys[i]);
      continue;
    }
    uint32_t word = 0;
    for (int j = 0; j < 8; ++j) {
      word = (word << 4) | hexDigit(m.sha256[i * 8 + j]);
    }
    s = d_.store.put(kHashKeys[i], static_cast<int32_t>(word));
  }
  d_.flashMutex.unlock();
  ++passwordChanges_;
  char hash[65];
  passwordSet_ = updatePasswordHash(hash, sizeof(hash));
  return s == Status::Ok ? nullptr : "store_failed";
}

uint32_t Machine::resetMHz() const {
  const int64_t mHz = static_cast<int64_t>(settings_.get(Key::ResetSpeedMrps)) *
                      cfg_.stepsPerRev;
  return mHz > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(mHz);
}

// cmdDial, cmdJog and cmdGotoOrRead return the reason the command is
// refused, or nullptr when it is accepted.
const char* Machine::cmdDial(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Dial);
  if (m.toMnum >= static_cast<int64_t>(grad()) * 1000) {
    return "out_of_range";
  }
  zeroMdeg_ = d_.sampler.angleMdeg() -
              settings_.get(Key::DialSign) * mnumToMdeg(m.toMnum);
  zeroSet_ = true;
  return nullptr;
}

const char* Machine::cmdJog(const Message& m, int64_t now, Status& s) {
  SAFECRACKER_ASSERT(m.op == Op::Jog);
  SAFECRACKER_ASSERT(m.dir == 1 || m.dir == -1);
  const uint32_t speed =
      m.mnps > 0 ? feedMHz(m.mnps) : feedMHz(settings_.get(Key::FeedMnps));
  if (speed > resetMHz()) {
    return "too_fast";
  }
  s = beginMove(MoveKind::Jog, m.id, m.dir * settings_.get(Key::DialSign),
                speed);
  move_.holdUntilUs = now + kHoldToRunUs;
  return nullptr;
}

const char* Machine::cmdGotoOrRead(const Message& m, Status& s) {
  SAFECRACKER_ASSERT(m.op == Op::Goto || m.op == Op::Read);
  if (!zeroSet_) {
    return "dial_position_not_set";
  }
  if (m.toMnum >= static_cast<int64_t>(grad()) * 1000) {
    return "out_of_range";
  }
  if (m.op == Op::Goto) {
    s = beginMove(MoveKind::Goto, m.id, deltaToNumber(m.toMnum, m.dir, m.turns),
                  resetMHz());
    return nullptr;
  }
  if (m.stopUnm == 0 && !settings_.isSet(Key::ReadStopUnm)) {
    return "not_set:rd_stop_unm";
  }
  const uint32_t speed =
      m.mnps > 0 ? feedMHz(m.mnps) : feedMHz(settings_.get(Key::FeedMnps));
  if (speed > resetMHz()) {
    return "too_fast";
  }
  const int32_t stopCounts =
      unmToCounts(m.stopUnm > 0 ? m.stopUnm : settings_.get(Key::ReadStopUnm));
  if (stopCounts < 1) {
    return "stop_too_small";  // below one load cell count: never reached
  }
  nPoints_ = 0;
  s = beginMove(MoveKind::Read, m.id, deltaToNumber(m.toMnum, m.dir, 0), speed);
  move_.collecting = true;
  move_.stopCounts = stopCounts;
  return nullptr;
}

// Jog, dial position, go to number and reading are the activity of Execute
// in Manual mode.
void Machine::cmdManual(const Message& m) {
  const int64_t now = d_.clock.nowUs();
  if (state_ != State::Execute || mode_ != UnitMode::Manual) {
    out_.ack(m.id, false, "wrong_state");
    return;
  }
  if (m.op == Op::Jog && move_.kind == MoveKind::Jog && !move_.stopping &&
      move_.dir == m.dir * settings_.get(Key::DialSign)) {
    move_.holdUntilUs = now + kHoldToRunUs;  // the button is still held
    out_.ack(m.id, true, nullptr);
    return;
  }
  if (move_.kind != MoveKind::None) {
    out_.ack(m.id, false, "busy");
    return;
  }
  Status s = Status::Ok;
  const char* why = nullptr;
  switch (m.op) {
    case Op::Dial:
      why = cmdDial(m);
      break;
    case Op::Jog:
      why = cmdJog(m, now, s);
      break;
    case Op::Goto:
    case Op::Read:
      why = cmdGotoOrRead(m, s);
      break;
    default:
      why = "unknown_op";
      break;
  }
  if (why != nullptr) {
    out_.ack(m.id, false, why);
  } else if (state_ != State::Execute) {
    out_.ack(m.id, false, "fault");  // the driver check before the move failed
  } else if (s != Status::Ok) {
    out_.ack(m.id, false, "refused");
  } else {
    out_.ack(m.id, true, nullptr);
  }
}

void Machine::handleCommand(const Message& m) {
  switch (m.op) {
    case Op::Packml:
      command(m.command, m.id, true);
      break;
    case Op::Mode:
      cmdMode(m);
      break;
    case Op::Settings:
      out_.ack(m.id, true, nullptr);
      reportSettings();
      break;
    case Op::Set:
    case Op::Unset:
      cmdSetting(m);
      break;
    case Op::UpdatePassword: {
      const char* why = cmdUpdatePassword(m);
      out_.ack(m.id, why == nullptr, why);
      if (why == nullptr) {
        reportUpdateStatus();
      }
      break;
    }
    default:
      cmdManual(m);
      break;
  }
}

}  // namespace safecracker
