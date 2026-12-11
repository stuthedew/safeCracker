// Host protocol: JSON Lines, one JSON object per line, at most 256 bytes,
// the same on Wi-Fi and USB (docs/firmware-architecture.md, F13 and "Host
// communication"; message types from the dashboard document, "Message
// protocol"). JSON is read and written with ArduinoJson, with its memory
// taken from a fixed arena so nothing is allocated after initialization.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/faults.h"
#include "safecracker/hal.h"
#include "safecracker/packml.h"
#include "safecracker/settings.h"
#include "safecracker/slip_check.h"

namespace safecracker {

// 2 since 7 Dec 2026: dial angles go as whole 0.001 degrees (am, xm)
// in place of degrees (a, x).
constexpr int kProtocolVersion = 2;
constexpr size_t kMaxLine = 256;
// ArduinoJson takes one 4096-byte pool plus its strings for a 256-byte line
// (measured on the host build; the tests fail if a message does not fit).
constexpr size_t kJsonArenaBytes = 12288;
// The most numbers a combination has: one per wheel (moves.h, kMaxWheels).
constexpr int kMaxCombination = 4;
// The host's clock in a Start command: an RFC 3339 date and time, such as
// "2026-11-29T02:30:00.250-06:00" (29 characters).
constexpr size_t kHostTimeMax = 35;

enum class MsgType : uint8_t { Hello, Cmd, Ping, Resend };

enum class Op : uint8_t {
  Packml,  // reset, start, stop, hold, unhold, abort, clear
  Mode,    // unit mode change
  Jog,
  JogStop,  // the jog button was released
  Dial,     // set the dial position (Set zero is dial position 0)
  Goto,     // go to number
  Read,     // one reading
  Set,
  Unset,
  Settings,       // report every setting
  Trial,          // add a trial combination to the run's list
  TrialsClear,    // empty that list
  DriverReg,      // read one register of the motor driver
  Restart,        // restart the robot, as its reset button does
  Runs,           // list the run files in flash
  StorageFormat,  // format the flash file system: every run is lost
  RunResume,      // go on with the run in progress from its checkpoint
  RunRead,        // send a part of a run's file
  RunCopied,      // the laptop has the whole run, with this size and CRC
  RunReadStop,    // end the read in course
  DiagTest,       // switch the test of the driver's DIAG wire on or off
  Diag,           // report the DIAG wire's level
  StallTest,      // the skipped-step test (stall_test.h)
  Try,            // Manual cycle: dial one trial combination, Final turn
  Position,       // Manual cycle: both contact points with the wheels parked
  WheelCount,     // Manual cycle: the wheel count
};

// One parsed line from the host. Numbers arrive as JSON numbers in the units
// of the dashboard document (dial numbers, numbers per second, mN.m) and are
// held here as integers in thousandths.
struct Message {
  MsgType type;
  int32_t proto;  // hello
  uint32_t n;     // ping
  uint32_t from;  // resend
  uint32_t id;    // cmd
  bool hasId;     // cmd: the id was readable, so the command can be refused
  Op op;
  Command command;  // Op::Packml
  int32_t wheels;   // unhold: the wheel count to go on with; 0 = not given
  UnitMode mode;    // Op::Mode
  int32_t dir;      // jog, goto, stall_test: +1 rising numbers, -1 falling,
                    // 0 shortest (goto only)
  int32_t turns;    // goto: extra full turns
  int32_t toMnum;   // goto, read, dial ("n")
  int32_t mnps;     // jog, read: speed; 0 = use the setting
  int32_t stopUnm;  // read: torque rise that ends it; 0 = use the setting
  char key[16];     // set, unset
  int32_t value;    // set
  int32_t numbers[kMaxCombination];  // trial, try, position: one per wheel
  int32_t numberCount;               // trial, try, position
  int32_t reg;                       // driver_reg: register address, 0 to 127
  char hostTime[kHostTimeMax + 1];   // start: the host's clock; "": not given
  uint32_t run;                      // run_read, run_copied: the run's number
  uint32_t at;                       // run_read: the first byte wanted
  uint32_t len;  // run_read: how many bytes; run_copied: the copy's size
  uint32_t crc;  // run_copied: the CRC-32 of the copy
  bool on;       // diag_test
};

enum class ParseResult : uint8_t {
  Ok,
  BadJson,
  TooLong,
  UnknownType,
  BadField
};

class Parser {
 public:
  ParseResult parse(const char* line, size_t len, Message& out);

 private:
  uint8_t arena_[kJsonArenaBytes];
};

struct HelloInfo {
  const char* fw;
  bool simulated;
  const char* angleName;
  uint32_t angleCountsPerRev;
  int32_t angleLatencyUs;
  // False with the step count as the angle: it cannot show a stall.
  bool followingErrorCheck;
  const char* loadName;
  int32_t loadLatencyUs;
  const char* logName;
  bool logSurvivesPowerLoss;
  const char* resetReason;
  // How many times the robot has started, as the boot record has it. A
  // host tells a restart from a reconnect by it: the sample numbers of a
  // ring in RAM start again at 0, and a count that went up says so even
  // when the numbers have already passed the old ones.
  uint32_t bootCount;
};

// The result of the skipped-step test (event `stall_test`). Speeds in
// 0.001 rev/s; 0 means none. The fields after `model` are sent only when
// they have a value: `max` with a speed that ran clean, `kv` with the check
// "over".
// The largest values a `stall_test` line reports: with them the line is 255
// bytes. A speed, current or voltage above 99,999 (100 rev/s, 100 A, 100 V)
// or a torque above 9,999,999 uN.m (10 N.m, 23 times the motor's holding
// torque) is reported as this.
constexpr int32_t kStallReportTop = 99999;
constexpr int32_t kStallReportTopUnm = 9999999;

struct StallReport {
  int32_t dir;
  int32_t runCurrentMa;
  const char* end;  // stallEndName
  int32_t skipMrps;
  int32_t cleanMrps;
  int32_t topMrps;
  int32_t torqueUnm;
  int32_t supplyMv;    // -1: not measured
  int32_t predMrps;    // the model as the run uses it
  int32_t predVmMrps;  // the same at the measured supply; -1: none
  const char* model;   // modelCheckName
  int32_t maxMrps;     // the proposed maximum dial speed
  int32_t kvPermille;  // the refitted usable share of the supply
};

// The largest ratio a `fit` line reports, in 0.001: with it the longest line
// is 254 bytes. A larger ratio is reported as this.
constexpr int32_t kFitRatioTopMilli = 999999;

// The fit details of one reading (event `fit`). Slopes are in load cell
// counts per degree of dial angle.
struct FitReport {
  uint32_t triggerSeq = 0;  // the sample that reached the stop rise
  int32_t baseCounts = 0;   // the reading's baseline
  bool fitted = false;      // the fit gave a contact point
  int32_t cpMdeg = 0;       // its dial angle, as in the samples
  int32_t levelCounts = 0;  // the free-running line there
  int32_t riseCounts = 0;   // the rising line there
  int32_t slopeFree = 0;
  int32_t slopeRise = 0;
  uint16_t nFree = 0;
  uint16_t nRise = 0;
  int32_t residualCounts = 0;
  bool hasLine = false;     // the line check was measured
  int32_t lineMilli = 0;    // RMS of the confirmation samples / noise,
                            // at most kFitRatioTopMilli
  int32_t noiseCounts = 0;  // the noise it was divided by
  bool hasSlope = false;    // an earlier slope was known
  int32_t slopeMilli = 0;   // rising slope / earlier slope, within
                            // +-kFitRatioTopMilli
  int32_t slopeRef = 0;     // the earlier slope
};

// Writes messages to one link. One Reporter per task that writes.
// Takes the lines the robot keeps in its own log beside the samples
// (design, "What is saved besides samples").
class LineStore {
 public:
  virtual ~LineStore() = default;
  virtual void storeLine(const char* line, size_t len) = 0;
};

// What the state machine counts between two health records (design, "What
// is saved besides samples").
struct HealthRecord {
  uint32_t ms = 0;        // time the record covers
  uint32_t gapUs = 0;     // longest time between two samples, a pause for a
                          // flash write left out
  uint32_t missed = 0;    // samples numbered that never reached the state
                          // machine
  uint32_t ringMax = 0;   // most slots of the ring that were unsaved
  uint32_t badLines = 0;  // damaged lines received
  uint32_t linesNotStored = 0;  // lines the ring did not take
};

class Reporter {
 public:
  explicit Reporter(HostLink& link) : link_(link) {}

  // Where the lines that record what the robot did are kept: every `evt`,
  // `done` and `ack` line, as sent. Samples (`d`) are stored as samples, and
  // `hello`, `pong` and `set` only answer the host. setStoring(false)
  // leaves out lines that repeat a status for a host that has just
  // connected.
  void setStore(LineStore* store) { store_ = store; }
  void setStoring(bool on) { storing_ = on; }

  void hello(const HelloInfo& h);
  void ack(uint32_t id, bool ok, const char* why);
  void done(uint32_t id, const char* why, uint32_t s0, uint32_t s1);
  void doneReading(uint32_t id, const char* why, uint32_t s0, uint32_t s1,
                   const char* fit, bool hasCp, int32_t cpMnum);
  void sample(const Sample& s);
  // `why` is the cause of a hold, sent with Holding and Held, else nullptr.
  void state(State st, UnitMode mode, uint32_t seq, const char* why);
  // why: the first fault's cause when known (Machine::faultWhy_), or nullptr.
  void fault(Fault f, uint32_t bits, State st, uint32_t seq, int64_t us,
             int32_t angleMdeg, int32_t raw, const char* why = nullptr);
  void event(const char* code, uint32_t seq);
  void eventValue(const char* code, uint32_t seq, const char* field, int32_t v);
  // Load cell noise in Starting and the limit it is held against.
  void lcNoise(uint32_t seq, int32_t unm, int32_t limUnm);
  void eventText(const char* code, uint32_t seq, const char* field,
                 const char* text);
  // A firmware update in course. `pct` below 0 and `why` nullptr are left
  // out.
  void update(uint32_t seq, const char* phase, int32_t pct, const char* why);
  // The result of the last update. keyId: the fingerprint of the public key
  // that update images are checked against, or nullptr when the firmware
  // was built without one.
  void updateStatus(uint32_t seq, const char* last, const char* keyId);
  void selfTest(bool driver, bool encoder, bool loadCell, int32_t noiseCounts,
                uint32_t seq);
  // The fit of the reading whose `reading` event came just before, with
  // the same `seq`, and what the false-contact checks measured.
  void fitDetail(const FitReport& f, uint32_t seq);
  // One reading of a position. `backoffMdeg` is the free-running line of the
  // position's repeated readings (0: every reading starts from the middle of
  // the contact region); `locating`: this reading only located the contact
  // point, and the median leaves it out. `firstSeq` is the first sample of
  // the reading's move.
  void reading(int side, int index, const char* fit, bool hasCp, int32_t cpMnum,
               int32_t backoffMdeg, bool locating, uint32_t firstSeq,
               uint32_t seq);
  // Both contact points of one position. `phase` is the design's number of
  // the phase, `posMnum` the number under test (in phase 2 the middle of the
  // contact region), and `mnum` the number each of the `count` wheels was
  // dialed to.
  void position(int phase, int32_t posMnum, const int32_t* mnum, int count,
                int32_t leftMnum, int32_t rightMnum, uint32_t seq);
  // The low point of a graph: of the Mapping (phase 4) or, as the gate
  // number, of the Narrowing (phase 5). `lowMnum` is its dial number, sent
  // when one was found; `widthMnum` the narrowest contact region of the
  // graph and `highMnum` the width it is measured from.
  void lowPoint(int phase, bool found, int32_t lowMnum, int32_t widthMnum,
                int32_t highMnum, uint32_t seq);
  // The dial slip check found a position whose two contact points have both
  // moved the same way (slip_check.h); the robot holds with why dial_slip.
  // `phase` and `posMnum` are those of the position just read; the result
  // says which position of the run stood out and by how much.
  void dialSlip(int phase, int32_t posMnum, const SlipResult& r, uint32_t seq);
  // Defer (run setting rd_defer). A position whose reading failed was left
  // out, to be read again at the end of its phase; `count` positions of the
  // phase are deferred now. `why` is the cause of the hold the robot would
  // have made without Defer. `wheel` is the wheel under test of a test
  // combination of Wheel identification, 1 to the wheel count, and 0 in the
  // other phases, where the position's number says which one it is.
  void deferred(int phase, int32_t posMnum, int wheel, int count,
                const char* why, uint32_t seq);
  // The phase has read its last position and now reads its `count` deferred
  // positions again.
  void redo(int phase, int count, uint32_t seq);
  // A deferred position was read again. `ok`: it gave both contact points,
  // and its `position` event came just before; otherwise the robot holds.
  // `left` positions are still deferred. `wheel` as in `deferred`.
  void redone(int phase, int32_t posMnum, int wheel, bool ok, int left,
              uint32_t seq);
  // A trial combination was dialed and its Final turn has ended. `phase` is
  // the design's number of the phase that dialed it, and `stopMnum` the dial
  // number at the hard stop, sent when the lock opened.
  // `peakUnm` is the highest rise above the turn's baseline of a turn that
  // met no stop, in micronewton-metres, or -1 when not sent. `baseUnm` is
  // how far the turn's baseline lay from the reference tare value, either
  // way, in micronewton-metres, or -1 when no baseline was known.
  void trial(int phase, const int32_t* mnum, int count, bool opened,
             int32_t stopMnum, int32_t peakUnm, int32_t baseUnm, uint32_t seq);
  // The wheel count has ended (phase 3). `used` is the count the run goes
  // on with, and `measured` the count the six turns gave, 0 when they gave
  // none. `levelUnm` holds the mean running torque of each of the `turns`
  // turns. `pickMnum` holds the dial number of each of the `measured`
  // pickups, and `pickFound` whether it was located.
  // Wheel identification (phase 6) has read its test combinations for the
  // gate number `gateMnum`. `widthMnum` holds the contact region width of
  // the test of each of the `count` wheels, for those `tested`; `wheel` is
  // the wheel that owns the gate, or 0 when the tests do not show it.
  // `highMnum` is the Mapping's high level and `lowMnum` the Narrowing's
  // narrowest width.
  void wheelId(int32_t gateMnum, const int32_t* widthMnum, const bool* tested,
               int count, int wheel, int32_t highMnum, int32_t lowMnum,
               uint32_t seq);
  void wheelCount(int used, int measured, int32_t parkedMnum,
                  const int32_t* levelUnm, int turns, const int32_t* pickMnum,
                  const bool* pickFound, uint32_t seq);
  void driverReg(uint32_t seq, uint8_t reg, uint32_t value);
  // One move of the skipped-step test: its speed, how far the dial at rest
  // was behind the steps since the test began, and the highest load cell
  // torque of the move.
  void stallStep(uint32_t seq, int32_t mrps, int32_t lostMdeg, int32_t unm);
  // The skipped-step test's result (StallReport).
  void stallTest(uint32_t seq, const StallReport& r);
  // A Manual cycle has ended: `op` is its command, `end` how it ended.
  void cycle(uint32_t seq, const char* op, const char* end);
  // The DIAG wire check: whether the stall output test is on, the wire's
  // level now, and whether it was high on any pass since the test was
  // switched on.
  void diag(uint32_t seq, bool test, bool high, bool seen);
  void dialZero(uint32_t seq, bool set, int32_t zeroMdeg,
                const char* why = nullptr);
  // Run storage as the robot found it at start-up: whether the flash file
  // system mounted, what the checkpoint copies held (`checkpoint`:
  // checkpointFoundName), and the run the checkpoint names, when it holds
  // one.
  // `fsState`: fileSystemStateName, what the mount at start-up or a format
  // since made of the file system.
  void storage(uint32_t seq, bool fileSystem, const char* fsState,
               const char* checkpoint, bool otherCopyDamaged, bool hasRun,
               uint32_t runId, bool runEnded);
  // The first line after every restart: the count of starts (kept in
  // settings memory), why the chip restarted, the place of a failed
  // assertion (nullptr or "": none), the firmware version, and the sample
  // ring with the slots it still holds unsaved from before the restart.
  void boot(uint32_t seq, uint32_t count, const char* reset,
            const char* assertPlace, const char* fw, const char* logName,
            uint32_t unsaved);
  // The health record: how the robot itself ran over the last `ms`
  // milliseconds (HealthRecord). `sys` is left out where no monitor is set.
  void health(uint32_t seq, const HealthRecord& h, const SystemHealth* sys);
  // True once after each `position` or `trial` line: a position has ended.
  bool takePositionEnded() {
    const bool ended = positionEnded_;
    positionEnded_ = false;
    return ended;
  }
  // The line after `boot`: what the sample ring's opening at this start-up
  // found (RecoveryReport), with the ring's size in slots.
  // `fram`, after each hello while the FRAM chip is not used: why
  // (Machine::setFramProblem). The hello line has no room for it.
  void framProblem(uint32_t seq, const char* why);
  // framProblem: why the FRAM chip is not used, or nullptr.
  void ring(uint32_t seq, const char* logName, uint32_t slots,
            const RecoveryReport& found, const char* framProblem = nullptr);
  // One run file in flash, in the answer to `runs`.
  // A run's file was made in Starting (`ok`), or could not be (`why`).
  // `deleted`: copied runs deleted to make room. `ms`: how long it took.
  void runFile(uint32_t seq, bool ok, const char* why, uint32_t runId,
               uint32_t deleted, uint32_t ms);
  // The answer to `run_resume`, or to the robot's own resume after a power
  // loss: the run goes on (`ok`), or the first check that failed (`why`,
  // resumeWhyName in run_store.h, or the reason of a refused Start).
  // `zeroSet`: this start-up's dial position was used. Otherwise the
  // checkpoint's was, and `movedMdeg` is how far the dial stood from where
  // the checkpoint left it. `gap`: the sample ring was formatted since the
  // last save, so records after it are lost.
  void runResume(uint32_t seq, bool ok, const char* why, uint32_t runId,
                 bool zeroSet, int32_t movedMdeg, bool gap);
  // A save to flash has ended. `end`: it was the run's last, and its file is
  // finished.
  // `bytes`: the size of the run's file after a save that went through.
  void save(uint32_t seq, uint32_t runId, bool ok, const char* why, bool end,
            uint32_t ms, uint32_t bytes);
  void run(uint32_t seq, uint32_t runId, uint32_t bytes, bool copied);
  // A part of a run's file, in answer to `run_read`: `n` bytes, at most
  // kRunDataBytes (run_store.h), that stand at byte `at` of the file, as
  // base 64 (base64.h). The line has no sample number: it reports nothing
  // that happened on the robot.
  void runData(uint32_t runId, uint32_t at, const uint8_t* data, size_t n);
  // The end of that answer: `n` bytes were sent from byte `at` on, and the
  // file has `bytes`. `ok` false: `why` says what stopped the read, and the
  // bytes sent before it are good.
  void runRead(uint32_t seq, uint32_t runId, bool ok, const char* why,
               uint32_t at, uint32_t n, uint32_t bytes);
  // The answer to `run_copied`: the run is marked as copied (`ok`), or
  // `why` it is not.
  void runCopied(uint32_t seq, uint32_t runId, bool ok, const char* why);
  // The end of that answer: how many `run` lines came before it, whether
  // flash holds more runs than the list can, and the free room in flash.
  // `ok` false: the file system could not be read, and no `run` line came.
  void runs(uint32_t seq, bool ok, uint32_t count, bool more,
            uint32_t freeBytes);
  void pong(uint32_t n);
  void network(bool online, const char* ip, const char* host, uint16_t port,
               uint32_t seq);
  void setting(const SettingDef& d, bool isSet, int32_t value);

  // Lines that did not fit in kMaxLine bytes and were not sent.
  uint32_t dropped() const { return dropped_; }

 private:
  friend struct ReporterAccess;
  HostLink& link_;
  LineStore* store_ = nullptr;
  bool storing_ = true;
  bool storedType_ = false;  // the line being built is of a stored type
  bool positionEnded_ = false;
  uint32_t dropped_ = 0;
  uint8_t arena_[kJsonArenaBytes];
  char line_[kMaxLine + 1];
};

}  // namespace safecracker
