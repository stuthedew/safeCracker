// The Procedure task's logic: an active object that owns the PackML state
// machine, commands motion and runs the manipulation procedure. Other tasks
// reach it only through handleLine(), onSample() and faultRaised().
// Design: docs/firmware-architecture.md, "State machine", "Manipulation
// procedure" and "Faults and stop".
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/angle_source.h"
#include "safecracker/assert_record.h"
#include "safecracker/faults.h"
#include "safecracker/fit.h"
#include "safecracker/hal.h"
#include "safecracker/line_noise.h"
#include "safecracker/links.h"
#include "safecracker/motor_model.h"
#include "safecracker/packml.h"
#include "safecracker/procedure.h"
#include "safecracker/protocol.h"
#include "safecracker/reading.h"
#include "safecracker/sampler.h"
#include "safecracker/settings.h"
#include "safecracker/stall_test.h"
#include "safecracker/storage.h"
#include "safecracker/update_guard.h"

namespace safecracker {

struct MachineConfig {
  int32_t stepsPerRev;    // motor full steps x microsteps
  const char* fwVersion;  // `git describe --dirty`, compiled in (F18)
  bool simulated;         // true in the software-in-the-loop simulator
  MotorModel motor;       // motor, driver and supply, for the rapid speed
  // The largest run current the driver can set with the board's sense
  // resistors, in mA. 0 = no limit known. `run_cur_ma` is refused above the
  // lower of this and the motor's rated current (runCurrentLimitMa).
  int32_t maxRunCurrentMa;
};

// The largest `run_cur_ma` accepted: the lower of the driver's full scale and
// the motor's rated current, each where it is known (above 0).
constexpr int32_t runCurrentLimitMa(const MachineConfig& c) {
  const int32_t rated =
      c.motor.ratedCurrentMa > 0 ? c.motor.ratedCurrentMa : INT32_MAX;
  const int32_t driver = c.maxRunCurrentMa > 0 ? c.maxRunCurrentMa : INT32_MAX;
  return rated < driver ? rated : driver;
}

enum class ResetReason : uint8_t {
  PowerOn,
  Software,
  Watchdog,
  Panic,
  Brownout,
  Other
};
const char* resetReasonName(ResetReason r);

// Where the robot can be reached on the network. The host reads it over USB
// when service discovery does not find the robot (ESPHome's Improv reply
// carries the device's address for the same reason).
struct NetworkInfo {
  bool online;
  char ip[16];       // IPv4 address as text, empty when not online
  const char* host;  // mDNS host name, without ".local"
  uint16_t port;     // TCP port of the protocol
};

// Fixed by the design documents.
constexpr int64_t kHeartbeatTimeoutUs = 500000;  // host heartbeat timeout
constexpr int64_t kHoldToRunUs = 500000;         // hold-to-run timeout
// Rapid speed when the profile leaves it at "Max" and the run has logged no
// running torque yet: the motor then has twice the heaviest running torque
// FF-L-2937 allows (dial speeds document, "Torque-limited speed").
constexpr int32_t kRapidBeforeTorqueLogMrps = 2400;
// The motor has this many times the highest running torque logged in the
// run (design document R3, from Oriental Motor's safety factor of 2).
constexpr int32_t kTorqueSafetyFactor = 2;
// The torque-limited rapid speed is rounded to 0.1 rev/s, the step in which
// the dial speeds document gives its limits (2.4 and 3.6 rev/s), so that
// noise on the highest torque does not move the speed. That is 3 to 4% of
// the speed. The motor driver guards its own speed thresholds the same way,
// with "a hysteresis of 1/16 of the compare value to compensate for jitter"
// (TMC2209 datasheet, TSTEP). The speed only falls during a run, so
// rounding needs no hysteresis of its own.
constexpr int32_t kRapidStepMrps = 100;
constexpr int64_t kDriverPollUs = 1000000;  // driver status poll, 1 s
// Self-test: the load cell is watched for 250 ms. The window has to be
// longer than the HX711's settling time, 50 ms at 80 samples/s "from power
// up, reset, input channel change and gain change to valid stable output
// data" (datasheet, Table 2). 250 ms is 20 samples and 15 cycles of 60 Hz
// mains. No source gives the length itself (judgment): Klipper has no
// start-up check of its load cell, only a 10 s diagnostic run by hand
// (load_cell.py, LOAD_CELL_DIAGNOSTIC). Prusa's MK4 self-test waits 200 ms
// for new load cell samples (selftest_loadcell.cpp); its noise window is a
// 5 s countdown (selftest_MK4.cpp).
constexpr int64_t kSelfTestUs = 250000;
// Tare: the mean of one second of samples, as Klipper's LOAD_CELL_TARE
// takes it (load_cell.py, avg_counts: num_samples is the samples per
// second).
constexpr int32_t kTareSamples = 80;
static_assert(kTareSamples <= LineNoise::kMaxSamples,
              "the noise check runs over the tare's samples");
// Causes of a hold, sent as `why` with the Holding and Held state lines.
// RepRapFirmware tells its host the cause of a pause the same way
// (PrintPausedReason: user, gcode, stall, lowVoltage, driverError).
// The procedure's own causes are in procedure.h.
constexpr char kHoldCommand[] = "command";  // the host's hold command
// Why Start is refused between an accepted `restart` and the restart.
constexpr char kRestarting[] = "restarting";
// Why Start and a second `runs` are refused while the Storage task works
// on a job. ArduPilot answers a second log request the same way: "Log
// download in progress" (AP_Logger_MAVLinkLogTransfer.cpp).
constexpr char kBusy[] = "busy";
// Why a command that needs run storage is refused when the flash file
// system did not mount.
constexpr char kNoStorage[] = "no_storage";
// Cause of the hold after a save to flash that failed for another reason
// than a full flash, which holds with kWhyFlashFull (run_store.h). Also the
// `why` of the `save` and `run_file` events.
constexpr char kHoldSaveFailed[] = "save_failed";
// The newest 10 s of samples, kept in RAM for `resend` (controller document;
// design document, "What the controller document fixes", item 6).
constexpr size_t kResendSamples = 800;
// The longest that one tick spends on a resend. ArduPilot gives a requested
// parameter list the same share of one loop: "don't use more than 1ms
// sending blocks of parameters" (GCS_Param.cpp, queued_param_send).
constexpr int64_t kResendPassUs = 1000;

// Longest time in Execute without a health record. The design asks for one
// record a position, and a position is 4,800 samples in the run storage
// note's estimate, 60 s at 80 samples a second. A Manual
// session and a long position get one at the same rate. No source gives
// this figure: ArduCopter writes its performance record every 10 s
// (`update_logging, 0.1` in Copter.cpp), Klipper its statistics every
// second, Memfault's default heartbeat is an hour. It must stay under 71
// minutes, where the 32-bit microsecond counter behind the processor load
// wraps.
constexpr int64_t kHealthPeriodUs = 60000000;

class Machine : public FaultSink, private DialUnits, private TorqueLevels {
 public:
  struct Deps {
    Clock& clock;
    StepperDriver& stepper;
    AngleSource& angle;
    LoadCellAdc& loadCell;
    SampleLog& log;
    SettingsStore& store;
    LinkSwitch& links;
    Sampler& sampler;
    Lockable& flashMutex;
    Storage& storage;
  };

  Machine(const Deps& deps, const MachineConfig& config);

  // Loads the settings and picks the initial state from the reset reason.
  // `assertPlace` is the "file:line" of the failed assertion that caused
  // this restart, or nullptr. The Machine keeps its own copy.
  // detail: the chip's own, finer reset reason (such as "task_watchdog"),
  // which a reset_reason fault carries as its `why`; nullptr gives the
  // name of `reason`.
  void begin(ResetReason reason, const char* assertPlace = nullptr,
             const char* detail = nullptr);
  // One line from the host, without its newline. `link` is the number the
  // LinkSwitch gave the link it arrived on. Only the active link is obeyed;
  // a `hello` makes its link the active one.
  void handleLine(const char* line, size_t len, size_t link = 0);
  // The network state, whenever it may have changed. Reported on a change
  // and after each `hello`.
  void onNetwork(const NetworkInfo& n);
  // Firmware update (design, "Firmware update"). The Target layer receives
  // the image; these calls keep the state machine and the host informed.
  //
  // The image that runs is new and not confirmed yet. Until it is, Start is
  // refused with "update_pending" and no update may begin, because
  // confirming writes flash.
  void onImageUnconfirmed();
  void onImageConfirmed();
  // An update may begin: Idle, Stopped or Aborted, driver disabled, nothing
  // held. Aborted is included because the update may be the repair.
  bool updateAllowed() const;
  // The host asked for a restart and has its acknowledgement. The Target
  // layer sends what waits in its queue and restarts the chip.
  bool restartRequested() const {
    return updatePhase_ == UpdatePhase::Restarting;
  }
  // The image's flash writes begin. Takes the flash mutex and refuses Start.
  // False, with nothing changed, if an update is not allowed.
  bool updateBegin();
  void updateProgress(uint32_t done, uint32_t total);
  // `ok`: the image is written and a restart follows. Otherwise `why` names
  // what failed and the robot carries on as before.
  void updateEnd(bool ok, const char* why);
  // The result of the last update. Reported now and after each `hello`.
  void onUpdateResult(UpdateResult r);
  // The fingerprint of the public key that update images are checked
  // against: 16 hex digits in storage that outlives the Machine. nullptr:
  // the firmware was built without a key, and the Target layer then offers
  // no update over Wi-Fi. Call it before onUpdateResult().
  void setUpdateKey(const char* keyId) { updateKeyId_ = keyId; }

  // What measures the robot's own running for the health record. Without
  // one the record leaves those items out. Call it before begin().
  void setSystemMonitor(SystemMonitor* monitor) { monitor_ = monitor; }
  // Before begin(): why the FRAM chip is not used at this start-up, so the
  // sample ring is in RAM: "no_answer", "wrong_chip", "write_protected" or
  // "ring_failed". The ring event and hello carry it as `fram`.
  void setFramProblem(const char* why) { framProblem_ = why; }
  // The fault window (hal.h), given to the Sampler too; the run store gets
  // it from RunStore::setFaultWindow(). The sample count goes on above its
  // samples after a restart. Call it before begin() and before the sensor
  // tasks start.
  void setFaultWindow(FaultWindow* window) {
    window_ = window;
    d_.sampler.setFaultWindow(window);
  }

  // Every sample the Sampler finishes, in order.
  void onSample(const Sample& s);
  // Called at least every 10 ms: timeouts, state activities, move progress.
  void tick();
  // From the task that detected a fault. Safe from any task.
  void faultRaised(Fault f) override;

  State state() const { return state_; }
  UnitMode mode() const { return mode_; }
  Fault fault() const { return fault_; }
  Settings& settings() { return settings_; }
  bool dialPositionKnown() const { return position_ == DialPosition::Set; }
  // Dial number at the opening index, in thousandths of a number.
  int32_t dialMnum() const;
  uint32_t badLines() const { return badLines_; }
  // Lines that arrived on a link that is not the active one.
  uint32_t ignoredLines() const { return ignoredLines_; }
  // Lines the ring did not take (it was full, or its write failed): they
  // reached the host but are missing from the robot's own log.
  uint32_t linesNotStored() const { return linesNotStored_; }
  // Starts of the robot so far, this one included (the boot record's `n`).
  uint32_t bootCount() const { return bootCount_; }

 private:
  enum class MoveKind : uint8_t { None, Jog, Goto, Read, Watch, Test };
  struct Move {
    MoveKind kind = MoveKind::None;
    uint32_t id = 0;          // host command id, 0 when the procedure moves
    uint32_t s0 = 0;          // first sample number of the move
    int64_t deadlineUs = 0;   // motion timeout
    int64_t holdUntilUs = 0;  // jog: hold-to-run deadline
    int32_t startMdeg = 0;
    int32_t endSteps = 0;  // pulse counter position at the target
    int32_t dir = 0;
    uint32_t speedMHz = 0;
    bool slowStart = false;  // reversal: starts at the measurement feed rate
    bool stopping = false;   // a controlled stop was already asked for
    const char* why = "target";
  };

  // State machine
  void enter(State s);
  bool chopperConflict(Key k, int32_t value, char* why, size_t size);
  const char* holdWhy() const;
  void complete();
  void command(Command c, uint32_t id, bool fromHost);
  void abortWith(uint32_t bits);
  void loseDialPosition(const char* why);
  const char* positionRefusal() const;
  const char* commandRefusal(Command c, char* text, size_t size) const;
  void fail(Fault f);
  // The same, with the cause the fault record carries in `why`.
  void fail(Fault f, const char* why);
  void handleCommand(const Message& m);
  bool handleStorageCommand(const Message& m);
  void resendStart(uint32_t from);
  void resendService();
  void cmdMode(const Message& m);
  void cmdSetting(const Message& m);
  const char* updateRefusal() const;
  void reportUpdateStatus();
  // Execute in Manual mode is busy: a move, a save between two moves, or a
  // Manual cycle or the skipped-step test, which make them. Every Manual
  // command that moves the dial or writes the driver waits for this.
  bool manualBusy() const;
  void cmdManual(const Message& m);
  void cmdTrial(const Message& m);
  void cmdUnholdWheels(const Message& m);
  void cmdDriverReg(const Message& m);
  void cmdDiagTest(const Message& m);
  void cmdDiag(const Message& m);
  void diagService();

  // The skipped-step test (machine_stall.cpp; stall_test.h). It runs in
  // Execute in Manual mode: a lead-in that picks up every wheel, then one
  // move of two turns at each test speed, each judged at standstill.
  struct StallRun {
    enum class Step : uint8_t {
      StartMove,  // the next move starts as soon as no save is in course
      Moving,     // a test move is under way
      Settling    // at standstill since restSinceUs, then judged
    };
    Step step = Step::StartMove;
    bool lead = true;         // the move under way or next is the lead-in
    int64_t restSinceUs = 0;  // Settling
    bool hostQuiet = false;   // the test ends after the move under way
    int32_t dir = 0;          // +1 rising dial numbers, -1 falling
    int32_t mrps = 0;         // speed of the move under way or next
    int32_t topMrps = 0;
    int32_t cleanMrps = 0;     // the fastest speed that ran clean
    int32_t ferr0Mdeg = 0;     // following error at rest after the lead-in
    int32_t peakUnm = 0;       // highest torque of the test's moves
    int32_t stepUnm = 0;       // and of the move under way
    int32_t minSupplyMv = -1;  // lowest motor supply during the moves
  };
  const char* stallRefusal(int32_t& top) const;
  void cmdStallTest(const Message& m);
  void stallService(int64_t now);
  void stallMoved(int64_t now);
  void stallAtRest();
  void stallNextMove();
  void stallSample(const Sample& s);
  void stallAborted();
  void stallFinish(StallEnd end, int32_t skipMrps);
  MotorModel runModel() const;

  // A Manual cycle (machine_cycle.cpp; Procedure::startCycle): one step of
  // the procedure that a Manual-mode command runs on its own, with the moves
  // the run would make for it.
  struct CycleRun {
    const char* op = nullptr;   // the command that started it
    bool stopWanted = false;    // the host went quiet: stop and end
    const char* end = nullptr;  // how it ends once the move has stopped
  };
  const char* cmdCycle(const Message& m);
  void cycleService(int64_t now);
  void cycleStep();
  void cycleAborted();
  void cycleFinish(const char* end);

  // Health record (machine_health.cpp). One record at the end of each
  // position or trial combination, one a minute in Execute when none came,
  // and one where the run stops, completes or faults.
  void healthSample(const Sample& s);
  void healthService(int64_t now);
  void healthRunState(State s);
  void healthRecord(int64_t now);
  void healthRestart(int64_t now);
  void cmdRestart(const Message& m);
  void cmdRuns(const Message& m);
  void cmdStorageFormat(const Message& m);
  void cmdRunResume(const Message& m);
  // The laptop's copy of a run (design, "Copying a run as built").
  enum class ReadStep : uint8_t {
    None,
    Asked,    // the Storage task reads a part of the file
    Sending,  // its lines go out as the link has room
    Waiting,  // the next part waits for a place where flash may be read
    Closing,  // the closing `run_read` line is owed
  };
  bool copyAtStandstill() const;
  bool readNow() const;
  bool copyBusy() const {
    return read_ != ReadStep::None ||
           d_.storage.job() == Storage::Job::MarkCopied;
  }
  const char* runCopyRefusal() const;
  const char* runReadRefusal() const;
  void cmdRunRead(const Message& m);
  void cmdRunCopied(const Message& m);
  void askRead();
  void readDone(Status status);
  void readService();
  void listService();
  void listDone(Status status);
  void closeRead(const char* why);
  void cmdRunReadStop(const Message& m);
  void copyDone(Status status);
  bool storageAtRest() const;
  void reportStorage();
  void storageService();
  bool requestFlash(Storage::Job job);
  void flashDone();
  // Run storage: what a save is for, or None for no save. Where two save
  // points meet, the later value counts (wantSave).
  enum class SaveKind : uint8_t {
    None,
    Progress,  // the run goes on
    Last,      // the run has stopped or met a fault, and its file stays open
               // for a resume
    End        // the run is complete, and its file is finished
  };
  enum class SaveStep : uint8_t { None, Wanted, Asked };
  // The save that is wanted or in course.
  struct Save {
    SaveStep step = SaveStep::None;
    SaveKind kind = SaveKind::None;
    bool endsFile = false;  // Asked: the run's file is finished with it
    bool unholds = false;   // a copied run made room for it: when it goes
                            // through, the robot unholds by itself
  };
  bool storesRuns() const;
  bool storesThisStart() const;
  // Resume and End run (design, "Resume as built"): what the Reset or the
  // Start in course is for. Stop, Abort and a fault set it back to None.
  enum class RunAction : uint8_t {
    None,         // a plain Reset or Start
    End,          // this Reset is End run
    ResumeReset,  // Resume: Resetting runs its self-test
    ResumePlan,   // Resume: the Storage task runs the resume checks
    ResumeStart,  // Resume: Idle, and Start follows on the next pass
    Resumed       // Resume: this Start goes on with the stored run
  };
  const char* resumeRefusal() const;
  void startResume();
  void resumeService();
  void resetStorage(int64_t now);
  void resumePlanned();
  ResumeWhy restoreRun(const Checkpoint& cp);
  void resumeRefused(const char* why);
  void runEnded(Status status);
  void tailSaved(Status status);
  void startFile();
  const char* storageRefusal() const;
  const char* settingRefusal(bool robot) const;
  void startEnable();
  void tickCompleting();
  void tickAborting(int64_t now);
  size_t runHeader(char* out, size_t size) const;
  void fillCheckpoint(Checkpoint& cp, SaveKind kind) const;
  static uint32_t blockCrc(const ProcedureBlock& b);
  static const char* saveWhy(Status status);
  uint32_t sinceSaveAskedMs() const;
  void askRunFile();
  void runOpened(Status status);
  void wantSave(SaveKind kind);
  bool savedForNextMove();
  void saveService(int64_t now);
  void saveDone(Status status);
  const char* cmdDial(const Message& m);
  const char* cmdJog(const Message& m, int64_t now, Status& s);
  const char* cmdGotoOrRead(const Message& m, Status& s);
  const char* manualAction(const Message& m, int64_t now, Status& s);
  // Why Start is refused. With a key, the reason sent is `why:name`.
  struct StartRefusal {
    const char* why = nullptr;
    Key key = Key::Count;
  };
  bool startAllowed(StartRefusal& r) const;
  static constexpr size_t kStartRefusalMax = 40;
  static const char* startRefusalText(const StartRefusal& r, char* text,
                                      size_t size);
  int32_t stepSign() const;
  int32_t angleLatencyUs() const;
  bool speedsAllowed(StartRefusal& r) const;
  uint32_t maxSpeedMHz() const;
  uint32_t rapidMHz() const;
  uint32_t accelSps2() const;
  void runningTorqueSample(const Sample& s);
  void slowRapidMove();

  // State activities
  void tickResetting(int64_t now);
  void tickStarting();
  void tickManual(int64_t now);
  void tickProcedure(int64_t now);
  Status procStartReading(int32_t travelMnum);
  Status procStartWatch(const ProcStep& st);
  void procFinishReading();
  void procEnd(const ProcStep& st);
  void tickSupervision(int64_t now);
  bool samplesInUse() const;
  void releaseLog();
  void tickControlledStop(bool disable);
  void tickUnholding();
  void tickClearing();
  bool selfTestNow(bool& drv, bool& enc, bool& lc);
  Fault enableDriver();
  Status rewriteDriver();
  Fault silentDriverFault();
  Fault configureFault(Status s);
  const char* whyFor(Fault f) const;
  const char* selfTestWhy(bool drv, bool enc, bool lc, bool moved);
  const char* driverPartWhy();
  const char* driverCommWhy() const;
  const char* loadCellPartWhy() const;
  bool checkDriver();

  // Moves
  // `moveAccel` in steps/s2; 0: the lock profile's (accelSps2()).
  Status beginMove(MoveKind kind, uint32_t id, int32_t deltaMdeg,
                   uint32_t speedMHz, uint32_t moveAccel = 0);
  Status commandMotion(int32_t steps, uint32_t feed, uint32_t accel);
  int64_t moveDeadline(int64_t now, int32_t steps, uint32_t feed,
                       uint32_t accel) const;
  bool moveFinished(int64_t now);
  void endMove(const char* why);
  const char* readingResult(FitResult& r, bool& ok) const;
  void reportMoveDone(const char* why);

  // Units
  int32_t grad() const { return settings_.get(Key::Graduations); }
  int32_t mnumToMdeg(int64_t mnum) const;
  int32_t deltaToNumber(int32_t toMnum, int32_t dir, int32_t turns) const;
  int32_t mdegToMnum(int32_t mdeg) const override;
  int32_t reversalMdeg() const override;
  // TorqueLevels, for the procedure's Final turn (procedure.h).
  int32_t torqueLimitCounts() const override;
  uint32_t feedMHz(int32_t mnps) const;
  int32_t unmToCounts(int64_t unm) const override;
  int32_t countsToUnm(int64_t counts) const override;

  void reportSettings();
  void sendHello();

  // Puts a line into the sample ring, in order with the samples (design,
  // "Where the events go"). `source`: kLineSent, or the host link plus 1.
  void storeLine(const char* line, size_t len, uint8_t source);
  void bootRecord();
  void answerHello();
  void storeReceived(bool parsed, const Message& m, const char* line,
                     size_t len, size_t link);
  struct SentLines : LineStore {
    explicit SentLines(Machine& m) : machine(m) {}
    void storeLine(const char* line, size_t len) override {
      machine.storeLine(line, len, kLineSent);
    }
    Machine& machine;
  };

  Deps d_;
  MachineConfig cfg_;
  Settings settings_;
  Parser parser_;
  Reporter out_;
  SentLines sentLines_{*this};

  State state_ = State::Stopped;
  UnitMode mode_ = UnitMode::Production;
  int step_ = 0;  // sub-step inside the present state
  int64_t stateT0_ = 0;
  ResetReason resetReason_ = ResetReason::PowerOn;
  char assertPlace_[kAssertPlaceMax] = {};
  bool autoReset_ = false;

  std::atomic<uint32_t> pendingFaults_{0};
  uint32_t faultBits_ = 0;
  // The first fault's cause, when the part that raised it can tell: the
  // fault record's `why` (AngleSensor::problem). nullptr otherwise.
  const char* faultWhy_ = nullptr;
  // A cause chosen with the fault, for the next abortWith().
  const char* nextWhy_ = nullptr;
  // The parts a failed self-test names, each with its cause:
  // "driver:write_failed,encoder:magnet_strong,load_cell:bad_samples,moved"
  // is the longest, 69 characters.
  char selfTestWhy_[80] = {};
  Status lcTest_ = Status::Ok;  // the load cell's last self-test
  const char* framProblem_ = nullptr;
  Fault fault_ = Fault::None;
  State faultState_ = State::Stopped;

  int64_t lastHostUs_ = 0;
  int64_t lastDriverPollUs_ = 0;
  bool otpwReported_ = false;
  const char* holdWhy_ = nullptr;  // cause of the newest hold
  uint32_t badLines_ = 0;
  uint32_t ignoredLines_ = 0;
  uint32_t linesNotStored_ = 0;
  uint32_t bootCount_ = 0;

  // Health record
  SystemMonitor* monitor_ = nullptr;
  FaultWindow* window_ = nullptr;
  bool healthRunning_ = false;     // a run is in course: records are written
  HealthRecord health_{};          // counted since the last record
  int64_t healthT0_ = 0;           // when the counting began
  int64_t healthSampleUs_ = -1;    // time of the sample before, -1 for none
  uint32_t healthSeq_ = 0;         // its number
  uint32_t healthBad0_ = 0;        // badLines_ when the counting began
  uint32_t healthNotStored0_ = 0;  // linesNotStored_ likewise
  SystemHealth healthSys0_{};      // the monitor's counts likewise
  NetworkInfo net_{false, "", "", 0};
  char netHost_[kHostNameMax + 1] = {};  // the name net_.host points to

  // Firmware update. In every phase but None, Start, a restart and an
  // update are refused with updateRefusal().
  enum class UpdatePhase : uint8_t {
    None,
    Unconfirmed,  // the image that runs is new and may still be rolled back
    Writing,      // from updateBegin() to updateEnd(): the flash mutex is held
    Written,      // the restart into the new image follows
    Restarting    // the host asked for a restart
  };
  UpdatePhase updatePhase_ = UpdatePhase::None;
  int32_t updatePct_ = -1;  // Writing: the percentage last reported
  UpdateResult updateResult_ = UpdateResult::None;
  const char* updateKeyId_ = nullptr;

  // The dial position: not set since start-up; set, by Set zero or a
  // resume; or lost since the last Set zero (loseDialPosition).
  enum class DialPosition : uint8_t { NotSet, Set, Lost };
  DialPosition position_ = DialPosition::NotSet;
  // While Lost: why, as the fault code of a fault that can have let the
  // dial holder slip, or "stall_test" for a loss the skipped-step test
  // found at rest. nullptr otherwise.
  const char* zeroLostBy_ = nullptr;
  const char* lostBy() const;  // zeroLostBy_, checked against position_
  bool zeroLostDue_ = false;   // its dial_zero event follows the fault record
  // The DIAG wire check (cmdDiagTest): the stall output test is off; on,
  // with the wire not yet high on a pass since it was switched on; or on,
  // with the wire seen high since.
  enum class DiagCheck : uint8_t { Off, On, Seen };
  DiagCheck diag_ = DiagCheck::Off;
  int32_t zeroMdeg_ = 0;

  // Move and reading
  Move move_;
  int32_t lastDir_ = 0;
  bool flashHeld_ = false;
  Reading reading_;

  // Self-test and tare
  int32_t stMin_ = 0, stMax_ = 0, stCount_ = 0;
  int64_t tareSum_ = 0;
  int32_t tareN_ = 0;
  LineNoise tareNoise_;
  int32_t runTare_ = 0;
  int32_t holdMdeg_ = 0;

  // Torque-limited rapid speed: the highest running torque logged in this
  // run, and the rapid speed it allows (0: nothing logged yet).
  int32_t runTorqueUnm_ = 0;
  int32_t torqueRapidMrps_ = 0;
  bool marginWarned_ = false;

  // What the run does next
  Procedure proc_;

  // What owns Execute in Manual mode: single commands, each with its own
  // move, or a Manual cycle or the skipped-step test, which make their own
  // moves until they end. Each is refused while another owns Execute
  // (manualBusy).
  enum class ExecuteOwner : uint8_t { Commands, Cycle, StallTest };
  ExecuteOwner owner_ = ExecuteOwner::Commands;
  // The skipped-step test while it owns Execute.
  StallRun stall_;
  // The Manual cycle while it owns Execute, and the text of a refusal that
  // names a setting.
  CycleRun cycle_;
  char cycleWhy_[kStartRefusalMax] = {};

  // Newest samples, for `resend`
  Sample recent_[kResendSamples];
  size_t recentCount_ = 0;
  uint32_t lastSeq_ = 0;
  // A resend in course: the next sequence number to send and the last.
  bool resending_ = false;
  uint32_t resendNext_ = 0;
  uint32_t resendLast_ = 0;

  // The answer to `runs`: asked of the Storage task, then sent in portions.
  // The `storage` event is owed: a `hello` came while a storage job was in
  // course, or a format has ended.
  bool storageReportDue_ = false;
  // The list of runs for the host (cmdRuns): none; the Storage task makes
  // it; or its lines go out as the link has room.
  enum class ListStep : uint8_t { None, Asked, Sending };
  ListStep list_ = ListStep::None;
  bool listOk_ = false;  // while Sending: the list job's result
  size_t listNext_ = 0;  // while Sending: the next run of the list to send

  // The answer to `run_read`: read part by part by the Storage task and
  // sent in portions.
  ReadStep read_ = ReadStep::None;
  uint32_t readRun_ = 0;
  uint32_t readFrom_ = 0;          // the first byte asked for
  uint32_t readNext_ = 0;          // the next byte to send
  uint32_t readEnd_ = 0;           // one past the last byte asked for
  uint32_t readBytes_ = 0;         // the file's size, once a part was read
  size_t readGot_ = 0;             // bytes of the part in hand
  size_t readSent_ = 0;            // of which sent
  const char* readWhy_ = nullptr;  // what ended the read early, or nullptr
  // A save between two moves of a run has started: the next move waits for
  // one part of a read in course too (savedForNextMove).
  bool readAtStop_ = false;
  uint32_t copyRun_ = 0;  // the run of the MarkCopied job in course

  // The storage job in course accesses flash with the driver enabled, and
  // the Sampler was told so (requestFlash).
  bool flashFlagged_ = false;

  // Saving the run (docs/firmware/run-storage.md). Which job is in course,
  // and so what waits for one, is asked of the Storage task
  // (Storage::job).
  //
  // The run's file. While it is None, the ring's oldest records are released
  // without being saved (releaseLog).
  enum class RunFile : uint8_t {
    None,        // no run is stored
    Open,        // the run in course is stored in it
    LeftInRing,  // the run's last save failed: the ring keeps its last
                 // records until the next run's file, End run or a format
    TailDue      // after a restart with a run in progress: what the ring
                 // still holds of it goes into its file (resumeService)
  };
  RunFile file_ = RunFile::None;
  Save save_;
  SaveKind queuedSave_ = SaveKind::None;  // the save that follows this one
  bool stageSpent_ = false;  // the stage buffer is full until the next save
  bool saveFailed_ = false;  // the newest save failed; Unhold tries again
  bool blockCheck_ = false;  // the procedure ended a step since the last
                             // look at its block
  uint32_t savedCrc_ = 0;    // check value of the procedure block in flash
  uint32_t draftCrc_ = 0;    // and of the one being saved
  int64_t saveT0_ = 0;       // when the job in course was asked for

  // Resume and End run.
  RunAction runAction_ = RunAction::None;
  bool autoResumeDue_ = false;  // the run's auto_resume was 1 at power-up
  char hostTime_[kHostTimeMax + 1] = {};  // the host's clock at Start
};

}  // namespace safecracker
