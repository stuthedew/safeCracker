// Hardware abstraction layer (HAL): interfaces only. The Target layer
// implements them for the ESP32 and the Simulation layer for the host
// (docs/firmware-architecture.md, F17 and "Module structure and testing").
// Every call returns a status and the caller checks it (Power of Ten, rule 7).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

namespace safecracker {

enum class Status : uint8_t {
  Ok = 0,
  NotReady,  // no new data yet
  Timeout,
  IoError,
  Invalid,  // bad argument or bad sample
  Refused,  // not allowed in the present condition
  Latched,  // the fault latch is set
  NotSet,   // a setting this needs has no value
  Full,
};

// Time in microseconds since start, 64-bit (esp_timer_get_time() on target).
class Clock {
 public:
  virtual ~Clock() = default;
  virtual int64_t nowUs() const = 0;
};

// A short mutual-exclusion region. Used for the spinlock critical section
// around shared sample data, and for the flash mutex.
class Lockable {
 public:
  virtual ~Lockable() = default;
  virtual void lock() = 0;
  virtual void unlock() = 0;
};

// Dial angle sensor (AS5600 on the robot).
class AngleSensor {
 public:
  virtual ~AngleSensor() = default;
  virtual const char* name() const = 0;
  virtual uint32_t countsPerRev() const = 0;
  // filter: the sensor's own filter setting, or -1 to keep the chip default.
  virtual Status configure(int32_t filter) = 0;
  // Raw angle, 0 to countsPerRev() - 1.
  virtual Status read(uint16_t& counts) = 0;
  // Magnet detected and field strength in range.
  virtual Status selfTest() = 0;
  // Why the last read or self-test failed, as the short code that the fault
  // record carries in `why`: "no_answer" (no chip acknowledged its
  // address), "bus_stuck" (the I2C lines did not go high), "no_magnet",
  // "magnet_weak" or "magnet_strong". nullptr after one that worked, or for
  // a sensor that cannot tell.
  virtual const char* problem() const { return nullptr; }
  // True for a stand-in whose angle is the step count (angle_source.h):
  // the angle then says nothing about a stalled motor.
  virtual bool fromSteps() const { return false; }
};

// Load cell amplifier (HX711 on the robot). Values are sign-extended counts.
class LoadCellAdc {
 public:
  virtual ~LoadCellAdc() = default;
  virtual const char* name() const = 0;
  // Status::Invalid marks a bad sample (transfer slipped, or saturated).
  virtual Status read(int32_t& counts) = 0;
  virtual Status selfTest() = 0;
};

struct DriverConfig {
  int32_t runCurrentMa;
  int32_t holdCurrentMa;
  int32_t chopper;  // 0 = StealthChop, 1 = SpreadCycle
  // SpreadCycle settings (Trinamic AN001). -1 keeps the driver's own default.
  int32_t toff;
  int32_t tbl;
  int32_t hstrt;
  int32_t hend;
};

// The driver chip's own power-up values of the SpreadCycle settings, which
// apply where a setting is left at -1.
struct ChopperDefaults {
  int32_t toff;
  int32_t tbl;
  int32_t hstrt;
  int32_t hend;
};

// TMC2209 DRV_STATUS and GSTAT flags (datasheet rev 1.09, pp. 25, 38).
struct DriverStatus {
  bool overtempWarning;  // otpw: reported as a warning only
  bool overtemp;         // ot
  // DRV_STATUS bits 2 to 5 (TMC2209 datasheet rev 1.03, p. 34), one flag
  // per phase, so the fault record names the coil: phase A is the motor's
  // coil A (driver outputs OA1, OA2), phase B its coil B (OB1, OB2).
  bool shortToGroundA;  // s2ga
  bool shortToGroundB;  // s2gb
  bool lowSideShortA;   // s2vsa
  bool lowSideShortB;   // s2vsb
  bool reset;           // GSTAT reset: registers are back at reset values
  bool driverError;     // GSTAT drv_err
  bool chargePumpUv;    // GSTAT uv_cp
  bool anyError() const {
    return overtemp || shortToGroundA || shortToGroundB || lowSideShortA ||
           lowSideShortB || reset || driverError || chargePumpUv;
  }
};

// Stepper motor driver and step pulse generator (TMC2209 with
// FastAccelStepper on the robot). The method names follow FastAccelStepper.
//
// The fault latch lives here: while it is set, enable() and every move are
// refused, and only resetLatch() (the Clearing state) clears it. The enable
// line is never given to the step library.
class StepperDriver {
 public:
  virtual ~StepperDriver() = default;

  // Writes every driver register, confirms each write, and clears the
  // driver's reset flag. Called before every enable and in Clearing, because
  // the driver loses its registers with its supply (TMC2209 datasheet,
  // "External Reset"), and the hardware Stop button opens that supply.
  // Invalid: the driver cannot take one of the settings and has written no
  // register.
  Status configure(const DriverConfig& c) {
    return latch_.load() ? Status::Latched : doConfigure(c);
  }
  // Reads the chip's own SpreadCycle values. When the chip does not answer
  // (its supply is off), gives the values of the last read since start-up.
  // Not Ok: they have never been read.
  virtual Status chopperDefaults(ChopperDefaults& out) {
    (void)out;
    return Status::Timeout;
  }
  Status enable() {
    if (latch_.load()) {
      return Status::Latched;
    }
    const Status s = doEnable();
    enabled_.store(s == Status::Ok);
    return s;
  }
  void disable() {
    doDisable();
    enabled_.store(false);
  }
  bool enabled() const { return enabled_.load(); }

  // Both take effect on a move that is already under way, without
  // restarting it or changing its target. The Core relies on this at the
  // end of a reversal zone and when the rapid speed drops.
  Status setSpeedInMilliHz(uint32_t mHz) {
    return latch_.load() ? Status::Latched : doSetSpeed(mHz);
  }
  Status setAcceleration(uint32_t stepsPerS2) {
    return latch_.load() ? Status::Latched : doSetAcceleration(stepsPerS2);
  }
  Status move(int32_t steps) { return guard() ? doMove(steps) : refusal(); }
  Status runForward() { return guard() ? doRun(true) : refusal(); }
  Status runBackward() { return guard() ? doRun(false) : refusal(); }
  // Controlled stop: decelerates to standstill.
  void stopMove() { doStopMove(); }
  // No further step is issued (forceStopAndNewPosition).
  void forceStop() { doForceStop(); }
  bool isRunning() const { return doIsRunning(); }
  // Steps that have left the step pin, from the pulse counter.
  int32_t pulsePosition() const { return doPulsePosition(); }
  Status readStatus(DriverStatus& out) { return doReadStatus(out); }
  // Reads one of the driver's own registers for the checks on a new board
  // (host command driver_reg). Reads only: RepRapFirmware warns that writing
  // driver registers by hand "may result in damage to the stepper drivers"
  // (M569.2). Invalid: the driver has no readable register at that address.
  // Timeout: the driver did not answer.
  virtual Status readDriverRegister(uint8_t reg, uint32_t& value) {
    (void)reg;
    (void)value;
    return Status::Timeout;
  }
  // The check of the driver's DIAG wire on a new board (host commands
  // diag_test and diag; docs/firmware/motor-driver.md, on-target check 10).
  // On: the driver reports a stall on every full step while the motor turns
  // in StealthChop, so its DIAG output goes high. configure() switches it
  // off again. Timeout: the driver did not answer.
  virtual Status setStallOutputTest(bool on) {
    (void)on;
    return Status::Timeout;
  }
  // The level of the DIAG wire now.
  virtual bool diagHigh() { return false; }
  // True while the hardware Stop button is pressed. The button opens the
  // enable line and the driver's motor supply, so the driver neither moves
  // nor answers until the button is released. Valid in every state, and
  // read on every pass. On the robot the module measures the motor supply
  // behind the button's contact, and while the driver is enabled it also
  // reads the enable line back. A 12 V supply that is off reads as pressed.
  bool stopButtonPressed() { return doStopButtonPressed(); }
  // Which reading made the last stopButtonPressed() true, as the fault
  // record's `why`: "supply_off" (no motor supply behind the button, which a
  // pressed button and a 12 V supply that is off both give) or
  // "enable_open" (the enable line read back open while driven, which only
  // the button gives). nullptr when it was false or the driver cannot tell.
  const char* stopCause() const { return doStopCause(); }
  // The motor supply at the driver behind the Stop button, in mV, as the
  // last stopButtonPressed() read it. -1: this driver cannot measure it.
  // The skipped-step test reports it beside the supply the motor model
  // assumes.
  virtual int32_t supplyMv() const { return -1; }
  // Why the last register access failed, as the driver_comm fault's `why`:
  // "no_answer" (no reply), "no_echo" (the robot's own request did not come
  // back on the serial line), "bad_reply" (a reply with a wrong checksum or
  // length), "wrong_chip" (IOIN VERSION is not the TMC2209's) or
  // "write_failed" (IFCNT did not count a write). nullptr after an access
  // that worked, or for a driver that cannot tell.
  const char* commProblem() const { return doCommProblem(); }

  // Fault reaction, steps 1 to 3: stop the pulses, disable the driver, set
  // the latch. Safe to call from any task and more than once.
  void faultReaction() {
    latch_.store(true);
    doForceStop();
    doDisable();
    enabled_.store(false);
  }
  bool latched() const { return latch_.load(); }
  void resetLatch() { latch_.store(false); }

 protected:
  virtual Status doConfigure(const DriverConfig& c) = 0;
  virtual Status doEnable() = 0;
  virtual void doDisable() = 0;
  virtual Status doSetSpeed(uint32_t mHz) = 0;
  virtual Status doSetAcceleration(uint32_t stepsPerS2) = 0;
  virtual Status doMove(int32_t steps) = 0;
  virtual Status doRun(bool forward) = 0;
  virtual void doStopMove() = 0;
  virtual void doForceStop() = 0;
  virtual bool doIsRunning() const = 0;
  virtual int32_t doPulsePosition() const = 0;
  virtual Status doReadStatus(DriverStatus& out) = 0;
  virtual bool doStopButtonPressed() = 0;
  virtual const char* doStopCause() const { return nullptr; }
  virtual const char* doCommProblem() const { return nullptr; }

 private:
  bool guard() const { return !latch_.load() && enabled_.load(); }
  Status refusal() const {
    return latch_.load() ? Status::Latched : Status::Refused;
  }
  std::atomic<bool> latch_{false};
  std::atomic<bool> enabled_{false};
};

// Sample status flags, field "f" of the `d` message.
constexpr uint16_t kFlagNotForFit = 1u
                                    << 0;  // within 1 degree after a reversal
constexpr uint16_t kFlagLate = 1u << 1;    // timestamp taken late
constexpr uint16_t kFlagBad = 1u << 2;     // bad load cell sample
constexpr uint16_t kFlagGap = 1u << 3;     // first sample after flash was busy
constexpr uint16_t kFlagUnpaired = 1u << 4;  // no encoder sample to pair with
// Sent to the host and not stored on the robot: taken in a state that waits
// for a command, where nothing uses the samples (Machine::samplesInUse).
constexpr uint16_t kFlagNotStored = 1u << 5;

// One load cell sample paired with a dial angle.
struct Sample {
  uint32_t seq;       // sequence number, one counter for all samples
  int64_t tUs;        // timestamp of the data-ready signal
  int32_t steps;      // pulse counter position
  int32_t angleMdeg;  // dial angle from the encoder, cumulative, 0.001 degree
  int32_t raw;        // load cell counts
  uint16_t flags;
};

// What the sample ring holds besides samples: the protocol lines the robot
// sent and received (docs/firmware-architecture.md, "What is saved besides
// samples"). The record format is in docs/firmware/sample-log.md.
enum class RecordKind : uint8_t {
  Sample = 1,
  LineStart = 2,  // first slot of a line
  LineMore = 3,   // a following slot of a line
};

// A line is at most one protocol line (256 bytes, firmware/README.md).
constexpr size_t kMaxLineBytes = 256;
// Source of a line the robot sent. A line from the host carries the number
// LinkSwitch::add gave its link, plus 1.
constexpr uint8_t kLineSent = 0;

struct Line {
  uint8_t source;
  int64_t tUs;
  uint16_t len;
  char text[kMaxLineBytes + 1];  // ends with a zero byte
};

struct Record {
  uint32_t number;  // record number of the first slot
  uint32_t slots;   // number of slots; the next record is number + slots
  RecordKind kind;  // Sample or LineStart
  Sample sample;    // when kind is Sample
  Line line;        // when kind is LineStart
};

// The sample ring: a write-ahead log of samples and protocol lines. On the
// robot it is FramLog, on the FRAM chip; the fallback without the chip, and
// the host build, keep the same ring in memory (SampleRing over a
// MemoryStore, safecracker/devices/sample_ring.h).
//
// Two kinds of number:
//  - Sequence numbers count samples only, with no gap. They link the ring,
//    the flash files and the host's resend requests.
//  - Record numbers count slots, from 1, and never repeat. A sample takes
//    one slot and a line 1 to 12. capacity() and unsavedCount() count slots.
// The ring never overwrites a record that is not saved: append() and
// appendLine() return Status::Full ("stop when full").
//
// Tasks: append() and appendLine() may be called from two tasks. The calls
// that read records and move the saved mark belong to one task.
// What the sample ring found and did when it was opened at start-up. Every
// flag is information for the stored event `ring`; none of them stops the
// ring from working.
struct RecoveryReport {
  bool formatted;         // no valid layout header: the ring was emptied
  bool otherLayout;       // a valid header of another version or size:
                          // open() refused and left the store as it was
  bool markLost;          // neither copy of the saved mark was valid
  bool tornRecord;        // an incomplete record at the head was cleared
  bool markAhead;         // the mark named records that are not there
  uint32_t clearedSlots;  // slots cleared after the newest complete record
  uint32_t records;       // slots held, oldest to newest
  uint32_t unsaved;       // slots not yet saved
};

class SampleLog {
 public:
  virtual ~SampleLog() = default;
  virtual const char* name() const = 0;
  // What the ring's opening at this start-up found.
  virtual RecoveryReport recovery() const = 0;
  virtual bool survivesPowerLoss() const = 0;
  virtual uint32_t capacity() const = 0;
  // Slots not yet saved to flash.
  virtual uint32_t unsavedCount() const = 0;
  // Status::Invalid: the sequence number is below nextSeq(), or a value does
  // not fit its field.
  virtual Status append(const Sample& s) = 0;
  virtual Status appendLine(uint8_t source, int64_t tUs, const char* text,
                            size_t len) = 0;
  virtual Status read(uint32_t seq, Sample& out) const = 0;
  // The sequence number the next sample must carry at least: one above the
  // newest sample in the ring, or 0 when it holds none. After a restart the
  // ring still holds samples, so the Sampler counts on from here.
  virtual uint32_t nextSeq() const = 0;
  // Oldest record number held and the next number to be written. The ring
  // is empty when they are equal.
  virtual uint32_t oldestNumber() const = 0;
  virtual uint32_t headNumber() const = 0;
  // Last record number saved.
  virtual uint32_t savedThrough() const = 0;
  // Reads the record whose first slot is `number`. Status::Invalid with
  // out.slots = 1 when that slot is not the start of a record (the middle
  // of a line whose start was overwritten): step on to the next slot.
  virtual Status readRecord(uint32_t number, Record& out) const = 0;
  // Up to `max` records from `first`; `count` is the number filled. Stops at
  // the head and before a record readRecord() does not return Ok for; when
  // that record is the first, out[0] and the status are readRecord()'s.
  virtual Status readRecords(uint32_t first, Record* out, size_t max,
                             size_t& count) = 0;
  // Identity of the ring's record numbering: another value after every
  // format and erase, when record numbers start again. Run storage keeps it
  // with the last record number it copied.
  virtual uint32_t ringId() const = 0;
  // Marks every slot up to and including record number `lastSlot` as saved.
  // Never moves the mark back. The status is that of the stored mark's write.
  virtual Status markSavedThrough(uint32_t lastSlot) = 0;
  // The same, up to and including the sample `lastSavedSeq`.
  virtual Status markSaved(uint32_t lastSavedSeq) = 0;
};

// Robot settings store (NVS through Preferences on the robot). Keys have at
// most 15 characters.
class SettingsStore {
 public:
  virtual ~SettingsStore() = default;
  virtual bool get(const char* key, int32_t& value) = 0;
  virtual Status put(const char* key, int32_t value) = 0;
  virtual Status remove(const char* key) = 0;
};

// One JSON Lines link to the host. `line` has no newline; the link adds it.
class HostLink {
 public:
  virtual ~HostLink() = default;
  virtual void writeLine(const char* line, size_t len) = 0;
  // Bytes that can be written now without a line being lost. A link that
  // writes straight to its port has no limit of its own.
  virtual size_t room() const { return SIZE_MAX; }
};

// The newest samples that were not stored (kFlagNotStored), kept so that a
// fault in a state that waits has the seconds before it (design, "The fault
// window as built"). On the robot it is an area of the FRAM chip beside the
// sample ring, so it survives a power cut; with the ring in RAM it is in
// RAM too. A crash recorder's rule: the memory of an event "must be locked
// to prevent any future overwriting of the data" (49 CFR 563.9), so a
// fault freezes it until its samples are in the run's file.
//
// Tasks: add() from the task that runs Sampler::service(); freeze() from
// any task; count(), read() and release() from the Storage task, which
// reads only while it is frozen, when add() writes nothing.
class FaultWindow {
 public:
  virtual ~FaultWindow() = default;
  virtual bool survivesPowerLoss() const = 0;
  // Samples it holds when full.
  virtual uint32_t capacity() const = 0;
  // Keeps `s` in place of the oldest when full. Status::Refused while
  // frozen; Status::Invalid when s.seq is not above every sample it held.
  virtual Status add(const Sample& s) = 0;
  // A fault: nothing is added until release(). Stored, so that a restart
  // finds it frozen. Does nothing when it holds no sample.
  virtual Status freeze() = 0;
  virtual bool frozen() const = 0;
  // Samples held, oldest first: index 0 to count() - 1.
  virtual uint32_t count() const = 0;
  virtual Status read(uint32_t index, Sample& out) const = 0;
  // One above the newest sample it ever held, 0 for none. The Sampler
  // counts on from here and from the ring, so no number repeats.
  virtual uint32_t nextSeq() const = 0;
  // The samples are in the run's file: it empties and takes samples again.
  virtual Status release() = 0;
};

// What the Target layer measures about the robot's own running, for the
// health record (design, "What is saved besides samples"). The counts run
// from start-up; the state machine reports their change between records.
struct SystemHealth {
  uint32_t minFreeBytes = 0;         // least internal memory that was free
  int8_t loadPercent[2] = {-1, -1};  // each core's load since the last read,
                                     // -1 when it is not known
  uint32_t linesDropped = 0;  // lines for the host that found their queue
                              // full
  uint32_t linkDrops = 0;     // connections to the host that the robot lost
};

class SystemMonitor {
 public:
  virtual ~SystemMonitor() = default;
  // Procedure task. The loads are measured from the read before.
  virtual void read(SystemHealth& out) = 0;
};

// Raw bytes to the host on the USB serial port. Improv packets share that
// port with the JSON Lines protocol ("Host communication").
class ByteSink {
 public:
  virtual ~ByteSink() = default;
  virtual void writeBytes(const uint8_t* data, size_t len) = 0;
};

// The longest network name and passphrase the Arduino core's station accepts
// (WiFi/src/STA.cpp: "SSID too long or missing!" above 32 characters,
// "passphrase too long!" above 64).
constexpr size_t kSsidMax = 32;
constexpr size_t kPassphraseMax = 64;

struct WifiNetwork {
  char ssid[kSsidMax + 1];
  int8_t rssi;   // dBm
  bool secured;  // needs a passphrase
};

// Wi-Fi station (the Arduino core's WiFi library on the robot). Station mode
// only: the robot never runs as an access point (F11).
class WifiStation {
 public:
  virtual ~WifiStation() = default;
  // Starts joining a network and returns at once. The station keeps trying
  // to rejoin it after a disconnect.
  virtual Status join(const char* ssid, const char* passphrase) = 0;
  // True once the network given to the last join() is joined and the robot
  // has an IP address.
  virtual bool online() = 0;
  // The robot's IPv4 address as text, at most 15 characters. False when
  // not online.
  virtual bool address(char* out, size_t size) = 0;
  // Starts a scan. A station that is still trying to join stops trying;
  // the caller calls join() again afterwards.
  virtual Status startScan() = 0;
  // Networks found by the last scan, or -1 while it runs.
  virtual int scanCount() = 0;
  virtual bool scanResult(int index, WifiNetwork& out) = 0;
};

// The network name and passphrase, kept in the firmware's own non-volatile
// storage. The Wi-Fi driver keeps its copy in memory only ("No flash access
// while the motor turns", item 6).
class CredentialStore {
 public:
  virtual ~CredentialStore() = default;
  // Buffers of kSsidMax + 1 and kPassphraseMax + 1 bytes.
  virtual bool load(char* ssid, char* passphrase) = 0;
  virtual Status save(const char* ssid, const char* passphrase) = 0;
  // Removes both. Status::Ok also when nothing was stored.
  virtual Status erase() = 0;
};

// The longest host name: one DNS label. "Host software MUST handle host
// names of up to 63 characters" (RFC 1123, 2.1), and Espressif's mDNS
// component has the same limit (mdns.h, MDNS_NAME_MAX_LEN 64 with its
// terminator).
constexpr size_t kHostNameMax = 63;
// The longest name a user may set: the Wi-Fi interface takes a host name of
// "Maximum length 32 bytes" (ESP-IDF, esp_netif_set_hostname). FluidNC, on
// the same chip family, has the same limit (NetSettings.cpp,
// MAX_HOSTNAME_LENGTH). A name the responder lengthens after a conflict may
// be longer, up to kHostNameMax.
constexpr size_t kHostNameSetMax = 32;

// The robot's host name in the firmware's own non-volatile storage.
class HostNameStore {
 public:
  virtual ~HostNameStore() = default;
  // A buffer of kHostNameMax + 1 bytes. False when no name is stored.
  virtual bool load(char* name) = 0;
  virtual Status save(const char* name) = 0;
};

// The mDNS responder (Espressif's mDNS component on the robot), as far as
// names go.
class NameResponder {
 public:
  virtual ~NameResponder() = default;
  // Announces the robot under this host name and service instance name.
  virtual Status setHostName(const char* name) = 0;
  // A host name the responder chose by itself after a name conflict, into a
  // buffer of kHostNameMax + 1 bytes. False when it chose none since the
  // last call.
  virtual bool takeRenamed(char* name) = 0;
};

}  // namespace safecracker
