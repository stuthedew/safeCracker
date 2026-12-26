#include "safecracker/machine.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "safecracker/assert.h"
#include "safecracker/crc32.h"

namespace safecracker {

namespace {

int64_t iabs(int64_t v) { return v < 0 ? -v : v; }

// Steps of Starting (Machine::tickStarting), in order: the run's file is
// asked for and awaited with the driver still disabled, then the driver is
// enabled, then the load cell is tared.
constexpr int kStartFile = 0;
constexpr int kStartWait = 1;
constexpr int kStartEnable = 2;
constexpr int kStartTare = 3;

// Steps of Resetting (Machine::tickResetting): the driver is disabled, the
// self-test takes load cell samples for kSelfTestUs, then the storage job
// that this Reset needs (resetStorage).
constexpr int kResetDisable = 0;
constexpr int kResetSelfTest = 1;
constexpr int kResetStorage = 2;

// Steps of Holding and Stopping (Machine::tickControlledStop): the move is
// told to stop, the motor comes to a stand, then the save ends.
constexpr int kStopMove = 0;
constexpr int kStopStand = 1;
constexpr int kStopSave = 2;

// Steps of Completing (Machine::tickCompleting): the driver is disabled and
// the run's last save asked for, then the save ends.
constexpr int kCompleteDisable = 0;
constexpr int kCompleteSave = 1;

// enter() starts every state at its first step.
static_assert(kStartFile == 0 && kResetDisable == 0 && kStopMove == 0 &&
              kCompleteDisable == 0);

// One line of the run header, `key=value`. False when it does not fit.
bool headerText(char* out, size_t size, size_t& len, const char* key,
                const char* value) {
  if (len >= size) {
    return false;
  }
  const int n = snprintf(out + len, size - len, "%s=%s\n", key, value);
  if (n <= 0 || static_cast<size_t>(n) >= size - len) {
    return false;
  }
  len += static_cast<size_t>(n);
  return true;
}

bool headerNumber(char* out, size_t size, size_t& len, const char* key,
                  int64_t value) {
  char text[24];
  const int n =
      snprintf(text, sizeof(text), "%lld", static_cast<long long>(value));
  return n > 0 && n < static_cast<int>(sizeof(text)) &&
         headerText(out, size, len, key, text);
}

// What the driver's registers are written from.
const Key kDriverKeys[] = {Key::RunCurrentMa, Key::HoldCurrentMa, Key::Chopper};
// Settings every enable of the driver needs: the protections and the motion
// values. None has a default (F20).
const Key kEnableKeys[] = {
    Key::LcCountsPerMnm, Key::LcRefTare,      Key::LcTareTol,
    Key::DialSign,       Key::RunCurrentMa,   Key::HoldCurrentMa,
    Key::Chopper,        Key::TorqueLimitUnm, Key::LcBadMax,
    Key::LcAgeMs,        Key::EncAgeMs,       Key::MoveMarginMs,
    Key::Graduations,    Key::FeedMnps,
};
// Added when the angle comes from the angle sensor: they compare the sensor
// with the step count, and the stand-in is the step count.
const Key kSensorKeys[] = {Key::StepSign, Key::FerrLimitMdeg};
// Added for a run (Production mode).
const Key kRunKeys[] = {
    Key::ResumeTolMdeg, Key::ReadingsPerPoint, Key::CrMidMnum,
    Key::CrSpanMnum,    Key::ReadStopUnm,
};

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
    : d_(deps),
      cfg_(config),
      out_(deps.links),
      proc_(settings_, out_, *this, *this) {
  d_.sampler.setFaultSink(this);
}

namespace {

// The run setting auto_resume as the checkpoint holds it. The run settings
// in RAM are at their defaults after a restart, and they go back only once
// the resume checks have passed.
bool storedAutoResume(const Checkpoint& cp) {
  const char* name = Settings::def(Key::AutoResume).name;
  for (size_t i = 0; i < cp.settingCount && i < kSavedSettingsMax; ++i) {
    const SavedSetting& s = cp.settings[i];
    if (strncmp(s.name, name, kSettingNameBytes) == 0) {
      return s.set && s.value == 1;
    }
  }
  return false;
}

}  // namespace

void Machine::begin(ResetReason reason, const char* assertPlace,
                    const char* detail) {
  settings_.load(d_.store);  // all settings are in memory from here on
  // The source of the dial angle is chosen here, once, before a task reads
  // it. A later change of the setting waits for the next restart, as a
  // sensor choice does in ArduPilot ("Reboot required") and in Klipper
  // (the configuration file is read at start).
  d_.angle.useSteps(settings_.get(Key::AngleSrc) == 1);
  // Run storage reads its newest checkpoint now, while no task runs and
  // the driver is disabled (docs/firmware/run-storage.md, "What the state
  // machine must call", item 1). The angle sensor is chosen, so the run
  // files can keep the angle in its counts.
  d_.storage.begin(d_.angle.countsPerRev());
  // The ring may hold samples from before this start, and the sequence
  // numbers go on from them (hal.h, SampleLog).
  uint32_t nextSeq = d_.log.nextSeq();
  if (window_ != nullptr) {
    // The seconds before the restart, which may be a power cut, are kept
    // as a fault's are: frozen until the next save puts them in a run's
    // file (design, "The fault window as built").
    (void)window_->freeze();
  }
  if (window_ != nullptr && window_->nextSeq() > nextSeq) {
    // Samples that were only kept in the fault window are newer than the
    // ring's: the count goes on above them, so no number repeats.
    nextSeq = window_->nextSeq();
  }
  d_.sampler.continueFrom(nextSeq);
  lastSeq_ = nextSeq > 0 ? nextSeq - 1 : 0;
  resetReason_ = reason;
  (void)snprintf(assertPlace_, sizeof(assertPlace_), "%s",
                 assertPlace == nullptr ? "" : assertPlace);
  d_.stepper.disable();  // F10: safe state at power-up
  // A run in progress in the checkpoint: what the ring still holds of it
  // goes into its file (resumeService), and the robot waits in Stopped.
  const bool pending = d_.storage.runPending();
  tailDue_ = pending;
  if (reason == ResetReason::PowerOn || reason == ResetReason::Software) {
    state_ = State::Stopped;
    // Stopped, then Resetting and Idle, without a command. With a run in
    // progress: "Stopped, with Resume and End run offered. Automatic resume
    // is a setting, default off" (design, "Initial state").
    autoReset_ = !pending;
    autoResumeDue_ = pending && storedAutoResume(d_.storage.checkpoint());
  } else {
    // Watchdog reset, panic, brownout or an unexplained restart is a fault.
    fault_ = Fault::ResetReason;
    faultBits_ = faultBit(Fault::ResetReason);
    faultWhy_ = detail != nullptr ? detail : resetReasonName(reason);
    faultState_ = State::Stopped;
    d_.stepper.faultReaction();
    state_ = State::Aborted;
  }
  stateT0_ = d_.clock.nowUs();
  d_.sampler.setStoring(samplesInUse());
  // From here on the lines that record what the robot did go into the
  // sample ring as well as to the host. The boot record is the first.
  out_.setStore(&sentLines_);
  bootRecord();
  reportStorage();
  out_.state(state_, mode_, lastSeq_, holdWhy());
}

// The key of the count of starts in the settings store. It is not a
// setting: no command reads or writes it.
constexpr char kBootCountKey[] = "boot_n";

// "A boot record as the first event after every restart, with a boot count
// kept in settings memory" (design, "What is saved besides samples"). The
// count is what 49 CFR 563 calls the ignition cycle: "the number (count) of
// power cycles applied to the recording device". Memfault records the
// "reboot reasons". The count is written before a task exists, so the flash
// write cannot fall into a motion.
void Machine::bootRecord() {
  int32_t stored = 0;
  if (!d_.store.get(kBootCountKey, stored) || stored < 0 ||
      stored == INT32_MAX) {
    stored = 0;  // never counted, or a value no count can have
  }
  bootCount_ = static_cast<uint32_t>(stored) + 1;
  // A count that cannot be saved repeats at the next start; the record
  // still says this start happened.
  (void)d_.store.put(kBootCountKey, static_cast<int32_t>(bootCount_));
  out_.boot(lastSeq_, bootCount_, resetReasonName(resetReason_), assertPlace_,
            cfg_.fwVersion, d_.log.name(), d_.log.unsavedCount());
  // What the ring's opening found goes into the stored run as a line of
  // its own, as a database logs a recovery: SQLite's notices "are logged
  // whenever a database has to be recovered because the previous writer
  // crashed without completing its transaction"
  // (https://www.sqlite.org/errlog.html). The boot line has no room for
  // it: with every field at its longest the two together pass kMaxLine.
  out_.ring(lastSeq_, d_.log.name(), d_.log.capacity(), d_.log.recovery(),
            framProblem_);
}

void Machine::storeLine(const char* line, size_t len, uint8_t source) {
  SAFECRACKER_ASSERT(line != nullptr);
  if (d_.log.appendLine(source, d_.clock.nowUs(), line, len) != Status::Ok) {
    // The ring is full of unsaved records, the line is longer than a ring
    // line, or the write failed. The line reached the host all the same.
    // PX4 counts these as "dropouts" (LoggerStatus.msg); the health record
    // will carry the count.
    ++linesNotStored_;
  }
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
  if (!dialPositionKnown() || !settings_.isSet(Key::Graduations) ||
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

int32_t Machine::torqueLimitCounts() const {
  return unmToCounts(settings_.get(Key::TorqueLimitUnm));
}

int32_t Machine::countsToUnm(int64_t counts) const {
  SAFECRACKER_ASSERT(counts >= 0);
  const int64_t perMnm = settings_.get(Key::LcCountsPerMnm);
  if (perMnm <= 0) {
    return 0;  // the calibration factor is not set
  }
  const int64_t unm = counts * 1000 / perMnm;
  return unm > INT32_MAX ? INT32_MAX : static_cast<int32_t>(unm);
}

// -------------------------------------------------------- state machine

void Machine::enter(State s) {
  healthRunState(s);
  state_ = s;
  step_ = 0;  // the first step of every state
  stateT0_ = d_.clock.nowUs();
  out_.state(s, mode_, lastSeq_, holdWhy());
}

// The cause of the hold, for the state line of Holding and Held. PackML
// keeps it as the stop reason: "the first event captured during an abort,
// held, suspended or stop event" (OPC 30050, 6.3.4). An abort has its fault
// record, and only the host stops the robot, so only a hold needs it.
const char* Machine::holdWhy() const {
  const bool holding = state_ == State::Holding || state_ == State::Held;
  return holding ? holdWhy_ : nullptr;
}

void Machine::complete() {
  State next = state_;
  if (onStateComplete(state_, mode_, next)) {
    enter(next);
  }
}

void Machine::abortWith(uint32_t bits) {
  SAFECRACKER_ASSERT(bits != 0);
  const char* given = nextWhy_;
  nextWhy_ = nullptr;
  faultBits_ |= bits;
  // A stall or a hard stop may have let the dial holder slip, which the
  // angle sensor on the motor cannot see.
  // A later fault of the same abort counts too.
  if ((bits & faultBit(Fault::FollowingError)) != 0) {
    loseDialPosition(faultCode(Fault::FollowingError));
  } else if ((bits & faultBit(Fault::TorqueLimit)) != 0) {
    loseDialPosition(faultCode(Fault::TorqueLimit));
  }
  if (!inCleared(state_)) {
    if (zeroLostDue_) {
      zeroLostDue_ = false;  // the fault record has gone out already
      out_.dialZero(lastSeq_, false, 0, lostBy());
    }
    return;  // already Aborting or Aborted: the first fault stays on record
  }
  d_.stepper.faultReaction();
  d_.sampler.freezeWindow();
  fault_ = Fault::None;
  for (uint8_t i = 1; i < static_cast<uint8_t>(Fault::Count); ++i) {
    if ((bits & (1u << i)) != 0) {
      fault_ = static_cast<Fault>(i);
      break;
    }
  }
  faultState_ = state_;
  // The cause is taken now, while the part's last read still holds it.
  faultWhy_ = given != nullptr ? given : whyFor(fault_);
  stallAborted();      // a skipped-step test in course ends with its result
  cycleAborted();      // and a Manual cycle
  autoReset_ = false;  // after a fault, Reset is the operator's command
  // A resume or an End run in course ends here; the run stays in progress.
  resume_ = ResumeStep::None;
  resumedStart_ = false;
  endRunWanted_ = false;
  autoResumeDue_ = false;
  enter(State::Aborting);
}

// The dial position is forgotten after an event that can load the dial
// holder past its grip: a stall (following error) or a hard stop (the
// torque limit, or the following error, whichever trips first). The angle
// sensor reads the motor's rear shaft, so a slip at either joint of the
// holder does not show in it. Until Set zero, everything that dials a
// number is refused with `dial_position_lost`; jog and Set zero are not.
// The analogs forget their position after a sudden halt, as Grbl's hard
// limit alarm: "Machine position is likely lost due to sudden halt.
// Re-homing is highly recommended" (alarm_codes_en_US.csv, alarm 1).
// Design: docs/firmware-architecture.md, "Dial position after a stall or
// a hard stop".
void Machine::loseDialPosition(const char* why) {
  SAFECRACKER_ASSERT(why != nullptr);
  position_ = DialPosition::Lost;
  zeroLostBy_ = why;
  zeroLostDue_ = true;
}

const char* Machine::lostBy() const {
  SAFECRACKER_ASSERT((position_ == DialPosition::Lost) ==
                     (zeroLostBy_ != nullptr));
  return zeroLostBy_;
}

// Why a command that needs the dial position is refused without it.
const char* Machine::positionRefusal() const {
  return position_ == DialPosition::Lost ? "dial_position_lost"
                                         : "dial_position_not_set";
}

// A fault detected in the Procedure task: fault reaction here, then Abort.
void Machine::fail(Fault f) {
  SAFECRACKER_ASSERT(f != Fault::None && f < Fault::Count);
  d_.stepper.faultReaction();
  abortWith(faultBit(f));
}

void Machine::fail(Fault f, const char* why) {
  nextWhy_ = why;
  fail(f);
}

// The cause of a fault that came without one: from the task that raised it,
// or from the part that it names. One cause, so that the host can name it
// and not a list of possible ones.
const char* Machine::whyFor(Fault f) const {
  switch (f) {
    case Fault::Encoder:
    case Fault::LoadCellData:
    case Fault::SampleLog:
      return d_.sampler.why(f);
    case Fault::StopButton:
      return d_.stepper.stopCause();
    case Fault::FollowingError:
      // In the skipped-step test a stall is what the test looks for.
      return owner_ == ExecuteOwner::StallTest ? "stall_test" : nullptr;
    default:
      return nullptr;
  }
}

// The parts a failed self-test names, as the fault record's `why`: each
// part that failed with its own cause after a colon, so a robot with three
// parts missing names all three, and each the reason it failed, such as
// "driver:supply_off,encoder:no_magnet". A part that cannot tell is named
// alone.
const char* Machine::selfTestWhy(bool drv, bool enc, bool lc, bool moved) {
  selfTestWhy_[0] = '\0';
  const struct {
    bool failed;
    const char* name;
    const char* cause;
  } parts[] = {{!drv, "driver", drv ? nullptr : driverPartWhy()},
               {!enc, "encoder", enc ? nullptr : d_.angle.problem()},
               {!lc, "load_cell", lc ? nullptr : loadCellPartWhy()},
               {moved, "moved", nullptr}};
  for (const auto& p : parts) {
    if (p.failed) {
      const size_t used = strlen(selfTestWhy_);
      (void)snprintf(selfTestWhy_ + used, sizeof(selfTestWhy_) - used,
                     "%s%s%s%s", used == 0 ? "" : ",", p.name,
                     p.cause == nullptr ? "" : ":",
                     p.cause == nullptr ? "" : p.cause);
    }
  }
  return selfTestWhy_[0] == '\0' ? nullptr : selfTestWhy_;
}

// Why the driver failed the self-test: no motor supply behind the Stop
// button first, because the driver's logic is supplied from it.
const char* Machine::driverPartWhy() {
  return d_.stepper.stopButtonPressed() ? d_.stepper.stopCause()
                                        : driverCommWhy();
}

// The driver_comm cause the driver names, "no_answer" when it names none.
const char* Machine::driverCommWhy() const {
  const char* why = d_.stepper.commProblem();
  return why != nullptr ? why : "no_answer";
}

// Why the load cell failed the self-test: a bad sample since the last
// self-test (Invalid), named by the kind of the newest one, or no sample.
const char* Machine::loadCellPartWhy() const {
  if (lcTest_ != Status::Invalid) {
    return "no_samples";
  }
  const char* bad = d_.sampler.lcBadWhy();
  return bad != nullptr ? bad : "bad_samples";
}

namespace {
// The first error flag of the driver's status, as the fault record's `why`.
// The shorts are named per phase (DRV_STATUS s2ga, s2gb, s2vsa, s2vsb,
// TMC2209 datasheet p. 34), so the text can name the motor coil.
const char* driverWhy(const DriverStatus& ds) {
  if (ds.overtemp) return "overtemp";
  if (ds.shortToGroundA) return "short_to_ground_a";
  if (ds.shortToGroundB) return "short_to_ground_b";
  if (ds.lowSideShortA) return "low_side_short_a";
  if (ds.lowSideShortB) return "low_side_short_b";
  if (ds.chargePumpUv) return "charge_pump_undervoltage";
  if (ds.driverError) return "driver_error";
  if (ds.reset) return "driver_reset";
  return nullptr;
}
}  // namespace

// A speed of the lock profile above a machine limit refuses Start, as
// too_fast refuses a manual move (dial speeds document, "Settings").
bool Machine::speedsAllowed(StartRefusal& r) const {
  SAFECRACKER_ASSERT(settings_.isSet(Key::FeedMnps));
  r.why = "over_limit";
  if (feedMHz(settings_.get(Key::FeedMnps)) > maxSpeedMHz()) {
    r.key = Key::FeedMnps;
  } else if (settings_.isSet(Key::RapidMrps) &&
             settings_.get(Key::RapidMrps) > settings_.get(Key::MaxSpeedMrps)) {
    r.key = Key::RapidMrps;
  } else if (settings_.isSet(Key::AccelMrps2) &&
             settings_.get(Key::AccelMrps2) >
                 settings_.get(Key::MaxAccelMrps2)) {
    r.key = Key::AccelMrps2;
  } else {
    r.why = nullptr;
  }
  return r.why == nullptr;
}

// What run storage has against a Start, or nullptr.
const char* Machine::storageRefusal() const {
  if (d_.storage.busy() || copyBusy()) {
    // Starting enables the driver, and a flash access suspends the sensor
    // tasks (design, "No flash access while the motor turns"): the job ends
    // first, and so does a run's file that is being read for the laptop.
    return kBusy;
  }
  if (save_ != SaveStep::None) {
    return kBusy;  // the save after a stop or a fault has not ended
  }
  // A run is stored on the robot, so Start needs the place to store it:
  // ArduPilot refuses to arm with "Logging failed" or "No SD card" unless
  // that check is switched off (AP_Arming.cpp, logging_checks), and PX4
  // with "Missing FMU SD Card" (sdcardCheck.cpp). The setting run_store at
  // 0 is this robot's switch.
  // A run that goes on has its file already.
  if (!storesThisStart() || resume_ == ResumeStep::Start) {
    return nullptr;
  }
  if (!d_.storage.ready()) {
    return kNoStorage;
  }
  // Full: no copied run is left to delete.
  return d_.storage.roomForRun() ? nullptr : kWhyFlashFull;
}

bool Machine::startAllowed(StartRefusal& r) const {
  r = StartRefusal{};
  r.why = updateRefusal();
  if (r.why != nullptr) {
    return false;
  }
  r.why = storageRefusal();
  if (r.why != nullptr) {
    return false;
  }
  r.why = "not_set";
  if (!settings_.require(kEnableKeys,
                         sizeof(kEnableKeys) / sizeof(kEnableKeys[0]), r.key)) {
    return false;
  }
  if (!d_.angle.fromSteps() &&
      !settings_.require(kSensorKeys,
                         sizeof(kSensorKeys) / sizeof(kSensorKeys[0]), r.key)) {
    return false;
  }
  if (mode_ == UnitMode::Production &&
      !settings_.require(kRunKeys, sizeof(kRunKeys) / sizeof(kRunKeys[0]),
                         r.key)) {
    return false;
  }
  if (!speedsAllowed(r)) {
    return false;
  }
  // The limit at rest above the limit at the maximum speed would make the
  // ramp fall with speed.
  if (!d_.angle.fromSteps() && settings_.isSet(Key::FerrMinMdeg) &&
      settings_.get(Key::FerrMinMdeg) > settings_.get(Key::FerrLimitMdeg)) {
    r.why = "over_limit";
    r.key = Key::FerrMinMdeg;
    return false;
  }
  if (mode_ == UnitMode::Production) {
    if (!dialPositionKnown()) {
      r.why = positionRefusal();
      return false;
    }
    // A stop rise below one load cell count could never be reached.
    if (unmToCounts(settings_.get(Key::ReadStopUnm)) < 1) {
      r.why = "stop_too_small";
      return false;
    }
    // The procedure's own conditions: trial combinations and watch speed.
    r.why = proc_.startRefusal();
    if (r.why != nullptr) {
      return false;
    }
  }
  return true;
}

// The reason of a refused Start as it is sent. When the refusal names a
// setting, the reason is `why:name`, written into `text`.
const char* Machine::startRefusalText(const StartRefusal& r, char* text,
                                      size_t size) {
  SAFECRACKER_ASSERT(r.why != nullptr);
  if (r.key == Key::Count) {
    return r.why;
  }
  const int n = snprintf(text, size, "%s:%s", r.why, Settings::def(r.key).name);
  return (n > 0 && static_cast<size_t>(n) < size) ? text : r.why;
}

// Why a command that the state machine accepts is still refused, or nullptr.
// Start needs its checks (startAllowed). A run held after a dial slip would
// go on dialing in the wrong place, so Unhold waits for Set zero, as Start
// and run_resume do. Set zero is a Manual-mode command, so the way on is
// Stop, Set zero, then resume.
const char* Machine::commandRefusal(Command c, char* text, size_t size) const {
  if (c == Command::Unhold && mode_ == UnitMode::Production &&
      position_ == DialPosition::Lost) {
    return positionRefusal();
  }
  if (c == Command::Start) {
    StartRefusal r;
    if (!startAllowed(r)) {
      return startRefusalText(r, text, size);
    }
  }
  return nullptr;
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
  char text[kStartRefusalMax];
  const char* refused = commandRefusal(c, text, sizeof(text));
  if (refused != nullptr) {
    if (fromHost) {
      out_.ack(id, false, refused);
    }
    return;
  }
  if (fromHost) {
    out_.ack(id, true, nullptr);
  }
  if (c == Command::Hold && fromHost) {
    holdWhy_ = kHoldCommand;
  }
  // The firmware names the cause of its own hold before it issues one.
  SAFECRACKER_ASSERT(c != Command::Hold || holdWhy_ != nullptr);
  if (c == Command::Abort) {
    d_.stepper.faultReaction();
    fault_ = Fault::None;
    faultWhy_ = nullptr;
    faultState_ = state_;
  }
  if (c == Command::Stop || c == Command::Abort) {
    // A resume or an End run in course is given up: the run stays in
    // progress, and Stopped offers both again.
    resume_ = ResumeStep::None;
    resumedStart_ = false;
    endRunWanted_ = false;
  } else if (c == Command::Reset) {
    // "End run: Reset, in Stopped or Complete: Resetting, then Idle"
    // (design, "Commands"). The host's Reset in Production mode ends a run
    // that is in progress. In Manual mode it leaves the run alone, so that
    // the dial can be jogged and its position set before a resume; and the
    // Reset that the robot issues for a resume is not End run.
    endRunWanted_ = fromHost && mode_ == UnitMode::Production &&
                    resume_ == ResumeStep::None;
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
    return move_.dir * stepSign() > 0 ? d_.stepper.runForward()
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
        static_cast<int64_t>(reversalMdeg()) * 2 * cfg_.stepsPerRev / 360000 +
        1;
    expected += slowSteps * 1000000000LL / feed;
  }
  expected +=
      2LL * move_.speedMHz * 1000 / accel;  // 2 x (speed / acceleration)
  return now + expected +
         static_cast<int64_t>(settings_.get(Key::MoveMarginMs)) * 1000;
}

Status Machine::beginMove(MoveKind kind, uint32_t id, int32_t deltaMdeg,
                          uint32_t speedMHz, uint32_t moveAccel) {
  SAFECRACKER_ASSERT(kind != MoveKind::None);
  // No move starts while a save is wanted or in course: flash is written
  // only at standstill.
  if (move_.kind != MoveKind::None || save_ != SaveStep::None) {
    return Status::Refused;
  }
  if (!checkDriver()) {  // driver flags are read before every move
    return Status::IoError;
  }
  if (speedMHz == 0) {
    return Status::Invalid;
  }
  const int64_t now = d_.clock.nowUs();
  const int64_t num =
      static_cast<int64_t>(deltaMdeg) * cfg_.stepsPerRev * stepSign();
  const int32_t steps =
      static_cast<int32_t>((num + (num >= 0 ? 180000 : -180000)) / 360000);
  const int32_t dir = deltaMdeg > 0 ? 1 : (deltaMdeg < 0 ? -1 : 0);
  const uint32_t feed = feedMHz(settings_.get(Key::FeedMnps));
  const uint32_t accel = moveAccel > 0 ? moveAccel : accelSps2();

  move_ = Move{};
  move_.kind = kind;
  move_.id = id;
  move_.s0 = d_.sampler.nextSeq();
  move_.startMdeg = d_.sampler.angleMdeg();
  move_.endSteps = d_.stepper.pulsePosition() + steps;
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
                              move_.startMdeg) >= reversalMdeg()) {
    move_.slowStart = false;
    const Status s = d_.stepper.setSpeedInMilliHz(move_.speedMHz);
    if (s != Status::Ok && s != Status::Latched) {
      fail(Fault::StepGenerator, "speed_refused");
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
      reading_.cancel();
      d_.stepper.stopMove();
    }
  }
  return !d_.stepper.isRunning();
}

// The outcome of the reading that has just ended (reading.h).
const char* Machine::readingResult(FitResult& r, bool& ok) const {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Read);
  return reading_.result(r, ok);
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

// ------------------------------------------------- source of the angle

// +1 or -1: the direction of the angle for a forward step. The stand-in
// counts forward steps up.
int32_t Machine::stepSign() const {
  return d_.angle.fromSteps() ? 1 : settings_.get(Key::StepSign);
}

// Angle travel after a reversal before samples count again. The angle
// sensor sees the dial move. The step count moves at once, while the dial
// waits until the windup and the play are taken up, so that travel is added.
int32_t Machine::reversalMdeg() const {
  return d_.angle.fromSteps() ? kReversalMdeg + settings_.get(Key::RevPlayMdeg)
                              : kReversalMdeg;
}

// The pulse counter is read at the moment of the sample and has no filter.
int32_t Machine::angleLatencyUs() const {
  return d_.angle.fromSteps() ? 0 : settings_.get(Key::EncLatencyUs);
}

// ------------------------------------------------------ state activities

bool Machine::selfTestNow(bool& drv, bool& enc, bool& lc) {
  DriverStatus ds{};
  drv = d_.stepper.readStatus(ds) == Status::Ok;  // driver communication
  enc = d_.angle.selfTest() == Status::Ok;        // magnet status
  lcTest_ = d_.loadCell.selfTest();
  lc = lcTest_ == Status::Ok;
  return drv && enc && lc;
}

// The fault to raise when the driver does not answer. The driver's logic is
// supplied from the motor supply, which the Stop button opens, so a pressed
// button is named before a communication fault.
Fault Machine::silentDriverFault() {
  if (d_.stepper.stopButtonPressed()) {
    return Fault::StopButton;  // whyFor() takes the button's own cause
  }
  nextWhy_ = driverCommWhy();
  return Fault::DriverComm;
}

// The fault for a configuration that failed with `s`. Invalid means the
// driver refused a setting before it wrote any register, which is neither a
// pressed button nor a broken wire.
Fault Machine::configureFault(Status s) {
  SAFECRACKER_ASSERT(s != Status::Ok);
  if (s == Status::Invalid) {
    return Fault::DriverSettings;
  }
  // The driver names a write that IFCNT did not confirm "write_failed".
  return silentDriverFault();
}

bool Machine::checkDriver() {
  DriverStatus ds{};
  if (d_.stepper.readStatus(ds) != Status::Ok) {
    fail(silentDriverFault());
    return false;
  }
  if (ds.anyError()) {
    fail(Fault::Driver, driverWhy(ds));
    return false;
  }
  if (ds.overtempWarning && !otpwReported_) {
    out_.event("otpw", lastSeq_);  // warning only
  }
  otpwReported_ = ds.overtempWarning;
  return true;
}

// Writes the whole driver configuration and enables the driver. Returns
// Fault::None, or the fault that kept the driver disabled.
Fault Machine::enableDriver() {
  // Start was accepted, so every setting read here has a value.
  SAFECRACKER_ASSERT(state_ == State::Starting);
  SamplerLimits lim{};
  lim.refTare = settings_.get(Key::LcRefTare);
  lim.torqueLimitCounts = unmToCounts(settings_.get(Key::TorqueLimitUnm));
  lim.ferrLimitMdeg = settings_.get(Key::FerrLimitMdeg);
  lim.ferrMinMdeg =
      settings_.isSet(Key::FerrMinMdeg) ? settings_.get(Key::FerrMinMdeg) : 0;
  lim.maxSpeedMHz = static_cast<int64_t>(maxSpeedMHz());
  lim.stepSign = stepSign();
  lim.stepsPerRev = cfg_.stepsPerRev;
  lim.reversalMdeg = reversalMdeg();
  lim.lcBadMax = settings_.get(Key::LcBadMax);
  lim.lcAgeUs = static_cast<int64_t>(settings_.get(Key::LcAgeMs)) * 1000;
  lim.encAgeUs = static_cast<int64_t>(settings_.get(Key::EncAgeMs)) * 1000;
  lim.lcLatencyUs = settings_.get(Key::LcLatencyUs);
  lim.encLatencyUs = angleLatencyUs();
  d_.sampler.configure(lim);

  DriverConfig dc{};
  dc.runCurrentMa = settings_.get(Key::RunCurrentMa);
  dc.holdCurrentMa = settings_.get(Key::HoldCurrentMa);
  dc.chopper = settings_.get(Key::Chopper);
  dc.toff = settings_.get(Key::ScToff);
  dc.tbl = settings_.get(Key::ScTbl);
  dc.hstrt = settings_.get(Key::ScHstrt);
  dc.hend = settings_.get(Key::ScHend);
  if (d_.angle.configure(settings_.get(Key::EncFilter)) != Status::Ok) {
    nextWhy_ = d_.angle.problem();
    return Fault::Encoder;
  }
  // The registers are written before every enable, as Klipper does
  // (tmc.py, _do_enable): the driver may have lost its supply since.
  const Status configured = d_.stepper.configure(dc);
  diag_ = DiagCheck::Off;  // configure() writes the stall output off
  if (configured != Status::Ok) {
    return configureFault(configured);
  }
  // The configuration was just confirmed over UART, so the driver answers.
  // A refused enable is the step pulse generator that did not start
  // (docs/firmware/motor-driver.md, "What the tasks must do", item 1). A
  // latch means another task raised a fault in between.
  const Status enabled = d_.stepper.enable();
  if (enabled != Status::Ok) {
    if (enabled == Status::Latched) {
      return silentDriverFault();
    }
    nextWhy_ = "not_started";
    return Fault::StepGenerator;
  }
  d_.sampler.syncFollowing();
  lastDriverPollUs_ = d_.clock.nowUs();
  lastDir_ = 0;
  return Fault::None;
}

void Machine::tickResetting(int64_t now) {
  SAFECRACKER_ASSERT(step_ >= kResetDisable && step_ <= kResetStorage);
  if (step_ == kResetDisable) {
    d_.stepper.disable();  // no hazardous motion in this state
    stCount_ = 0;
    step_ = kResetSelfTest;
    return;
  }
  if (step_ == kResetStorage) {
    resetStorage(now);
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
    step_ = kResetStorage;
    resetStorage(now);
  } else {
    fail(Fault::SelfTest, selfTestWhy(drv, enc, lc, false));
  }
}

// Resetting, with the self-test passed: the storage job this Reset needs.
// A resume asks for its checks, which open the run's file again ("Before it
// resumes, the firmware repeats the self-test and compares the dial angle
// with the checkpoint", design, "Checkpoints and resume"). End run asks for
// the run to be ended. Any other Reset has none and goes on to Idle.
void Machine::resetStorage(int64_t now) {
  SAFECRACKER_ASSERT(state_ == State::Resetting && step_ == kResetStorage);
  if (resetAsked_ || d_.storage.busy() || save_ != SaveStep::None) {
    return;  // storageService() goes on, or an earlier job ends first
  }
  if (resume_ == ResumeStep::Reset) {
    ResumeNow n{};
    n.selfTestOk = true;
    n.angleMdeg = d_.sampler.angleMdeg();
    n.encCounts = d_.sampler.encCounts();
    const uint32_t cpr = d_.angle.countsPerRev();
    n.encCpr = cpr <= UINT16_MAX ? static_cast<uint16_t>(cpr) : 0;
    n.tolMdeg = settings_.get(Key::ResumeTolMdeg);
    n.zeroSet = dialPositionKnown();
    n.zeroMdeg = zeroMdeg_;
    d_.storage.setResume(n, proc_);
    saveT0_ = now;
    if (!d_.storage.request(Storage::Job::Resume)) {
      resumeRefused(kNoStorage);
      return;
    }
    resume_ = ResumeStep::Plan;
    resetAsked_ = true;
    return;
  }
  const bool end = endRunWanted_ && d_.storage.runPending();
  endRunWanted_ = false;
  saveT0_ = now;
  if (end && d_.storage.request(Storage::Job::EndRun)) {
    resetAsked_ = true;
    return;
  }
  complete();
}

// Starting, the run's file made: enables the driver and begins the tare.
void Machine::startEnable() {
  const Fault f = enableDriver();
  if (f != Fault::None) {
    fail(f);
    return;
  }
  tareSum_ = 0;
  tareN_ = 0;
  tareNoise_.reset();
  // A new run has logged no running torque yet.
  runTorqueUnm_ = 0;
  torqueRapidMrps_ = 0;
  marginWarned_ = false;
  step_ = kStartTare;
}

// Starting, first step. A new run begins and asks for its file; a run that
// is resumed has its procedure restored and its file open (resumePlanned).
void Machine::startFile() {
  SAFECRACKER_ASSERT(state_ == State::Starting && step_ == kStartFile);
  if (resumedStart_) {
    resumedStart_ = false;
    storing_ = d_.storage.openRunId() != 0;
    stageSpent_ = false;
    unsaved_ = false;  // the first save takes what the ring holds
    saveFailed_ = false;
    blockCheck_ = false;
    step_ = kStartEnable;
    return;
  }
  // The run begins here, so that the first checkpoint holds its block.
  proc_.start();
  if (storesThisStart()) {
    askRunFile();  // "Opens the run log with the driver still disabled"
    return;
  }
  step_ = kStartEnable;
}

void Machine::tickStarting() {
  static_assert(kTareSamples > 0, "the tare is a mean over these samples");
  SAFECRACKER_ASSERT(step_ >= kStartFile && step_ <= kStartTare);
  if (step_ == kStartFile) {
    startFile();
    if (step_ != kStartEnable) {
      return;
    }
  }
  if (step_ == kStartWait) {
    return;  // runOpened() goes on, or raises the fault run_store
  }
  if (step_ == kStartEnable) {
    startEnable();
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
  // Noise check over the same samples, taken with the driver enabled. The
  // figure is reported whether it passes or not. Start is refused only
  // when it is over the limit by more than the figure's own uncertainty
  // (design document, "Load cell health checks").
  const int32_t limUnm = settings_.get(Key::LcNoiseLim);
  const double noiseUnm =
      tareNoise_.rmsCounts() * 1000.0 /
      static_cast<double>(settings_.get(Key::LcCountsPerMnm));
  const double ceiling = static_cast<double>(INT32_MAX);
  out_.lcNoise(
      lastSeq_,
      static_cast<int32_t>(lround(noiseUnm < ceiling ? noiseUnm : ceiling)),
      limUnm);
  if (noiseUnm > static_cast<double>(limUnm) * noiseGuardFactor(kTareSamples)) {
    fail(Fault::LcNoise);
    return;
  }
  complete();
}

void Machine::tickManual(int64_t now) {
  if (owner_ == ExecuteOwner::Cycle) {
    return;  // cycleService carries out the cycle's moves
  }
  if (move_.kind != MoveKind::None && moveFinished(now) &&
      state_ == State::Execute) {
    endMove(move_.why);
  }
}

// The procedure's move "Reading": turns by `travelMnum`, negative toward
// lower dial numbers, at the measurement feed rate (procedure.h, ProcStep).
Status Machine::procStartReading(int32_t travelMnum) {
  const int32_t span = mnumToMdeg(travelMnum < 0 ? -travelMnum : travelMnum) *
                       settings_.get(Key::DialSign) * (travelMnum < 0 ? -1 : 1);
  const Status s =
      beginMove(MoveKind::Read, 0, span, feedMHz(settings_.get(Key::FeedMnps)));
  reading_.begin(unmToCounts(settings_.get(Key::ReadStopUnm)),
                 settings_.get(Key::ReadConfirmMdeg));
  return s;
}

// A watched travel of the procedure, the watched part of a Final turn or the
// turns of the wheel count: turns by the step's travel at its speed, and
// never faster than the rapid speed, which is the fastest the motor's torque
// allows (rapidMHz). Every sample of the move goes to the procedure, which
// says when the move must stop (onSample).
Status Machine::procStartWatch(const ProcStep& st) {
  SAFECRACKER_ASSERT(st.kind == ProcStep::Kind::Watch);
  const int32_t t = st.travelMnum;
  const int32_t travel = mnumToMdeg(t < 0 ? -t : t) *
                         settings_.get(Key::DialSign) * (t < 0 ? -1 : 1);
  const uint32_t speed = feedMHz(st.speedMnps);
  const uint32_t rapid = rapidMHz();
  return beginMove(MoveKind::Watch, 0, travel, speed < rapid ? speed : rapid);
}

// Gives the procedure the reading that has just ended, then does what it
// asks for in the same tick.
void Machine::procFinishReading() {
  ReadingOutcome o{};
  FitResult r{};
  o.contact = reading_.triggered();
  o.fit = reading_.result(r, o.ok, &o.shape);
  o.breakpointMdeg = r.breakpointMdeg;
  // The load cell noise the run's tare measured, for the line check.
  const double noise = ceil(tareNoise_.rmsCounts());
  o.noiseCounts = noise < 2147483647.0 ? static_cast<int32_t>(noise) : 0;
  o.firstSeq = move_.s0;
  endMove(move_.why);
  o.seq = lastSeq_;
  proc_.readingDone(o);
  procEnd(proc_.step());
}

// A step that is not a move: hold and ask on the dashboard, or complete.
void Machine::procEnd(const ProcStep& st) {
  if (owner_ == ExecuteOwner::Cycle) {
    return;  // a Manual cycle ends where a run would hold (cycleStep)
  }
  if (st.kind == ProcStep::Kind::Hold) {
    SAFECRACKER_ASSERT(st.why != nullptr);
    // By text: each file has its own copy of the constant.
    if (strcmp(st.why, kHoldDialSlip) == 0) {
      // The contact points show that the dial has moved against the motor
      // (Procedure::slipped): the dial position is lost, as after a stall.
      loseDialPosition(kHoldDialSlip);
      zeroLostDue_ = false;
      out_.dialZero(lastSeq_, false, 0, lostBy());
    }
    holdWhy_ = st.why;
    command(Command::Hold, 0, false);
  } else if (st.kind == ProcStep::Kind::Complete) {
    complete();
  }
}

// Carries out the procedure's steps (procedure.h): starts the move a step
// asks for, and tells the procedure when it has ended.
void Machine::tickProcedure(int64_t now) {
  Status s = Status::Ok;
  if (move_.kind == MoveKind::None) {
    if (!savedForNextMove()) {
      return;  // a save point: the next move waits for the save
    }
    const ProcStep st = proc_.step();
    if (st.kind == ProcStep::Kind::GoToNumber) {
      s = beginMove(MoveKind::Goto, 0, deltaToNumber(st.mnum, st.dir, st.turns),
                    rapidMHz());
    } else if (st.kind == ProcStep::Kind::Reading) {
      s = procStartReading(st.travelMnum);
    } else if (st.kind == ProcStep::Kind::Watch) {
      s = procStartWatch(st);
    } else {
      procEnd(st);
    }
  } else if (moveFinished(now) && state_ == State::Execute) {
    if (move_.kind == MoveKind::Read) {
      procFinishReading();
    } else if (move_.kind == MoveKind::Watch) {
      endMove(move_.why);
      proc_.watchDone(lastSeq_);
    } else {
      endMove("target");
      proc_.moveDone();
    }
    blockCheck_ = true;  // the procedure may have finished a position
  }
  // The driver check before the move has passed (a failed check has left
  // Execute), so what refused the move is the step pulse generator.
  if (s != Status::Ok && state_ == State::Execute) {
    fail(Fault::StepGenerator, "move_refused");
  }
}

// The fault condition must be gone before the latch is reset.
void Machine::tickClearing() {
  // tickSupervision has read the Stop button on this pass: it is released.
  SAFECRACKER_ASSERT(state_ == State::Clearing && !d_.stepper.enabled());
  if (d_.angle.selfTest() != Status::Ok) {
    fail(Fault::Encoder, d_.angle.problem());
    return;
  }
  d_.stepper.resetLatch();
  DriverStatus ds{};
  const Status rewritten = rewriteDriver();
  if (rewritten != Status::Ok) {
    fail(configureFault(rewritten));
    return;
  }
  if (d_.stepper.readStatus(ds) != Status::Ok) {
    fail(silentDriverFault());
    return;
  }
  // A reset flag that is still set does not keep the fault. It is set when
  // there were no settings to write, and Starting writes the whole
  // configuration before it enables the driver.
  ds.reset = false;
  if (ds.anyError()) {
    fail(Fault::Driver, driverWhy(ds));
    return;
  }
  fault_ = Fault::None;
  faultBits_ = 0;
  faultWhy_ = nullptr;
  complete();
}

// Writes the whole driver configuration again: a driver that lost its supply
// or reset itself is back at its reset values. Without the robot settings
// there is nothing to write yet.
Status Machine::rewriteDriver() {
  Key missing = Key::Count;
  if (!settings_.require(
          kDriverKeys, sizeof(kDriverKeys) / sizeof(kDriverKeys[0]), missing)) {
    return Status::Ok;
  }
  DriverConfig dc{};
  dc.runCurrentMa = settings_.get(Key::RunCurrentMa);
  dc.holdCurrentMa = settings_.get(Key::HoldCurrentMa);
  dc.chopper = settings_.get(Key::Chopper);
  dc.toff = settings_.get(Key::ScToff);
  dc.tbl = settings_.get(Key::ScTbl);
  dc.hstrt = settings_.get(Key::ScHstrt);
  dc.hend = settings_.get(Key::ScHend);
  diag_ = DiagCheck::Off;  // configure() writes the stall output off
  return d_.stepper.configure(dc);
}

// Checks that run on every tick, whatever the state.
void Machine::tickSupervision(int64_t now) {
  const uint32_t bits = pendingFaults_.exchange(0);
  if (bits != 0) {
    abortWith(bits);
  }
  // The Stop button is read in every state, as grblHAL reads its E-stop
  // input (control_interrupt_handler in system.c). Aborting and Aborted hold
  // a fault already, and Clear passes through here before it does anything.
  if (inCleared(state_) && d_.stepper.stopButtonPressed()) {
    fail(Fault::StopButton);
  } else if (d_.stepper.enabled() && now - lastDriverPollUs_ >= kDriverPollUs) {
    lastDriverPollUs_ = now;
    (void)checkDriver();  // a fault found here has already raised Abort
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
//
// Both end with a save: Holding "saves a checkpoint", Stopping does
// "checkpoint and copy FRAM to flash" once the driver is disabled (design,
// "States"). The state completes when the save has ended, whatever its
// result: a stop is never kept waiting by flash that cannot be written.
void Machine::tickControlledStop(bool disable) {
  SAFECRACKER_ASSERT(state_ == State::Holding || state_ == State::Stopping);
  SAFECRACKER_ASSERT(step_ >= kStopMove && step_ <= kStopSave);
  if (step_ == kStopMove) {
    d_.stepper.stopMove();
    step_ = kStopStand;
  } else if (step_ == kStopStand) {
    // A run's file that is being opened, or an earlier save, ends first.
    if (d_.stepper.isRunning() || openAsked_ || save_ != SaveStep::None) {
      return;
    }
    endMove(disable ? "stopped" : "held");
    if (disable) {
      d_.stepper.disable();
    } else {
      holdMdeg_ = d_.sampler.angleMdeg();
    }
    // The hold after a failed save does not try the same save again:
    // Unhold does.
    if (storing_ && (disable || !saveFailed_)) {
      wantSave(disable ? SaveKind::Last : SaveKind::Progress);
    }
    step_ = kStopSave;
  } else if (save_ == SaveStep::None) {
    complete();
  }
}

void Machine::tickUnholding() {
  SAFECRACKER_ASSERT(state_ == State::Unholding);
  if (copyJob_) {
    return;  // a part of a run's file is being read from flash: it ends first
  }
  bool drv = false, enc = false, lc = false;
  const bool moved = iabs(static_cast<int64_t>(d_.sampler.angleMdeg()) -
                          holdMdeg_) > settings_.get(Key::ResumeTolMdeg);
  if (!selfTestNow(drv, enc, lc) || moved) {
    out_.selfTest(drv, enc, lc, 0, lastSeq_);
    fail(Fault::SelfTest, selfTestWhy(drv, enc, lc, moved));
  } else {
    proc_.resume();       // the interrupted reading starts again
    saveFailed_ = false;  // Unhold tries a failed save again
    blockCheck_ = true;
    complete();
  }
}

// While no run is stored, nothing copies the ring to flash. The ring stops
// when it is full of records that are not saved (hal.h), so the records are
// released here without being saved once half the ring is unsaved. The
// ring then still holds its newest records, at least half its length, as
// fault data, and a run that starts finds in it what led up to Start: the
// commands and events, and the samples of a reset or a Manual session
// (samplesInUse).
//
// While a run is stored nothing is released: the saves move the records to
// the run's file. After a run's last save has failed the ring also keeps
// its records, for the next run's file or until a format.
void Machine::releaseLog() {
  if (storing_ || unsaved_ || openAsked_ || tailDue_ || tailAsked_) {
    return;
  }
  const uint32_t capacity = d_.log.capacity();
  if (capacity == 0 || d_.log.unsavedCount() < capacity / 2) {
    return;
  }
  const uint32_t head = d_.log.headNumber();
  SAFECRACKER_ASSERT(head > 1);  // unsaved records exist
  const Status marked = d_.log.markSavedThrough(head - 1);
  if (marked != Status::Ok && d_.stepper.enabled()) {
    // the mark's write failed its check
    fail(Fault::SampleLog, Sampler::logWhy(marked));
  }
}

// "Disables the driver, then writes the result and copies FRAM to flash"
// (design, "States"). The run's file is finished with it.
void Machine::tickCompleting() {
  SAFECRACKER_ASSERT(step_ == kCompleteDisable || step_ == kCompleteSave);
  if (step_ == kCompleteDisable) {
    d_.stepper.disable();
    if (storing_) {
      wantSave(SaveKind::End);
    }
    step_ = kCompleteSave;
  } else if (save_ == SaveStep::None) {
    complete();
  }
}

// Uncontrolled stop (stop category 0): the fault reaction has run.
void Machine::tickAborting(int64_t now) {
  endMove("fault");
  out_.fault(fault_, faultBits_, faultState_, lastSeq_, now,
             d_.sampler.angleMdeg(), d_.sampler.lastRaw(), faultWhy_);
  if (zeroLostDue_) {
    zeroLostDue_ = false;
    out_.dialZero(lastSeq_, false, 0, lostBy());
  }
  // The run's records up to the fault, and the fault record itself, go to
  // flash once the motor stands: the ring alone keeps them only until newer
  // samples take their place. Aborted does not wait for it.
  if (storing_) {
    wantSave(SaveKind::Last);
  }
  complete();
}

// Samples are stored where something uses them: the tare in Starting, the
// moves and readings in Execute, the self-test in Resetting, and a dial
// that is still turning. They are not stored in the states that wait for a
// command (PackML's wait states: "Transitioning from a wait state requires
// a command", Beckhoff SPT library, "PackML Modes and States"), where the
// dial stands and nothing reads them. Flight controllers draw the same
// line: "logging is automatically started when arming, and stopped when
// disarming" (PX4, docs.px4.io/main/en/dev_log/logging). Every sample is
// still sent to the host, so the dial angle on the dashboard stays live.
// A hold that waits hours for a person, or for the laptop after a failed
// save, therefore adds no samples to the ring or to the run's file.
bool Machine::samplesInUse() const {
  switch (state_) {
    case State::Stopped:
    case State::Idle:
    case State::Held:
    case State::Complete:
    case State::Aborted:
      return d_.stepper.isRunning();
    default:
      return true;
  }
}

void Machine::tick() {
  const int64_t now = d_.clock.nowUs();
  tickSupervision(now);
  releaseLog();
  storageService();
  resumeService();
  d_.sampler.setStoring(samplesInUse());
  healthService(now);  // before the save, so that the record is in it
  saveService(now);
  diagService();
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
      tickCompleting();
      break;
    case State::Stopping:
      tickControlledStop(true);
      break;
    case State::Aborting:
      tickAborting(now);
      break;
    case State::Clearing:
      tickClearing();
      break;
    default:
      break;  // Stopped, Idle, Held, Complete, Aborted: waiting for a command
  }
  stallService(now);
  cycleService(now);
  resendService();
}

void Machine::onSample(const Sample& s) {
  lastSeq_ = s.seq;
  recent_[s.seq % kResendSamples] = s;
  if (recentCount_ < kResendSamples) {
    ++recentCount_;
  }
  out_.sample(s);
  healthSample(s);
  if ((s.flags & kFlagBad) != 0) {
    return;
  }
  if (state_ == State::Resetting && step_ == kResetSelfTest) {
    if (stCount_ == 0 || s.raw < stMin_) stMin_ = s.raw;
    if (stCount_ == 0 || s.raw > stMax_) stMax_ = s.raw;
    ++stCount_;
  }
  if (state_ == State::Starting && step_ == kStartTare &&
      tareN_ < kTareSamples) {
    tareSum_ += s.raw;
    tareNoise_.add(s.raw);
    ++tareN_;
  }
  // A sample taken before the move began can still arrive here, because it
  // waits up to 1 ms for its dial angle. It is not part of the reading.
  if (move_.kind == MoveKind::Read && reading_.collecting() &&
      s.seq >= move_.s0 && (s.flags & (kFlagUnpaired | kFlagNotForFit)) == 0 &&
      reading_.sample(s)) {
    // The load has risen by the stop setting: the reading ends here.
    move_.stopping = true;
    move_.why = "torque_stop";
    d_.stepper.stopMove();
  }
  // The watched part of a Final turn ends when the procedure says the dial
  // has met the hard stop of the retracted bolt. As in a reading, samples of
  // the reversal zone are left out: the turn's baseline comes after it.
  if (move_.kind == MoveKind::Watch && !move_.stopping && s.seq >= move_.s0 &&
      (s.flags & (kFlagUnpaired | kFlagNotForFit)) == 0 &&
      proc_.watchSample(s)) {
    move_.stopping = true;
    move_.why = "torque_stop";
    d_.stepper.stopMove();
  }
  if (move_.kind == MoveKind::Goto && s.seq >= move_.s0 &&
      !settings_.isSet(Key::RapidMrps)) {
    runningTorqueSample(s);
  }
  if (move_.kind == MoveKind::Test && s.seq >= move_.s0) {
    stallSample(s);
  }
}

// One sample of a move at the rapid speed, when the lock profile leaves that
// speed at "Max". The rapid speed is then the fastest speed at which the
// motor still has kTorqueSafetyFactor times the highest running torque
// logged in the run (dial speeds document, "Torque-limited speed").
//  - Highest, not mean: Atlas Copco's prevailing torque monitor takes "the
//    mean or peak torque value" over its window (ToolsTalk 2, "PrT -
//    Prevailing Torque"), and the peak is the safe one of the two here.
//  - Every sample of the move counts, its speeding up and slowing down too:
//    "The required torque is calculated by multiplying the sum of load
//    torque and acceleration torque by the safety factor" (Oriental Motor,
//    motor sizing calculations). The load cell reads that sum.
//  - A reading is left out: it presses on the contact point on purpose.
void Machine::runningTorqueSample(const Sample& s) {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Goto);
  const int32_t unm = countsToUnm(iabs(static_cast<int64_t>(s.raw) - runTare_));
  if (unm <= runTorqueUnm_) {
    return;
  }
  runTorqueUnm_ = unm;
  const SpeedForTorque f =
      fastestSpeedForTorque(runModel(), settings_.get(Key::RunCurrentMa),
                            static_cast<int64_t>(kTorqueSafetyFactor) * unm);
  if (!f.reached && !marginWarned_) {
    // The run current cannot give the safety factor at any speed. The robot
    // goes on at the fastest speed that still gets the whole run current;
    // a stall would show as a following error.
    marginWarned_ = true;
    out_.eventValue("torque_margin", s.seq, "need_ma", f.neededMa);
  }
  const int32_t max = settings_.get(Key::MaxSpeedMrps);
  int32_t mrps =
      (f.mrps + kRapidStepMrps / 2) / kRapidStepMrps * kRapidStepMrps;
  mrps = mrps < kRapidStepMrps ? kRapidStepMrps : mrps;
  mrps = mrps > max ? max : mrps;
  if (mrps == torqueRapidMrps_) {
    return;
  }
  torqueRapidMrps_ = mrps;
  out_.eventValue("rapid_limit", s.seq, "mrps", mrps);
  slowRapidMove();
}

// The running torque rose during a move at the rapid speed, and the speed it
// allows is now below the speed of the move: the move slows down to it. A
// move never speeds up on the way; the next move takes the new speed.
void Machine::slowRapidMove() {
  SAFECRACKER_ASSERT(move_.kind == MoveKind::Goto);
  const uint32_t mHz = rapidMHz();
  if (mHz >= move_.speedMHz) {
    return;
  }
  move_.speedMHz = mHz;
  if (!move_.slowStart) {  // still in the reversal zone: applied at its end
    const Status st = d_.stepper.setSpeedInMilliHz(mHz);
    if (st != Status::Ok && st != Status::Latched) {
      fail(Fault::StepGenerator, "speed_refused");
      return;
    }
  }
  // The rest of the move takes longer, so its motion timeout moves with it.
  move_.deadlineUs = moveDeadline(
      d_.clock.nowUs(), move_.endSteps - d_.stepper.pulsePosition(),
      feedMHz(settings_.get(Key::FeedMnps)), accelSps2());
  out_.eventValue("rapid_slowed", lastSeq_, "mrps", torqueRapidMrps_);
}

// ------------------------------------------------------------- host link

void Machine::sendHello() {
  SAFECRACKER_ASSERT(cfg_.fwVersion != nullptr);
  HelloInfo h{};
  h.fw = cfg_.fwVersion;
  h.simulated = cfg_.simulated;
  h.angleName = d_.angle.name();
  h.angleCountsPerRev = d_.angle.countsPerRev();
  h.angleLatencyUs = angleLatencyUs();
  h.followingErrorCheck = !d_.angle.fromSteps();
  h.loadName = d_.loadCell.name();
  h.loadLatencyUs = settings_.get(Key::LcLatencyUs);
  h.logName = d_.log.name();
  h.logSurvivesPowerLoss = d_.log.survivesPowerLoss();
  h.resetReason = resetReasonName(resetReason_);
  h.bootCount = bootCount_;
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
  SAFECRACKER_ASSERT(n.host != nullptr && strlen(n.host) <= kHostNameMax);
  // The host name is compared with a copy: the caller's text changes in
  // place when the robot is renamed.
  const bool changed = n.online != net_.online || n.port != net_.port ||
                       strcmp(n.ip, net_.ip) != 0 ||
                       strcmp(n.host, netHost_) != 0;
  net_ = n;
  (void)snprintf(netHost_, sizeof(netHost_), "%s", n.host);
  net_.host = netHost_;
  if (changed) {
    out_.network(net_.online, net_.ip, net_.host, net_.port, lastSeq_);
  }
}

// Sends again the samples from `from` on that are still in RAM.
// A resend goes out in portions, as ArduPilot streams a requested parameter
// list (GCS_Param.cpp, queued_param_send) and ESPHome its list of entities,
// which "stops early on a refused send and resumes next loop pass"
// (api_connection.cpp, process_iterator_batch_). The first portion follows
// the request at once, the rest one a tick.
void Machine::resendStart(uint32_t from) {
  resending_ = false;
  if (recentCount_ == 0) {
    return;
  }
  SAFECRACKER_ASSERT(recentCount_ <= kResendSamples);
  const uint32_t oldest =
      lastSeq_ >= recentCount_ - 1
          ? lastSeq_ - static_cast<uint32_t>(recentCount_ - 1)
          : 0;
  resendNext_ = from > oldest ? from : oldest;
  // Samples taken after the request reach the host as live samples.
  resendLast_ = lastSeq_;
  resending_ = resendNext_ <= resendLast_;
  resendService();
}

void Machine::resendService() {
  if (!resending_) {
    return;
  }
  SAFECRACKER_ASSERT(resendLast_ <= lastSeq_);
  const int64_t startUs = d_.clock.nowUs();
  for (size_t i = 0; i < kResendSamples && resendNext_ <= resendLast_; ++i) {
    // A portion ends where the link has room only for the reserve, or
    // after kResendPassUs, and the next tick carries on.
    if (d_.links.room() <
        kAnswerReserveBytes + kMaxLine + kQueuedLineOverhead) {
      return;
    }
    // A sample that a newer one has replaced meanwhile is left out.
    const Sample& s = recent_[resendNext_ % kResendSamples];
    if (s.seq == resendNext_) {
      out_.sample(s);
    }
    ++resendNext_;
    if (d_.clock.nowUs() - startUs > kResendPassUs) {
      return;
    }
  }
  resending_ = resendNext_ <= resendLast_;
}

// A host has connected or connected again: it is told who the robot is and
// how it stands.
void Machine::answerHello() {
  resending_ = false;      // a resend belongs to the session that asked
  list_ = ListStep::None;  // and so does a list of runs
  read_ = ReadStep::None;  // and a run's file that is being sent
  // The lines below repeat the robot's status for a host that has just
  // connected. Nothing happened on the robot, so they are not stored;
  // the `hello` line itself is (storeReceived).
  out_.setStoring(false);
  sendHello();
  out_.state(state_, mode_, lastSeq_, holdWhy());
  out_.dialZero(lastSeq_, dialPositionKnown(), zeroMdeg_, lostBy());
  if (faultBits_ != 0) {
    out_.fault(fault_, faultBits_, faultState_, lastSeq_, lastHostUs_,
               d_.sampler.angleMdeg(), d_.sampler.lastRaw(), faultWhy_);
  }
  if (framProblem_ != nullptr) {
    out_.framProblem(lastSeq_, framProblem_);
  }
  reportSettings();
  if (net_.port != 0) {
    out_.network(net_.online, net_.ip, net_.host, net_.port, lastSeq_);
  }
  reportUpdateStatus();
  // What a storage job is working on is the Storage task's until the
  // job has ended (storage.h): the report then follows the job.
  storageReportDue_ = d_.storage.busy();
  if (!storageReportDue_) {
    reportStorage();
  }
  out_.setStoring(true);
}

// What the robot was told, with the link it came from: ArduPilot logs CMD,
// F Prime its COMMAND events "tracing the execution of commands" (design,
// "What is saved besides samples"). The `ack` that follows says whether it
// was accepted; a command that could not be understood is stored with its
// `bad_command` refusal. Heartbeats (`ping`) are not commands and are left
// out. No command carries the Wi-Fi passphrase: Improv has its own packets
// on the USB port.
void Machine::storeReceived(bool parsed, const Message& m, const char* line,
                            size_t len, size_t link) {
  const bool told = parsed
                        ? (m.type == MsgType::Cmd || m.type == MsgType::Hello)
                        : (m.type == MsgType::Cmd && m.hasId);
  if (told) {
    storeLine(line, len, static_cast<uint8_t>(link + 1));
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
  storeReceived(parsed == ParseResult::Ok, m, line, len, link);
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
      answerHello();
      break;
    case MsgType::Ping:
      out_.pong(m.n);
      break;
    case MsgType::Resend:
      resendStart(m.from);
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
  out_.state(state_, mode_, lastSeq_, holdWhy());
}

// True when the value would leave two SpreadCycle settings that the driver
// refuses as a pair. `why` then names the other setting and the value it
// has: "conflict:sc_tbl=1". The check comes when the value is set, as the
// range check does (settings.cpp), and it is made on the settings as they
// would be after this one change, as a NETCONF server checks its
// constraints "at the end of the <edit-config>" (RFC 7950, 8.3.3). A
// setting left at -1 takes the chip's own value, read from the chip. If the
// chip has never answered, a rule with such a setting waits for Start,
// where the driver checks every setting again (fault driver_settings).
bool Machine::chopperConflict(Key k, int32_t value, char* why, size_t size) {
  SAFECRACKER_ASSERT(why != nullptr && size >= 32);
  static constexpr Key kKeys[4] = {Key::ScToff, Key::ScTbl, Key::ScHstrt,
                                   Key::ScHend};
  int32_t v[4];
  bool mine = false;
  for (size_t i = 0; i < 4; ++i) {
    v[i] = kKeys[i] == k ? value : settings_.get(kKeys[i]);
    mine = mine || kKeys[i] == k;
  }
  const SettingDef& def = Settings::def(k);
  if (!mine || value < def.min || value > def.max) {
    return false;  // not a SpreadCycle setting, or refused as out of range
  }
  ChopperDefaults d{-1, -1, -1, -1};
  if (d_.stepper.chopperDefaults(d) != Status::Ok) {
    d = {-1, -1, -1, -1};  // not known: those rules wait for Start
  }
  const ChopperDefaults eff{
      v[0] == -1 ? d.toff : v[0], v[1] == -1 ? d.tbl : v[1],
      v[2] == -1 ? d.hstrt : v[2], v[3] == -1 ? d.hend : v[3]};
  const Key other = Settings::chopperConflict(k, eff);
  if (other == Key::Count) {
    return false;
  }
  const int32_t otherValue = other == Key::ScToff    ? eff.toff
                             : other == Key::ScTbl   ? eff.tbl
                             : other == Key::ScHstrt ? eff.hstrt
                                                     : eff.hend;
  const int n =
      snprintf(why, size, "conflict:%s=%ld", Settings::def(other).name,
               static_cast<long>(otherValue));
  SAFECRACKER_ASSERT(n > 0 && n < static_cast<int>(size));
  return true;
}

// Why a setting cannot change now, or nullptr.
const char* Machine::settingRefusal(bool robot) const {
  // Settings change in Idle. Robot settings also change in Aborted, as
  // Grbl takes its settings in Idle and in Alarm (system.c): a setting that
  // keeps the fault from clearing could not be corrected otherwise.
  if (state_ != State::Idle && !(robot && state_ == State::Aborted)) {
    return "wrong_state";
  }
  // While an update image is written the flash mutex is held from
  // updateBegin() to updateEnd(), and a robot setting is saved under the
  // same mutex. The setting waits for the update to end.
  if (robot && updatePhase_ == UpdatePhase::Writing) {
    return "updating";
  }
  // A storage job holds the flash mutex for each of its writes, and a robot
  // setting is saved under the same mutex in this pass, which must not
  // wait that long.
  if (robot && (d_.storage.busy() || save_ != SaveStep::None)) {
    return kBusy;
  }
  return nullptr;
}

void Machine::cmdSetting(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Set || m.op == Op::Unset);
  Key k = Key::Count;
  if (!Settings::find(m.key, k)) {
    out_.ack(m.id, false, "unknown_key");
    return;
  }
  const bool robot = Settings::def(k).layer == Layer::Robot;
  const char* refusal = settingRefusal(robot);
  if (refusal != nullptr) {
    out_.ack(m.id, false, refusal);
    return;
  }
  // The largest run current is the lower of the driver's full scale, fixed
  // by the board, and the motor's rated current: "As a guideline operate a
  // stepper at 50% to 100% of nominal current" (Trinamic AN001, Table 1).
  // The table of settings cannot hold either. A larger value is refused and
  // not lowered without a word, as Klipper does (tmc2130.py,
  // _calc_current_bits): the rapid speed is worked out from this setting,
  // so it must be the current the motor gets.
  const bool overCurrent =
      k == Key::RunCurrentMa && m.value > runCurrentLimitMa(cfg_);
  char conflict[40];
  if (chopperConflict(k, m.op == Op::Unset ? -1 : m.value, conflict,
                      sizeof(conflict))) {
    out_.ack(m.id, false, conflict);
    return;
  }
  if (m.op == Op::Unset) {
    settings_.unset(k);
  } else if (overCurrent || settings_.set(k, m.value) != Status::Ok) {
    out_.ack(m.id, false, "out_of_range");
    return;
  }
  if (robot) {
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
  if (k == Key::AngleSrc && (settings_.get(k) == 1) != d_.angle.fromSteps()) {
    // The robot goes on with the source it started with.
    out_.eventText("restart_needed", lastSeq_, "key", Settings::def(k).name);
  }
}

void Machine::onImageUnconfirmed() {
  SAFECRACKER_ASSERT(updatePhase_ == UpdatePhase::None);
  updatePhase_ = UpdatePhase::Unconfirmed;
}

void Machine::onImageConfirmed() {
  SAFECRACKER_ASSERT(updatePhase_ == UpdatePhase::Unconfirmed);
  updatePhase_ = UpdatePhase::None;
}

// Why Start, a restart and an update are refused, or nullptr.
const char* Machine::updateRefusal() const {
  switch (updatePhase_) {
    case UpdatePhase::None:
      return nullptr;
    case UpdatePhase::Unconfirmed:
      return "update_pending";
    case UpdatePhase::Writing:
    case UpdatePhase::Written:
      return "updating";
    case UpdatePhase::Restarting:
      return kRestarting;
  }
  SAFECRACKER_ASSERT(false);
  return kRestarting;
}

bool Machine::updateAllowed() const {
  return (state_ == State::Idle || state_ == State::Stopped ||
          state_ == State::Aborted) &&
         !d_.stepper.enabled() && updatePhase_ == UpdatePhase::None &&
         !d_.storage.busy() &&  // a flash job ends before the image is written
         save_ == SaveStep::None && !unsaved_;
}

// A restart is taken where an update is, because an update ends in one:
// the driver is disabled and no run is under way. ArduPilot has the same
// rule for its reboot command, "refuse reboot or shutdown when armed"
// (GCS_Common.cpp, handle_preflight_reboot). Grbl's soft reset is accepted
// "at any time", but it is also Grbl's way to halt a move; this robot has
// Stop and Abort for that. A new image that awaits its confirmation would
// be rolled back by a restart, so the hold of an update refuses it too.
void Machine::cmdRestart(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Restart);
  const char* refusal = updateRefusal();
  if (refusal != nullptr) {
    out_.ack(m.id, false, refusal);
    return;
  }
  if (d_.storage.busy() || save_ != SaveStep::None) {
    out_.ack(m.id, false, kBusy);  // a flash job is not cut short
    return;
  }
  if (unsaved_) {
    // The ring holds records of a run whose last save failed. A ring kept
    // in PSRAM loses them at a restart.
    out_.ack(m.id, false, kUpdateWhyLogUnsaved);
    return;
  }
  if (!updateAllowed()) {
    out_.ack(m.id, false, "wrong_state");
    return;
  }
  // The acknowledgement goes out before the restart, as ArduPilot's does
  // ("send ack before we reboot"). From here on Start and an update are
  // refused: the Target layer restarts the chip within a few passes.
  out_.ack(m.id, true, nullptr);
  updatePhase_ = UpdatePhase::Restarting;
}

bool Machine::updateBegin() {
  if (!updateAllowed()) {
    return false;
  }
  d_.flashMutex.lock();  // flash is written only under the flash mutex
  updatePhase_ = UpdatePhase::Writing;
  updatePct_ = -1;
  out_.update(lastSeq_, "start", -1, nullptr);
  return true;
}

// One event for each 10% of the image.
void Machine::updateProgress(uint32_t done, uint32_t total) {
  if (updatePhase_ != UpdatePhase::Writing || total == 0 || done > total) {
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
  if (updatePhase_ != UpdatePhase::Writing) {
    // The attempt ended before updateBegin(): nothing is locked and
    // nothing was written. The host still hears of it.
    if (!ok) {
      out_.update(lastSeq_, "failed", -1, why != nullptr ? why : "unknown");
    }
    return;
  }
  d_.flashMutex.unlock();
  if (ok) {
    // Start stays refused: the restart into the new firmware follows.
    updatePhase_ = UpdatePhase::Written;
    out_.update(lastSeq_, "written", -1, nullptr);
  } else {
    updatePhase_ = UpdatePhase::None;
    out_.update(lastSeq_, "failed", -1, why != nullptr ? why : "unknown");
  }
}

void Machine::onUpdateResult(UpdateResult r) {
  updateResult_ = r;
  reportUpdateStatus();
}

void Machine::reportUpdateStatus() {
  out_.updateStatus(lastSeq_, updateResultName(updateResult_), updateKeyId_);
}

// Speeds are in thousandths of a step per second, as the HAL takes them.
uint32_t Machine::maxSpeedMHz() const {
  const int64_t mHz =
      static_cast<int64_t>(settings_.get(Key::MaxSpeedMrps)) * cfg_.stepsPerRev;
  return mHz > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(mHz);
}

// The rapid speed of the lock profile. Not set is "Max": the machine's
// maximum, as a CNC controller's rapid rate is its maximum rate and not a
// value in the program (Grbl: "This max rate setting also sets the G0 seek
// rates"). The motor's torque sets it below that maximum: 2.4 rev/s until
// the run has logged a running torque, then the speed that torque allows
// (runningTorqueSample).
uint32_t Machine::rapidMHz() const {
  const int32_t max = settings_.get(Key::MaxSpeedMrps);
  int32_t mrps = kRapidBeforeTorqueLogMrps;
  if (settings_.isSet(Key::RapidMrps)) {
    mrps = settings_.get(Key::RapidMrps);
  } else if (torqueRapidMrps_ > 0) {
    mrps = torqueRapidMrps_;
  }
  mrps = mrps > max ? max : mrps;
  SAFECRACKER_ASSERT(mrps >= 1);  // both settings have a minimum of 1
  const int64_t mHz = static_cast<int64_t>(mrps) * cfg_.stepsPerRev;
  return mHz > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(mHz);
}

// Acceleration in steps/s2. Not set, a move at the rapid speed slows down
// over its last quarter turn: a = v x v / (2 x 0.25 rev) (US 4,905,490:
// "linearly slower rotation within one-quarter turn of the requested
// position"). Never above the machine limit.
uint32_t Machine::accelSps2() const {
  const int64_t spr = cfg_.stepsPerRev;
  SAFECRACKER_ASSERT(spr > 0);  // a divisor below
  const int64_t max = settings_.get(Key::MaxAccelMrps2) * spr / 1000;
  int64_t a = 0;
  if (settings_.isSet(Key::AccelMrps2)) {
    a = settings_.get(Key::AccelMrps2) * spr / 1000;
  } else {
    const int64_t v = rapidMHz() / 1000;  // steps/s
    a = v * v * 2 / spr;
  }
  a = a > max ? max : a;
  return a < 1 ? 1 : static_cast<uint32_t>(a);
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
  position_ = DialPosition::Set;
  zeroLostBy_ = nullptr;
  return nullptr;
}

const char* Machine::cmdJog(const Message& m, int64_t now, Status& s) {
  SAFECRACKER_ASSERT(m.op == Op::Jog);
  SAFECRACKER_ASSERT(m.dir == 1 || m.dir == -1);
  const uint32_t speed =
      m.mnps > 0 ? feedMHz(m.mnps) : feedMHz(settings_.get(Key::FeedMnps));
  if (speed > maxSpeedMHz()) {
    return "too_fast";
  }
  s = beginMove(MoveKind::Jog, m.id, m.dir * settings_.get(Key::DialSign),
                speed);
  move_.holdUntilUs = now + kHoldToRunUs;
  return nullptr;
}

const char* Machine::cmdGotoOrRead(const Message& m, Status& s) {
  SAFECRACKER_ASSERT(m.op == Op::Goto || m.op == Op::Read);
  if (!dialPositionKnown()) {
    return positionRefusal();
  }
  if (m.toMnum >= static_cast<int64_t>(grad()) * 1000) {
    return "out_of_range";
  }
  if (m.op == Op::Goto) {
    s = beginMove(MoveKind::Goto, m.id, deltaToNumber(m.toMnum, m.dir, m.turns),
                  rapidMHz());
    return nullptr;
  }
  if (m.stopUnm == 0 && !settings_.isSet(Key::ReadStopUnm)) {
    return "not_set:rd_stop_unm";
  }
  const uint32_t speed =
      m.mnps > 0 ? feedMHz(m.mnps) : feedMHz(settings_.get(Key::FeedMnps));
  if (speed > maxSpeedMHz()) {
    return "too_fast";
  }
  const int32_t stopCounts =
      unmToCounts(m.stopUnm > 0 ? m.stopUnm : settings_.get(Key::ReadStopUnm));
  if (stopCounts < 1) {
    return "stop_too_small";  // below one load cell count: never reached
  }
  s = beginMove(MoveKind::Read, m.id, deltaToNumber(m.toMnum, m.dir, 0), speed);
  reading_.begin(stopCounts);
  return nullptr;
}

// Starts what a manual command asks for, with no move under way. Why it is
// refused, or nullptr; `s` is the step generator's answer to a move.
const char* Machine::manualAction(const Message& m, int64_t now, Status& s) {
  switch (m.op) {
    case Op::Dial:
      return cmdDial(m);
    case Op::Jog:
      return cmdJog(m, now, s);
    case Op::Goto:
    case Op::Read:
      return cmdGotoOrRead(m, s);
    case Op::Try:
    case Op::Position:
    case Op::WheelCount:
      return cmdCycle(m);
    default:
      return "unknown_op";
  }
}

bool Machine::manualBusy() const {
  return move_.kind != MoveKind::None || save_ != SaveStep::None ||
         owner_ != ExecuteOwner::Commands;
}

// Jog, dial position, go to number, reading and the Manual cycles are the
// activity of Execute in Manual mode.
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
  if (m.op == Op::JogStop) {
    // The button was let go: the jog ends now, not when the hold-to-run
    // timeout runs out. Grbl's Jog Cancel "is ignored, if not in a JOG
    // state" (commands.md, 0x85), so this is accepted without a jog too.
    if (move_.kind == MoveKind::Jog && !move_.stopping) {
      move_.holdUntilUs = now - 1;  // the next pass ends it as "released"
    }
    out_.ack(m.id, true, nullptr);
    return;
  }
  if (manualBusy()) {
    out_.ack(m.id, false, kBusy);
    return;
  }
  Status s = Status::Ok;
  const char* why = manualAction(m, now, s);
  if (why != nullptr) {
    out_.ack(m.id, false, why);
  } else if (state_ != State::Execute) {
    out_.ack(m.id, false, "fault");  // the driver check before the move failed
  } else if (s != Status::Ok) {
    out_.ack(m.id, false, "refused");
  } else {
    out_.ack(m.id, true, nullptr);
    if (m.op == Op::Dial) {
      out_.dialZero(lastSeq_, dialPositionKnown(), zeroMdeg_);
    }
  }
}

// The run's list of trial combinations changes where the run settings do:
// in Idle. Start checks the list against the wheel count and the dial
// (Procedure::startRefusal).
void Machine::cmdTrial(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Trial || m.op == Op::TrialsClear);
  if (state_ != State::Idle) {
    out_.ack(m.id, false, "wrong_state");
  } else if (m.op == Op::TrialsClear) {
    proc_.clearTrials();
    out_.ack(m.id, true, nullptr);
  } else if (!proc_.addTrial(m.numbers, m.numberCount)) {
    out_.ack(m.id, false, "trials_full");
  } else {
    out_.ack(m.id, true, nullptr);
  }
}

// Unhold with a wheel count: the answer to the hold with the cause
// wheel_count, which offers the lock profile's count and the measured one.
// Any other count, and any other hold, is refused and the hold stays.
void Machine::cmdUnholdWheels(const Message& m) {
  SAFECRACKER_ASSERT(m.command == Command::Unhold && m.wheels != 0);
  if (state_ != State::Held) {
    out_.ack(m.id, false, "wrong_state");
  } else if (!proc_.chooseCount(m.wheels, lastSeq_)) {
    out_.ack(m.id, false, "wheels_not_offered");
  } else {
    command(Command::Unhold, m.id, true);
  }
}

// One register of the motor driver, for the checks on a new board. Accepted
// in every state: the pages of Klipper's DUMP_TMC, Marlin's M122 and
// RepRapFirmware's M569.2 name no state that refuses them. One read takes
// about half the time of the driver status poll that already runs once a
// second while the driver is enabled (docs/firmware/motor-driver.md).
void Machine::cmdDriverReg(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::DriverReg);
  SAFECRACKER_ASSERT(m.reg >= 0 && m.reg <= 127);
  uint32_t value = 0;
  const Status s =
      d_.stepper.readDriverRegister(static_cast<uint8_t>(m.reg), value);
  if (s == Status::Ok) {
    out_.ack(m.id, true, nullptr);
    out_.driverReg(lastSeq_, static_cast<uint8_t>(m.reg), value);
  } else {
    out_.ack(m.id, false, s == Status::Invalid ? "not_readable" : "no_answer");
  }
}

// The check of the motor driver's DIAG wire on a new board
// (docs/firmware/motor-driver.md, on-target check 10). The firmware does
// not use DIAG, so nothing else shows whether the wire on pin A2 is the
// driver's DIAG output. The test makes the driver report a stall on every
// full step in StealthChop; the host then jogs slowly and asks with `diag`.
//
// Other firmwares offer the two halves as two commands. Klipper's
// SET_TMC_FIELD changes a driver field and "is intended for low-level
// diagnostics and debugging only because changing the fields during
// run-time can lead to undesired and potentially dangerous behavior";
// its QUERY_ENDSTOPS reports a pin's state and "is typically used to verify
// that an endstop is working correctly" (Klipper, G-Codes). Here the switch
// writes two fixed values and nothing else, in keeping with driver_reg,
// which only reads.
//
// Accepted in Execute in Manual mode when it is not busy (manualBusy): the
// driver has its supply and its configuration there, and the configuration
// written before every enable switches the test off again, so it never
// reaches a run. Busy covers a Manual cycle and the skipped-step test as
// well as a single move, as it does for every other Manual command, so the
// switch cannot land between two moves of a cycle or test. StallGuard works
// in StealthChop only, so with SpreadCycle chosen the wire would stay low
// whatever its wiring.
void Machine::cmdDiagTest(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::DiagTest);
  const char* why = nullptr;
  if (state_ != State::Execute || mode_ != UnitMode::Manual) {
    why = "wrong_state";
  } else if (manualBusy()) {
    why = kBusy;
  } else if (m.on && settings_.get(Key::Chopper) != 0) {
    why = "spreadcycle";
  } else if (d_.stepper.setStallOutputTest(m.on) != Status::Ok) {
    why = "no_answer";
  }
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  diag_ = m.on ? DiagCheck::On : DiagCheck::Off;
  out_.ack(m.id, true, nullptr);
  out_.diag(lastSeq_, m.on, d_.stepper.diagHigh(), false);
}

// The DIAG wire's level, in every state, as driver_reg is. `seen` keeps a
// high level that has gone again: Marlin notes of its own report of pin
// states that "Trinamic's Sensorless Homing only sends a short pulse"
// (Marlin, M119).
void Machine::cmdDiag(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Diag);
  const bool high = d_.stepper.diagHigh();
  if (diag_ == DiagCheck::On && high) {
    diag_ = DiagCheck::Seen;
  }
  out_.ack(m.id, true, nullptr);
  out_.diag(lastSeq_, diag_ != DiagCheck::Off, high, diag_ == DiagCheck::Seen);
}

// Each pass while the test is on: remember a high level.
void Machine::diagService() {
  if (diag_ == DiagCheck::On && d_.stepper.diagHigh()) {
    diag_ = DiagCheck::Seen;
  }
}

// Run storage as begin() found it, after each `hello`. The host learns here
// that runs are not stored (the file system did not mount) and which run a
// checkpoint names. The stored boot record will carry the same fields
// (docs/firmware/run-storage.md, "What the state machine must call").
void Machine::reportStorage() {
  SAFECRACKER_ASSERT(!d_.storage.busy());  // see storage.h, checkpointReport
  const CheckpointReport& rep = d_.storage.checkpointReport();
  const bool hasRun = rep.found == CheckpointFound::Valid;
  const Checkpoint& cp = d_.storage.checkpoint();
  out_.storage(lastSeq_, d_.storage.ready(),
               fileSystemStateName(d_.storage.fileSystemState()),
               checkpointFoundName(rep.found), rep.otherDamaged, hasRun,
               hasRun ? cp.runId : 0, hasRun && cp.status == RunStatus::Ended);
}

// Where a storage job is taken: the driver is disabled and no run is under
// way, and no update holds the flash mutex.
bool Machine::storageAtRest() const {
  return (state_ == State::Idle || state_ == State::Stopped ||
          state_ == State::Aborted || state_ == State::Complete) &&
         !d_.stepper.enabled() && updatePhase_ != UpdatePhase::Writing;
}

// The run files in flash, for the laptop's copy. The answer is one `run`
// line per file and a closing `runs` line, as MAVLink's LOG_REQUEST_LIST is
// answered with one LOG_ENTRY per log, each carrying the "Total number of
// logs" (common.xml, messages 117 and 118).
//
// Reading the directory is a flash access, so the list is taken only where
// the motor cannot start: the driver is disabled, and Start is refused
// until the job has ended (startAllowed). ArduPilot serves its log list and
// log data on the same condition: "if (hal.util->get_soft_armed()) { //
// might be flying return; }" (AP_Logger_MAVLinkLogTransfer.cpp,
// handle_log_send).
//
// It is also taken in Held with the motor at a stand, where a run's file is
// read and marked (copyAtStandstill): a host that connects during a
// `flash_full` hold needs the list to know which run to copy. The Sampler
// is told of the flash access, and Unhold waits for the job, as for a read.
void Machine::cmdRuns(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::Runs);
  const char* why = runCopyRefusal();
  if (why == nullptr && !d_.storage.request(Storage::Job::ListRuns)) {
    why = kBusy;
  }
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  SAFECRACKER_ASSERT(list_ == ListStep::None);  // runCopyRefusal's check
  list_ = ListStep::Asked;
  copyFlagged_ = d_.stepper.enabled();
  d_.sampler.setFlashBusy(copyFlagged_);
  copyJob_ = true;
  out_.ack(m.id, true, nullptr);
}

// The Storage task has ended Job::ListRuns.
void Machine::listDone(Status status) {
  SAFECRACKER_ASSERT(copyJob_);
  copyJob_ = false;
  if (copyFlagged_) {
    d_.sampler.setFlashBusy(false);
    copyFlagged_ = false;
  }
  if (list_ != ListStep::Asked) {
    return;  // a `hello` came since: nobody waits for the list
  }
  list_ = ListStep::Sending;
  listOk_ = status == Status::Ok;
  listNext_ = 0;
}

// Formats the flash file system, on the host's word only. It is the way
// out of a file system that does not mount, and it deletes every run and
// checkpoint in flash: the dashboard asks before it sends this. MAVLink has
// the command, MAV_CMD_STORAGE_FORMAT, "Format a storage medium. Once
// format is complete, a STORAGE_INFORMATION message is sent" (common.xml,
// command 526); here the `storage` event follows the format in the same
// way. It is taken where the list is, and Start waits for it.
void Machine::cmdStorageFormat(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::StorageFormat);
  if (!d_.storage.attached()) {
    out_.ack(m.id, false, kNoStorage);  // no memory for the run store
  } else if (!storageAtRest()) {
    out_.ack(m.id, false, "wrong_state");
  } else if (list_ == ListStep::Sending || save_ != SaveStep::None ||
             copyBusy() || !d_.storage.request(Storage::Job::Format)) {
    out_.ack(m.id, false, kBusy);
  } else {
    out_.ack(m.id, true, nullptr);
  }
}

// Picks up what the Storage task has finished, then sends what a host
// waits for: the storage report, a run's bytes, the list of runs.
void Machine::storageService() {
  Storage::Job job = Storage::Job::None;
  Status status = Status::Ok;
  if (d_.storage.takeResult(job, status)) {
    if (job == Storage::Job::OpenRun) {
      runOpened(status);
    } else if (job == Storage::Job::Save) {
      saveDone(status);
    } else if (job == Storage::Job::Stage) {
      // Anything but Ok: the stage buffer is full, or the ring could not
      // be read. Nothing more is asked for until the next save.
      stageAsked_ = false;
      stageSpent_ = status != Status::Ok;
    } else if (job == Storage::Job::Format) {
      storageReportDue_ = true;  // the answer to storage_format
      unsaved_ = false;          // the run's file went with the rest
    } else if (job == Storage::Job::Resume) {
      resumePlanned();
    } else if (job == Storage::Job::EndRun) {
      runEnded(status);
    } else if (job == Storage::Job::Tail) {
      tailSaved(status);
    } else if (job == Storage::Job::ReadRun) {
      readDone(status);
    } else if (job == Storage::Job::MarkCopied) {
      copyDone(status);
    } else {
      SAFECRACKER_ASSERT(job == Storage::Job::ListRuns);
      listDone(status);
    }
  }
  if (storageReportDue_ && !d_.storage.busy() &&
      d_.links.room() >= kAnswerReserveBytes + kMaxLine + kQueuedLineOverhead) {
    storageReportDue_ = false;
    reportStorage();
  }
  readService();
  listService();
}

// Sends the list of runs in portions, as a resend goes out
// (resendService): a portion ends where the link has room only for its
// reserve. PX4 sends its log list the same way, one entry at a time while
// "get_free_tx_buf() > MAVLINK_PACKET_SIZE" (mavlink_log_handler.cpp,
// state_listing).
void Machine::listService() {
  if (list_ != ListStep::Sending) {
    return;
  }
  const size_t count = listOk_ ? d_.storage.runCount() : 0;
  SAFECRACKER_ASSERT(listNext_ <= count && count <= kMaxRuns);
  // The list answers a question and records nothing the robot did: it is
  // not stored. The `runs` command and its `ack` are.
  out_.setStoring(false);
  for (size_t i = 0; i <= kMaxRuns; ++i) {
    if (d_.links.room() <
        kAnswerReserveBytes + kMaxLine + kQueuedLineOverhead) {
      break;  // the next tick carries on
    }
    if (listNext_ == count) {
      out_.runs(lastSeq_, listOk_, static_cast<uint32_t>(count),
                listOk_ && d_.storage.moreRuns(),
                listOk_ ? d_.storage.freeBytes() : 0);
      list_ = ListStep::None;
      break;
    }
    const RunEntry& e = d_.storage.run(listNext_);
    out_.run(lastSeq_, e.runId, e.bytes, e.copied);
    ++listNext_;
  }
  out_.setStoring(true);
}

// ------------------------------------------------------- run storage
//
// docs/firmware/run-storage.md, "What the state machine must call". The
// Storage task does the work on flash (storage.h): this side says when,
// fills the run header and the checkpoint, and acts on the result.

// The robot setting run_store: 1, a run is stored on the robot; 0, it is
// not, and Start does not need run storage.
bool Machine::storesRuns() const { return settings_.get(Key::RunStore) == 1; }

// This Start makes a run file. A Manual session while a run waits for
// Resume or End run makes none: a file of its own would put its checkpoint
// in place of the run's, and the session is how the dial is jogged and its
// position set before the run goes on (docs/firmware/run-storage.md, "If
// the dial moved"). Its lines and samples stay in the ring, and the run's
// next save takes those the ring still holds. Asked only while the Storage
// task is idle.
bool Machine::storesThisStart() const {
  return storesRuns() &&
         !(mode_ == UnitMode::Manual && d_.storage.runPending());
}

// ------------------------------------------------- resume and End run
//
// A run that was stopped, met a fault or lost power stays in progress in
// its checkpoint until it completes, End run ends it, or a new run starts.
// Stopped offers Resume and End run (design, "Commands" and "Initial
// state"):
//  - Resume is the command `run_resume`. The robot issues Reset and then
//    Start itself ("Resume, after a stop or a fault: Reset, then Start"),
//    and between the two it runs the resume checks. Marlin and
//    RepRapFirmware have a command of its own for this too, M1000 and
//    M916.
//  - End run is the host's Reset in Production mode.

// Why `run_resume` is refused, or nullptr. The checks that need the file
// follow in Resetting and are answered by the `run_resume` event.
const char* Machine::resumeRefusal() const {
  if (state_ != State::Stopped || mode_ != UnitMode::Production) {
    return "wrong_state";
  }
  const char* update = updateRefusal();
  if (update != nullptr) {
    return update;
  }
  if (d_.storage.busy() || save_ != SaveStep::None || tailDue_ || copyBusy()) {
    return kBusy;
  }
  if (!d_.storage.ready()) {
    return kNoStorage;
  }
  // A fault since the last Set zero may have let the dial holder slip.
  // The checkpoint of a run says so too, but a Manual session while the run
  // waits saves none.
  if (position_ == DialPosition::Lost) {
    return positionRefusal();
  }
  const ResumeWhy w =
      checkResumeRecord(d_.storage.checkpoint(), d_.storage.checkpointReport(),
                        dialPositionKnown());
  if (w != ResumeWhy::Ok) {
    return resumeWhyName(w);
  }
  if (!settings_.isSet(Key::ResumeTolMdeg)) {
    return "not_set:resume_tol_mdeg";
  }
  // The step-count stand-in for the angle sensor starts at 0 at every
  // start-up and cannot say where the dial stands (design, "Angle from the
  // step count"). Without a dial position set since, there is nothing to
  // compare with the checkpoint.
  if (d_.angle.fromSteps() && !dialPositionKnown()) {
    return positionRefusal();
  }
  return nullptr;
}

void Machine::cmdRunResume(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::RunResume);
  const char* why = resumeRefusal();
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  out_.ack(m.id, true, nullptr);
  autoResumeDue_ = false;
  startResume();
}

void Machine::startResume() {
  SAFECRACKER_ASSERT(state_ == State::Stopped && resume_ == ResumeStep::None);
  resume_ = ResumeStep::Reset;
  command(Command::Reset, 0, false);
  SAFECRACKER_ASSERT(state_ == State::Resetting);  // Stopped accepts Reset
}

// What a resume and a restart with a run in progress do between the
// states' own activities.
void Machine::resumeService() {
  if (tailDue_) {
    if (!storageAtRest() || d_.storage.busy() || save_ != SaveStep::None) {
      return;
    }
    // After a restart: the ring's records go into the run's file first.
    tailDue_ = false;
    saveT0_ = d_.clock.nowUs();
    tailAsked_ =
        d_.storage.runPending() && d_.storage.request(Storage::Job::Tail);
    return;
  }
  if (autoResumeDue_ && !tailAsked_ && state_ == State::Stopped) {
    // The run's auto_resume setting: "the one case where motion starts
    // without a command" (design, "Initial state", F10).
    autoResumeDue_ = false;
    const char* why = resumeRefusal();
    if (why == nullptr) {
      startResume();
    } else {
      resumeRefused(why);
    }
    return;
  }
  if (resume_ == ResumeStep::Start && state_ == State::Idle) {
    StartRefusal r;
    if (!startAllowed(r)) {
      char text[kStartRefusalMax];
      resumeRefused(startRefusalText(r, text, sizeof(text)));
      return;
    }
    // The step still says "resume" while Start is checked again: a run that
    // goes on needs no room for a new file (storageRefusal).
    command(Command::Start, 0, false);
    SAFECRACKER_ASSERT(state_ == State::Starting);  // startAllowed() said so
    resume_ = ResumeStep::None;
    resumedStart_ = true;
  }
}

// The Storage task has ended Job::Resume: the plan says whether the run
// can go on. The run's settings and the procedure are put back here, in
// the task that owns them.
void Machine::resumePlanned() {
  resetAsked_ = false;
  if (resume_ != ResumeStep::Plan || state_ != State::Resetting) {
    resume_ = ResumeStep::None;  // a Stop or a fault came meanwhile
    return;
  }
  const ResumePlan& plan = d_.storage.resumePlan();
  const Checkpoint& cp = d_.storage.checkpoint();
  ResumeWhy why = plan.why;
  if (why == ResumeWhy::Ok) {
    why = restoreRun(cp);
  }
  if (why != ResumeWhy::Ok) {
    resumeRefused(resumeWhyName(why));
    return;
  }
  position_ = DialPosition::Set;
  zeroLostBy_ = nullptr;
  zeroMdeg_ = plan.zeroMdeg;
  savedCrc_ = blockCrc(cp.procedure);
  out_.runResume(lastSeq_, true, nullptr, cp.runId, plan.rezeroed,
                 plan.movedMdeg, plan.ringChanged);
  reportSettings();  // the run's settings are back in force
  resume_ = ResumeStep::Start;
  complete();  // Idle; resumeService() issues Start on the next pass
}

// Checks 10 and 11 of the resume: the run's settings go back, then the
// procedure. A refusal leaves the settings as they were ("a later Start
// does not run with the old run's settings", run-storage.md, "Resume").
ResumeWhy Machine::restoreRun(const Checkpoint& cp) {
  SAFECRACKER_ASSERT(!d_.storage.busy());
  Checkpoint& before = d_.storage.draft();  // free while no job is asked for
  captureRunSettings(settings_, before);
  size_t bad = 0;
  if (restoreRunSettings(cp, settings_, bad) != Status::Ok) {
    return ResumeWhy::SettingsInvalid;
  }
  if (!proc_.restore(cp.procedure)) {
    const Status back = restoreRunSettings(before, settings_, bad);
    SAFECRACKER_ASSERT(back == Status::Ok);  // they were in force just now
    return ResumeWhy::ProcedureRejected;
  }
  return ResumeWhy::Ok;
}

// The run does not go on. Stopped offers Resume and End run again; from
// Resetting or Idle the way there is PackML's Stop.
void Machine::resumeRefused(const char* why) {
  SAFECRACKER_ASSERT(why != nullptr);
  resume_ = ResumeStep::None;
  resetAsked_ = false;
  const bool known =
      !d_.storage.busy() &&
      d_.storage.checkpointReport().found == CheckpointFound::Valid;
  out_.runResume(lastSeq_, false, why,
                 known ? d_.storage.checkpoint().runId : 0, false, 0, false);
  if (state_ != State::Stopped) {
    command(Command::Stop, 0, false);
  }
}

// The Storage task has ended Job::EndRun.
void Machine::runEnded(Status status) {
  resetAsked_ = false;
  const bool ok = status == Status::Ok;
  out_.save(lastSeq_, d_.storage.draft().runId, ok, saveWhy(status), true,
            sinceSaveAskedMs(), ok ? d_.storage.savedBytes() : 0);
  if (ok) {
    unsaved_ = false;  // the ring's records went into the run's file
  }
  // Idle follows whatever the result: a run that could not be ended is
  // ended by the next Start (Storage::openRun).
  if (state_ == State::Resetting && step_ == kResetStorage) {
    complete();
  }
}

// The Storage task has ended Job::Tail.
void Machine::tailSaved(Status status) {
  SAFECRACKER_ASSERT(tailAsked_);
  tailAsked_ = false;
  out_.save(lastSeq_, d_.storage.checkpoint().runId, status == Status::Ok,
            saveWhy(status), false, sinceSaveAskedMs(),
            status == Status::Ok ? d_.storage.savedBytes() : 0);
}

// ------------------------------------------------- the laptop's copy
//
// The laptop copies a run in three steps (docs/firmware/run-storage.md,
// "Full flash"): `run_read` for the file's bytes, its own check of them,
// and `run_copied` with the copy's size and CRC-32, after which the robot
// may delete the file when it needs the room.
//
// `run_read` follows MAVLink's log download: LOG_REQUEST_DATA asks for a
// log's id, "Offset into the log" and "Number of bytes", and the answer is
// a row of LOG_DATA messages with the offset and 90 bytes each (common.xml,
// messages 119 and 120). Here a line carries kRunDataBytes as base 64, and
// a closing `run_read` line ends the answer as the closing `runs` line
// ends the list.

// Where a run's file may be read and marked: where the list is taken, and
// in Held with the motor at a stand. Held is needed for the hold
// `flash_full`, which ends once the laptop has copied a run; a download
// during a run moves "at the end of each position, and in Held, Stopped,
// Idle and Complete" (design, "Consequence of the flash rule for
// downloads"). The end of a position is served by savedForNextMove(): one
// part of the file after each save between two moves.
bool Machine::copyAtStandstill() const {
  return storageAtRest() ||
         (state_ == State::Held && !d_.stepper.isRunning() &&
          move_.kind == MoveKind::None && updatePhase_ != UpdatePhase::Writing);
}

const char* Machine::runCopyRefusal() const {
  if (!d_.storage.ready()) {
    return kNoStorage;
  }
  if (!copyAtStandstill()) {
    return "wrong_state";
  }
  // One at a time. ArduPilot drops a second request the same way: "Log
  // download in progress" (AP_Logger_MAVLinkLogTransfer.cpp,
  // handle_log_request_data).
  if (d_.storage.busy() || save_ != SaveStep::None || list_ != ListStep::None ||
      copyBusy() || tailDue_ || tailAsked_) {
    return kBusy;
  }
  return nullptr;
}

// `run_read` is taken in every state: a read that cannot be served where
// the robot stands waits for the next place where it can, and the motor
// never waits for the laptop's word. ArduPilot refuses the read instead
// while the vehicle is armed ("Disarm for log download"); here the robot
// stops at the end of each position anyway, to save, and a part of the
// file is read at that stop (design, "Copying during a run as built").
const char* Machine::runReadRefusal() const {
  if (!d_.storage.ready()) {
    return kNoStorage;
  }
  if (list_ != ListStep::None || copyBusy()) {
    return kBusy;  // one at a time, as in runCopyRefusal()
  }
  return nullptr;
}

// True where the next part may be read at once: where a run's file is
// read, with no other flash job in course or due first.
bool Machine::readNow() const {
  return copyAtStandstill() && !d_.storage.busy() && !copyJob_ &&
         save_ == SaveStep::None && !tailDue_ && !tailAsked_;
}

void Machine::cmdRunRead(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::RunRead);
  const char* why = runReadRefusal();
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  out_.ack(m.id, true, nullptr);
  readRun_ = m.run;
  readFrom_ = m.at;
  readNext_ = m.at;
  const uint64_t end = static_cast<uint64_t>(m.at) + m.len;
  readEnd_ = end > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(end);
  readBytes_ = 0;
  readWhy_ = nullptr;
  if (readNext_ >= readEnd_) {
    read_ = ReadStep::Closing;  // no byte was asked for
    return;
  }
  if (readNow()) {
    askRead();
  } else {
    read_ = ReadStep::Waiting;  // until the next stop for a save, or a hold
  }
}

// Asks the Storage task for the next part of the file. With the driver
// enabled (Held) the sensor tasks miss samples while flash is read, so the
// Sampler is told, as for a save (saveService).
void Machine::askRead() {
  SAFECRACKER_ASSERT(!d_.storage.busy() && !copyJob_);
  d_.storage.setRead(readRun_, readNext_);
  if (!d_.storage.request(Storage::Job::ReadRun)) {
    closeRead(kNoStorage);
    return;
  }
  copyFlagged_ = d_.stepper.enabled();
  d_.sampler.setFlashBusy(copyFlagged_);
  copyJob_ = true;
  read_ = ReadStep::Asked;
}

namespace {
// The closing line of a read that run_read_stop ended.
constexpr char kWhyStopped[] = "stopped";

// What a read or a mark that failed is called.
const char* copyWhy(Status s) {
  switch (s) {
    case Status::Refused:
      return "run_open";  // the robot still writes the run's file
    case Status::NotReady:
      return "not_found";
    case Status::Invalid:
      return kWhyCopyMismatch;
    default:
      return "read_failed";
  }
}
}  // namespace

// The Storage task has ended Job::ReadRun.
void Machine::readDone(Status status) {
  SAFECRACKER_ASSERT(copyJob_);
  copyJob_ = false;
  if (copyFlagged_) {
    d_.sampler.setFlashBusy(false);
    copyFlagged_ = false;
  }
  if (read_ != ReadStep::Asked) {
    return;  // a `hello` came since: nobody waits for the answer
  }
  if (status != Status::Ok) {
    closeRead(copyWhy(status));
    return;
  }
  readBytes_ = d_.storage.readFileBytes();
  readGot_ = d_.storage.readGot();
  readSent_ = 0;
  SAFECRACKER_ASSERT(readGot_ <= kRunReadBytes);
  if (readWhy_ != nullptr) {
    read_ = ReadStep::Closing;  // run_read_stop came while the part was read
    return;
  }
  // Nothing read: the file ends here. The closing line says how far it went.
  read_ = readGot_ == 0 ? ReadStep::Closing : ReadStep::Sending;
}

// The read ends before its last byte: the closing line carries `why`.
void Machine::closeRead(const char* why) {
  SAFECRACKER_ASSERT(why != nullptr);
  readWhy_ = why;
  read_ = ReadStep::Closing;
}

// Ends the read in course. MAVLink has the same message, LOG_REQUEST_END:
// "Stop log transfer and resume normal logging" (common.xml, message 122).
// It is accepted in every state and whether or not a read is in course, as
// ArduPilot's and PX4's handlers are: both only set the transfer idle
// (AP_Logger_MAVLinkLogTransfer.cpp, end_log_transfer;
// mavlink_log_handler.cpp, handle_log_request_end). Neither answers. Here
// the read's closing line follows, as after every other end of a read, so
// the host knows how far the read went and can go on from there.
void Machine::cmdRunReadStop(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::RunReadStop);
  out_.ack(m.id, true, nullptr);
  if (read_ == ReadStep::Sending || read_ == ReadStep::Waiting) {
    closeRead(kWhyStopped);
  } else if (read_ == ReadStep::Asked) {
    // The Storage task is reading a part: the read closes when that job
    // has ended (readDone), and no line of the part is sent.
    readWhy_ = kWhyStopped;
  }
}

// Sends the part in hand, a line at a time while the link has room beyond
// its reserve, then asks for the next part or closes the answer.
void Machine::readService() {
  if (read_ == ReadStep::Waiting) {
    // In a run the next part is asked for by savedForNextMove(), at the
    // stop for a save; here where the robot rests or holds.
    if (readNow()) {
      askRead();
    }
    return;
  }
  if (read_ != ReadStep::Sending && read_ != ReadStep::Closing) {
    return;
  }
  // The file's bytes answer a question and record nothing the robot did:
  // they are not stored, as the list of runs is not.
  out_.setStoring(false);
  const int64_t startUs = d_.clock.nowUs();
  for (size_t i = 0; i <= kRunReadBytes / kRunDataBytes; ++i) {
    // A portion ends as a resend's does (resendService): where the link
    // has room only for its reserve, or after kResendPassUs.
    if (d_.links.room() <
            kAnswerReserveBytes + kMaxLine + kQueuedLineOverhead ||
        d_.clock.nowUs() - startUs > kResendPassUs) {
      break;  // the next tick carries on
    }
    if (read_ == ReadStep::Closing) {
      out_.runRead(lastSeq_, readRun_, readWhy_ == nullptr, readWhy_, readFrom_,
                   readNext_ - readFrom_, readBytes_);
      read_ = ReadStep::None;
      break;
    }
    if (readSent_ < readGot_ && readNext_ < readEnd_) {
      size_t n = readGot_ - readSent_;
      n = n > kRunDataBytes ? kRunDataBytes : n;
      n = n > readEnd_ - readNext_ ? readEnd_ - readNext_ : n;
      out_.runData(readRun_, readNext_, d_.storage.readData() + readSent_, n);
      readSent_ += n;
      readNext_ += static_cast<uint32_t>(n);
      continue;
    }
    // The part is sent. Its lines came from memory, so they also go out
    // while the motor turns; only the next part waits for a stop. A file
    // of the run in progress ends here at its last save: the host asks
    // again from here after the next one.
    if (readNext_ >= readEnd_ || readNext_ >= readBytes_) {
      read_ = ReadStep::Closing;
    } else if (readNow()) {
      askRead();
      break;
    } else {
      read_ = ReadStep::Waiting;
      break;
    }
  }
  out_.setStoring(true);
}

void Machine::cmdRunCopied(const Message& m) {
  SAFECRACKER_ASSERT(m.op == Op::RunCopied);
  const char* why = runCopyRefusal();
  if (why != nullptr) {
    out_.ack(m.id, false, why);
    return;
  }
  const bool atRest = storageAtRest();
  d_.storage.setCopied(m.run, m.len, m.crc, atRest);
  if (!d_.storage.request(Storage::Job::MarkCopied)) {
    out_.ack(m.id, false, kNoStorage);
    return;
  }
  out_.ack(m.id, true, nullptr);
  copyRun_ = m.run;
  copyAsked_ = true;
  copyJob_ = true;
  copyFlagged_ = d_.stepper.enabled();
  d_.sampler.setFlashBusy(copyFlagged_);
}

// The Storage task has ended Job::MarkCopied.
void Machine::copyDone(Status status) {
  SAFECRACKER_ASSERT(copyJob_ && copyAsked_);
  copyJob_ = false;
  copyAsked_ = false;
  if (copyFlagged_) {
    d_.sampler.setFlashBusy(false);
    copyFlagged_ = false;
  }
  const bool ok = status == Status::Ok;
  out_.runCopied(lastSeq_, copyRun_, ok, ok ? nullptr : copyWhy(status));
  // "A save that returns Status::Full: hold with why = flash_full, and
  // retry the save after each run_copied" (run-storage.md, item 8). The
  // save deletes the copied run for its room; when it goes through, the
  // robot unholds by itself (saveDone).
  if (ok && state_ == State::Held && storing_ && saveFailed_ &&
      holdWhy_ != nullptr && strcmp(holdWhy_, kWhyFlashFull) == 0) {
    saveFailed_ = false;
    unholdAfterSave_ = true;
    wantSave(SaveKind::Progress);
  }
}

// The run header (run-storage.md, "The run file": Info), as key=value
// lines: what the robot is, how it is set up, and the clocks. PX4 puts the
// same in a log's first messages: "software version, message format,
// initial parameter values" (ULog file format); ArduPilot writes VER and
// one PARM for each parameter. Returns the length.
size_t Machine::runHeader(char* out, size_t size) const {
  size_t len = 0;
  bool ok =
      headerText(out, size, len, "fw", cfg_.fwVersion) &&
      headerNumber(out, size, len, "proto", kProtocolVersion) &&
      headerNumber(out, size, len, "boot_n", bootCount_) &&
      headerText(out, size, len, "mode", modeName(mode_)) &&
      // The host's clock at Start, empty when it sent none, beside
      // the robot's own time since it started.
      headerText(out, size, len, "host_time", hostTime_) &&
      headerNumber(out, size, len, "robot_us", d_.clock.nowUs()) &&
      headerText(out, size, len, "angle", d_.angle.name()) &&
      headerNumber(out, size, len, "angle_cpr", d_.angle.countsPerRev()) &&
      headerText(out, size, len, "load", d_.loadCell.name()) &&
      headerText(out, size, len, "log", d_.log.name()) &&
      headerNumber(out, size, len, "log_keeps",
                   d_.log.survivesPowerLoss() ? 1 : 0) &&
      headerNumber(out, size, len, "sim", cfg_.simulated ? 1 : 0) &&
      headerNumber(out, size, len, "steps_rev", cfg_.stepsPerRev);
  if (dialPositionKnown()) {
    ok = ok && headerNumber(out, size, len, "zero_mdeg", zeroMdeg_);
  }
  // Every setting, the robot's and the run's: `set.name=value`, and no
  // value for one that is not set.
  for (size_t i = 0; i < kKeyCount && ok; ++i) {
    const Key k = static_cast<Key>(i);
    char key[4 + kSettingNameBytes];
    const int n = snprintf(key, sizeof(key), "set.%s", Settings::def(k).name);
    ok = n > 0 && n < static_cast<int>(sizeof(key));
    if (ok && settings_.isSet(k)) {
      ok = headerNumber(out, size, len, key, settings_.get(k));
    } else if (ok) {
      ok = headerText(out, size, len, key, "");
    }
  }
  SAFECRACKER_ASSERT(ok);  // kRunInfoMax holds every line (storage.h)
  return len;
}

// The checkpoint of this moment (run-storage.md, item 5). The Storage task
// adds where the copy from the ring has got. A run in Manual mode has
// nothing to resume, so its record says the run ended from the first save.
void Machine::fillCheckpoint(Checkpoint& cp, SaveKind kind) const {
  const bool resumable = mode_ == UnitMode::Production && kind != SaveKind::End;
  cp.status = resumable ? RunStatus::InProgress : RunStatus::Ended;
  cp.runId = d_.storage.openRunId();
  cp.zeroSet = dialPositionKnown();
  cp.zeroMdeg = zeroMdeg_;
  cp.angleMdeg = d_.sampler.angleMdeg();
  cp.encCounts = d_.sampler.encCounts();
  const uint32_t cpr = d_.angle.countsPerRev();
  cp.encCpr = cpr <= UINT16_MAX ? static_cast<uint16_t>(cpr) : 0;
  cp.savedUs = d_.clock.nowUs();
  captureRunSettings(settings_, cp);
  if (mode_ == UnitMode::Production) {
    proc_.save(cp.procedure);
  } else {
    cp.procedure.version = 0;  // an empty block
    cp.procedure.len = 0;
  }
}

uint32_t Machine::blockCrc(const ProcedureBlock& b) {
  SAFECRACKER_ASSERT(b.len <= kProcedureBlockMax);
  const uint8_t head[4] = {
      static_cast<uint8_t>(b.version), static_cast<uint8_t>(b.version >> 8),
      static_cast<uint8_t>(b.len), static_cast<uint8_t>(b.len >> 8)};
  return crc32Final(crc32Update(crc32Update(kCrc32Start, head, sizeof(head)),
                                b.bytes, b.len));
}

// Starting, driver still disabled: asks the Storage task for the run's
// file. The job ends the run before this one, makes room, writes the file
// with its header and saves the first checkpoint (Storage::openRun).
void Machine::askRunFile() {
  SAFECRACKER_ASSERT(state_ == State::Starting && !storing_ && !openAsked_);
  // startAllowed() saw the Storage task idle, and it takes no job in
  // Starting but this one.
  SAFECRACKER_ASSERT(!d_.storage.busy() && save_ == SaveStep::None);
  d_.storage.setRunInfoLen(
      runHeader(d_.storage.runInfo(), kRunInfoMax - kRunLineMax));
  Checkpoint& cp = d_.storage.draft();
  fillCheckpoint(cp, SaveKind::Progress);
  draftCrc_ = blockCrc(cp.procedure);
  saveT0_ = d_.clock.nowUs();
  if (!d_.storage.request(Storage::Job::OpenRun)) {
    // It was idle (asserted above), so the file system is not ready.
    fail(Fault::RunStore, "no_storage");
    return;
  }
  openAsked_ = true;
  step_ = kStartWait;
}

const char* Machine::saveWhy(Status status) {
  if (status == Status::Ok) {
    return nullptr;
  }
  return status == Status::Full ? kWhyFlashFull : kHoldSaveFailed;
}

uint32_t Machine::sinceSaveAskedMs() const {
  const int64_t us = d_.clock.nowUs() - saveT0_;
  return us <= 0 ? 0 : static_cast<uint32_t>((us + 500) / 1000);
}

// The Storage task has ended Job::OpenRun.
void Machine::runOpened(Status status) {
  SAFECRACKER_ASSERT(openAsked_);
  openAsked_ = false;
  const bool ok = status == Status::Ok;
  out_.runFile(lastSeq_, ok, saveWhy(status), d_.storage.openRunId(),
               d_.storage.deletedRuns(), sinceSaveAskedMs());
  if (ok) {
    storing_ = true;
    stageSpent_ = false;  // a new file starts with an empty stage buffer
    unsaved_ = false;     // what the ring held went into this file
    saveFailed_ = false;
    blockCheck_ = false;
    savedCrc_ = draftCrc_;
  }
  if (state_ == State::Starting && step_ == kStartWait) {
    if (ok) {
      step_ = kStartEnable;
    } else {
      // the driver was never enabled
      fail(Fault::RunStore, saveWhy(status));
    }
  } else if (ok) {
    // Stop or a fault came while the file was written. The run ends before
    // it moved; its file takes what the ring holds and is left.
    wantSave(SaveKind::Last);
  }
}

// A save point. The save itself starts in saveService(), once the motor
// stands and the Storage task is free.
void Machine::wantSave(SaveKind kind) {
  SAFECRACKER_ASSERT(storing_);
  if (save_ == SaveStep::Asked) {
    // A later save point during a save: one more save follows it.
    saveAgain_ = true;
    againKind_ = kind > againKind_ ? kind : againKind_;
    return;
  }
  saveKind_ =
      (save_ == SaveStep::Wanted && saveKind_ > kind) ? saveKind_ : kind;
  save_ = SaveStep::Wanted;
}

// Before each move of the procedure: true when nothing has to be saved
// first. The procedure's block of the checkpoint changes when a position or
// a trial combination is finished, a phase ends or the procedure asks for a
// hold (procedure.h, save()), so a changed block is a save point: "The
// firmware saves a checkpoint after each position, while the motor is
// stopped" (design, "Checkpoints and resume").
//
// After a save between two moves of a run, the next move also waits for
// one part of a read in course, so the laptop's copy moves "at the end of
// each position" (design, "Consequence of the flash rule for downloads").
// The motor stands for the save already; the read adds the time of one
// flash read of up to kRunReadBytes. Its lines go out during the moves
// that follow.
bool Machine::savedForNextMove() {
  if (save_ != SaveStep::None) {
    return false;
  }
  if (readAtStop_) {
    readAtStop_ = false;
    if (read_ == ReadStep::Waiting && !d_.storage.busy() && !copyJob_ &&
        !d_.stepper.isRunning()) {
      askRead();
    }
  }
  if (read_ == ReadStep::Asked) {
    return false;  // the part is read while the motor stands
  }
  if (!storing_ || !blockCheck_) {
    return true;
  }
  if (d_.storage.busy()) {
    // The Storage task is copying the ring for a long move
    // (saveService). The checkpoint's draft is filled only while that
    // task is idle, so the next move waits for it.
    return false;
  }
  blockCheck_ = false;
  ProcedureBlock& block = d_.storage.draft().procedure;
  proc_.save(block);
  if (blockCrc(block) == savedCrc_) {
    return true;
  }
  wantSave(SaveKind::Progress);
  return false;
}

// Starts the save that is wanted, and applies the save rule: "If unsaved
// samples pass 75% of the ring, the firmware holds at the end of the
// current reading, saves, and carries on" (design, "Data logging", item 5).
// The pause is taken where the motor already stands between two moves, in
// Execute, and in Held, where commands and events are still stored for as
// long as the hold lasts. After a save that failed, the rule waits for
// Unhold.
void Machine::saveService(int64_t now) {
  if (save_ == SaveStep::None && storing_ && !saveFailed_ && saveDue(d_.log)) {
    const bool running = state_ == State::Execute || state_ == State::Held;
    if (running && move_.kind == MoveKind::None) {
      wantSave(SaveKind::Progress);
    } else if (running && !stageAsked_ && !stageSpent_ && !d_.storage.busy()) {
      // A move that outlasts the ring. Flash cannot be written while the
      // motor turns, so the Storage task copies the ring's records into
      // the run store's buffer in PSRAM and the ring takes new ones
      // (RunStore::stageAhead). The save after the move writes them.
      stageAsked_ = d_.storage.request(Storage::Job::Stage);
    }
  }
  if (save_ != SaveStep::Wanted || d_.storage.busy() ||
      d_.stepper.isRunning() || move_.kind != MoveKind::None) {
    return;
  }
  Checkpoint& cp = d_.storage.draft();
  fillCheckpoint(cp, saveKind_);
  draftCrc_ = blockCrc(cp.procedure);
  // With the driver enabled the sensor tasks miss samples while flash is
  // written: the Sampler pauses its checks for that time and marks the gap
  // (design, "No flash access while the motor turns", item 4).
  const bool enabled = d_.stepper.enabled();
  // The file is finished when the run is complete, and when a Manual
  // session stops: nothing resumes a session, so the laptop may copy it.
  saveEnds_ = saveKind_ == SaveKind::End ||
              (saveKind_ == SaveKind::Last && mode_ == UnitMode::Manual);
  d_.storage.setSave(saveEnds_, !enabled);
  d_.sampler.setFlashBusy(enabled);
  saveFlagged_ = enabled;
  saveT0_ = now;
  save_ = SaveStep::Asked;
  // A save between two moves of a run: a read in course takes its next
  // part at the same stop (savedForNextMove).
  readAtStop_ = state_ == State::Execute && mode_ == UnitMode::Production;
  if (!d_.storage.request(Storage::Job::Save)) {
    saveDone(Status::NotReady);  // run storage is gone
  }
}

// The Storage task has ended Job::Save, with every record up to the save
// in the run's file, or with the ring still holding them.
void Machine::saveDone(Status status) {
  SAFECRACKER_ASSERT(save_ == SaveStep::Asked && storing_);
  if (saveFlagged_) {
    d_.sampler.setFlashBusy(false);
    saveFlagged_ = false;
  }
  const bool ok = status == Status::Ok;
  const SaveKind kind = saveKind_;
  save_ = SaveStep::None;
  stageSpent_ = false;  // a save empties the stage buffer, or will again
  out_.save(lastSeq_, d_.storage.draft().runId, ok, saveWhy(status), saveEnds_,
            sinceSaveAskedMs(), ok ? d_.storage.savedBytes() : 0);
  saveFailed_ = !ok;
  if (ok) {
    savedCrc_ = draftCrc_;
  }
  if (saveAgain_) {
    saveAgain_ = false;
    saveKind_ = againKind_;
    againKind_ = SaveKind::Progress;
    save_ = SaveStep::Wanted;
    return;
  }
  if (kind != SaveKind::Progress) {
    // The run has stopped, ended or met a fault. Nothing more is stored
    // for it. If this save failed, the ring keeps the run's last records.
    storing_ = false;
    unsaved_ = !ok;
    saveFailed_ = false;
    return;
  }
  const bool unhold = unholdAfterSave_ && ok && state_ == State::Held;
  unholdAfterSave_ = false;
  if (unhold) {
    // The save that held the run has gone through now that the laptop has
    // copied a run: "It issues Unhold by itself when the condition clears"
    // (design, "Commands").
    command(Command::Unhold, 0, false);
    return;
  }
  if (ok) {
    return;
  }
  if (mode_ == UnitMode::Manual) {
    // Manual mode has no Hold. The session goes on and is not stored from
    // here: the `save` event has said so.
    storing_ = false;
    saveFailed_ = false;
  } else if (state_ == State::Execute) {
    // "A save that returns Status::Full: hold with why = flash_full"
    // (run-storage.md, item 8); any other failed save holds the same way.
    holdWhy_ = saveWhy(status);
    command(Command::Hold, 0, false);
  }
}

void Machine::handleCommand(const Message& m) {
  switch (m.op) {
    case Op::Packml:
      if (m.command == Command::Unhold && m.wheels != 0) {
        cmdUnholdWheels(m);
      } else {
        if (m.command == Command::Start) {
          // The host's clock at Start, for the run header: the robot has
          // no clock of its own.
          (void)snprintf(hostTime_, sizeof(hostTime_), "%s", m.hostTime);
        }
        command(m.command, m.id, true);
      }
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
    case Op::Trial:
    case Op::TrialsClear:
      cmdTrial(m);
      break;
    case Op::DriverReg:
      cmdDriverReg(m);
      break;
    case Op::DiagTest:
      cmdDiagTest(m);
      break;
    case Op::Diag:
      cmdDiag(m);
      break;
    case Op::StallTest:
      cmdStallTest(m);
      break;
    case Op::Restart:
      cmdRestart(m);
      break;
    default:
      if (!handleStorageCommand(m)) {
        cmdManual(m);
      }
      break;
  }
}

// The commands of run storage and of the laptop's copy. False: `m` is none
// of them.
bool Machine::handleStorageCommand(const Message& m) {
  switch (m.op) {
    case Op::Runs:
      cmdRuns(m);
      return true;
    case Op::StorageFormat:
      cmdStorageFormat(m);
      return true;
    case Op::RunResume:
      cmdRunResume(m);
      return true;
    case Op::RunRead:
      cmdRunRead(m);
      return true;
    case Op::RunCopied:
      cmdRunCopied(m);
      return true;
    case Op::RunReadStop:
      cmdRunReadStop(m);
      return true;
    default:
      return false;
  }
}

}  // namespace safecracker
