// Simulation layer: host implementations of the HAL and a simulated lock
// (docs/firmware-architecture.md, "Software-in-the-loop simulator").
// The lock turns step pulses into a dial angle and a torque: free-running
// drag, a contact rise at each side of the contact region, noise, and an
// optional hard stop. Every number here is a simulator input, not a
// measurement of a real lock.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "SafecrackerCore.h"
#include "lock_model.h"
#include "mem_fs.h"
#include "safecracker/devices/sample_ring.h"
#include "safecracker/devices/sample_window.h"
#include "safecracker/devices/tmc2209.h"

namespace sim {

// A normal deviate with mean 0, the same on every platform: Marsaglia's
// polar method on the 32-bit Mersenne Twister, whose output the C++
// standard fixes. std::normal_distribution is not portable: libstdc++
// (Linux) returns the second value of each polar pair (random.tcc,
// `__ret = __y * __mult`) and libc++ (macOS) the first (normal_distribution.h,
// `__up = __u * __fp`), so the same seed gave the simulated lock other
// noise on a Mac.
inline double gaussian(std::mt19937& rng, double sigma) {
  // Each 32-bit draw is exact in a double.
  constexpr double kScale = 1.0 / 4294967296.0;  // 2^-32
  for (;;) {
    const double u = 2.0 * ((static_cast<double>(rng()) + 0.5) * kScale) - 1.0;
    const double v = 2.0 * ((static_cast<double>(rng()) + 0.5) * kScale) - 1.0;
    const double s = u * u + v * v;
    if (s < 1.0) {  // never 0: u and v are never 0
      return sigma * u * sqrt(-2.0 * log(s) / s);
    }
  }
}

constexpr int32_t kStepsPerRev = 3200;  // 200 full steps x 16 microsteps
// The BTT module's sense resistors (safecracker/board_nano_carrier.h).
constexpr int32_t kDriverSenseMilliohm = 110;
constexpr uint32_t kEncoderCounts = 4096;
constexpr int64_t kPhysicsUs = 250;
constexpr int64_t kEncoderPeriodUs = 1000;    // F4
constexpr int64_t kLoadCellPeriodUs = 12500;  // F3: 80 samples/s

struct LockParams {
  double leftContactDeg = 36.0;   // dial number 10 on a 100-graduation dial
  double rightContactDeg = 72.0;  // dial number 20
  double slopeMnmPerDeg = 0.55;   // contact rise
  double rampDeg = 6.0;      // length of the rise before the nose lifts out
  double dragMnm = 20.0;     // free-running torque
  double noiseMnm = 0.02;    // standard deviation of the torque noise
  double stallMnm = 400.0;   // torque at which the motor loses steps
  double hardStopDeg = NAN;  // absolute dial angle of a hard stop, or none
  double hardSlopeMnmPerDeg = 200.0;
  double countsPerMnm = 17000.0;
  int32_t tareCounts = 123456;
  uint32_t seed = 1;
  // Set: the wheel-pack model (lock_model.h) gives the torque instead of
  // the contact region and hard stop above, and its noiseMnm replaces
  // noiseMnm.
  std::optional<LockModelParams> wheelPack;
};

class SimClock : public safecracker::Clock {
 public:
  int64_t nowUs() const override { return now; }
  int64_t now = 0;
};

// Counts its locks. A second lock while held fails an assertion. The
// simulation has one thread, so a second lock is a lock by the holder, and
// on the robot the holder would wait for itself for ever: a FreeRTOS mutex
// is not recursive ("The xSemaphoreTakeRecursive() and
// xSemaphoreGiveRecursive() macros must not be used", semphr.h,
// xSemaphoreCreateMutex).
class NoLock : public safecracker::Lockable {
 public:
  void lock() override {
    SAFECRACKER_ASSERT(depth == 0);
    ++depth;
    ++locks;
  }
  void unlock() override { --depth; }
  int depth = 0;
  int locks = 0;
};

class MemStore : public safecracker::SettingsStore {
 public:
  bool get(const char* key, int32_t& value) override {
    auto it = values.find(key);
    if (it == values.end()) return false;
    value = it->second;
    return true;
  }
  safecracker::Status put(const char* key, int32_t value) override {
    if (failWrites) return safecracker::Status::IoError;
    values[key] = value;
    return safecracker::Status::Ok;
  }
  safecracker::Status remove(const char* key) override {
    values.erase(key);
    return safecracker::Status::Ok;
  }
  std::map<std::string, int32_t> values;
  bool failWrites = false;
};

// Wire log of the unit tests, for the protocol schema test
// (host/tests/schema_test.py). When the environment variable
// SAFECRACKER_WIRE_LOG_DIR names a folder, every line the firmware writes to
// a CaptureLink is added to <folder>/unit.wire with "< " before it, the
// notation of the simulator test's wire log. Lines the tests send are left
// out, because many of them are wrong on purpose. The file is opened to
// append and written one whole line at a time, so that test processes
// running side by side can share it.
inline FILE* unitWireLog() {
  struct Log {
    Log() {
      const char* dir = getenv("SAFECRACKER_WIRE_LOG_DIR");
      if (dir != nullptr && dir[0] != '\0') {
        file = fopen((std::string(dir) + "/unit.wire").c_str(), "a");
      }
      if (file != nullptr) {
        (void)setvbuf(file, nullptr, _IOLBF, 4096);
      }
    }
    ~Log() {
      if (file != nullptr) (void)fclose(file);
    }
    FILE* file = nullptr;
  };
  static Log log;
  return log.file;
}

class CaptureLink : public safecracker::HostLink {
 public:
  void writeLine(const char* line, size_t len) override {
    lines.emplace_back(line, len);
    const bool sample = len > 8 && strncmp(line, "{\"t\":\"d\"", 8) == 0;
    const bool skip = !wireLines || (sample && !wireSamples);
    if (FILE* wire = skip ? nullptr : unitWireLog()) {
      (void)fprintf(wire, "< %.*s\n", static_cast<int>(len), line);
    }
    if (roomBytes != SIZE_MAX) {
      const size_t cost = len + safecracker::kQueuedLineOverhead;
      roomBytes -= cost < roomBytes ? cost : roomBytes;
    }
  }
  size_t room() const override { return roomBytes; }
  std::vector<std::string> lines;
  // A test of a long run sets this to false to keep its sample lines out of
  // the wire log: the schema test checks every line of the log, about 1 ms
  // each, and a run through the Mapping sends 70,000 samples. Every other
  // line is still logged.
  bool wireSamples = true;
  // A test that feeds the firmware damaged stored data sets this to false
  // to keep every line out of the wire log: what the firmware then sends
  // need not fit the schema, and there are many lines.
  bool wireLines = true;
  // A test sets this to stand in for the robot's queue of lines: each line
  // takes its cost from it, and the test gives room back as the sending
  // task would.
  size_t roomBytes = SIZE_MAX;
};

// Step pulse generator and driver. Trapezoidal speed profile.
class SimStepper : public safecracker::StepperDriver {
 public:
  void update(double dt) {
    if (mode_ == Mode::AtRest) return;
    const double a = accel_ * dt;
    if (mode_ == Mode::Stop) {
      if (fabs(v_) <= a) {
        v_ = 0;
        mode_ = Mode::AtRest;
        return;
      }
      v_ -= copysign(a, v_);
    } else {
      double want = speed_ * dir_;
      if (mode_ == Mode::Move) {
        const double remaining = target_ - pos_;
        const double stopDist = v_ * v_ / (2 * accel_);
        if (fabs(remaining) <= stopDist + fabs(v_) * dt) want = 0;
      }
      if (v_ < want)
        v_ = fmin(v_ + a, want);
      else if (v_ > want)
        v_ = fmax(v_ - a, want);
    }
    double next = pos_ + v_ * dt;
    if (mode_ == Mode::Move &&
        ((dir_ > 0 && next >= target_) || (dir_ < 0 && next <= target_) ||
         (v_ == 0 && fabs(target_ - pos_) < 1.0))) {
      next = target_;
      v_ = 0;
      mode_ = Mode::AtRest;
    }
    pos_ = next;
  }
  double position() const { return pos_; }
  double velocitySps() const { return v_; }         // steps/s, signed
  void setPosition(double steps) { pos_ = steps; }  // for a test
  // The motor supply behind the Stop button, as the driver module reads it.
  int32_t supplyMvValue = 11500;
  int32_t supplyMv() const override { return supplyMvValue; }
  double speedSps() const { return speed_; }  // commanded, steps/s
  double accelSps2() const { return accel_; }

  // The hardware Stop button: a latching button that opens the enable line
  // and the driver's motor supply. Without that supply the driver does not
  // answer, and it comes back with its registers at their reset values.
  void pressStopButton() {
    stopButton_ = true;
    mode_ = Mode::AtRest;  // the motor has no supply
    v_ = 0;
  }
  void releaseStopButton() {
    status.reset = status.reset || stopButton_;
    stopButton_ = false;
  }

  // Test controls
  safecracker::DriverStatus status{};
  safecracker::Status statusResult = safecracker::Status::Ok;
  // What commProblem() names while statusResult is not Ok.
  const char* commProblemCode = nullptr;
  safecracker::Status configureResult = safecracker::Status::Ok;
  // The step pulse generator: did it start, does it take a speed, a move.
  safecracker::Status enableResult = safecracker::Status::Ok;
  safecracker::Status speedResult = safecracker::Status::Ok;
  safecracker::Status moveResult = safecracker::Status::Ok;
  int configureCount = 0;
  safecracker::DriverConfig lastConfig{};

  // The host's register read (command driver_reg). The simulated driver
  // knows its version in IOIN, bits 31 to 24 (0x21, TMC2209 datasheet), and
  // whether the motor stands still (DRV_STATUS bit 31, stst). A test can
  // give any other readable register a value; the rest read 0.
  std::map<uint8_t, uint32_t> registers{{0x06, 0x21000000u}};
  safecracker::Status readDriverRegister(uint8_t reg,
                                         uint32_t& value) override {
    if (stopButton_) return safecracker::Status::Timeout;
    if (!safecracker::Tmc2209::readable(reg)) {
      return safecracker::Status::Invalid;
    }
    const auto it = registers.find(reg);
    value = it == registers.end() ? 0 : it->second;
    if (reg == 0x6F && mode_ == Mode::AtRest) value |= 0x80000000u;
    return safecracker::Status::Ok;
  }

  // The DIAG wire check (commands diag_test and diag). With the stall
  // output test on, the simulated driver holds DIAG high while its motor
  // turns in StealthChop. diagWired false is a board whose A2 is not on the
  // driver's DIAG output: the wire then never goes high.
  bool diagWired = true;
  safecracker::Status setStallOutputTest(bool on) override {
    if (stopButton_) return safecracker::Status::Timeout;
    stallTest_ = on;
    return safecracker::Status::Ok;
  }
  bool diagHigh() override {
    return diagWired && stallTest_ && mode_ != Mode::AtRest && !stopButton_ &&
           lastConfig.chopper == 0;
  }

  // The TMC2209's values with nothing programmed into its OTP memory
  // (docs/firmware/motor-driver.md). Not Ok: the chip has not been read.
  safecracker::Status defaultsResult = safecracker::Status::Ok;
  safecracker::ChopperDefaults defaults{3, 2, 5, 0};
  safecracker::Status chopperDefaults(
      safecracker::ChopperDefaults& out) override {
    if (defaultsResult == safecracker::Status::Ok) out = defaults;
    return defaultsResult;
  }

 protected:
  safecracker::Status doConfigure(const safecracker::DriverConfig& c) override {
    if (stopButton_) return safecracker::Status::Timeout;
    ++configureCount;
    lastConfig = c;
    stallTest_ = false;  // TCOOLTHRS and SGTHRS are written 0
    if (configureResult == safecracker::Status::Ok) status.reset = false;
    return configureResult;
  }
  safecracker::Status doEnable() override { return enableResult; }
  void doDisable() override {
    mode_ = Mode::AtRest;
    v_ = 0;
  }
  safecracker::Status doSetSpeed(uint32_t mHz) override {
    if (speedResult != safecracker::Status::Ok) return speedResult;
    speed_ = mHz / 1000.0;
    return safecracker::Status::Ok;
  }
  safecracker::Status doSetAcceleration(uint32_t a) override {
    accel_ = a;
    return safecracker::Status::Ok;
  }
  safecracker::Status doMove(int32_t steps) override {
    if (moveResult != safecracker::Status::Ok) return moveResult;
    if (steps == 0) return safecracker::Status::Ok;
    target_ = round(pos_) + steps;
    dir_ = steps > 0 ? 1 : -1;
    mode_ = Mode::Move;
    return safecracker::Status::Ok;
  }
  safecracker::Status doRun(bool forward) override {
    dir_ = forward ? 1 : -1;
    mode_ = Mode::Run;
    return safecracker::Status::Ok;
  }
  void doStopMove() override {
    if (mode_ != Mode::AtRest) mode_ = Mode::Stop;
  }
  void doForceStop() override {
    mode_ = Mode::AtRest;
    v_ = 0;
  }
  bool doIsRunning() const override { return mode_ != Mode::AtRest; }
  int32_t doPulsePosition() const override {
    return static_cast<int32_t>(lround(pos_));
  }
  safecracker::Status doReadStatus(safecracker::DriverStatus& out) override {
    if (stopButton_) return safecracker::Status::Timeout;
    out = status;
    return statusResult;
  }
  bool doStopButtonPressed() override { return stopButton_; }
  const char* doStopCause() const override {
    return stopButton_ ? "supply_off" : nullptr;
  }
  const char* doCommProblem() const override {
    return statusResult == safecracker::Status::Ok ? nullptr : commProblemCode;
  }

 private:
  enum class Mode : uint8_t { AtRest, Move, Run, Stop };
  Mode mode_ = Mode::AtRest;
  bool stallTest_ = false;
  bool stopButton_ = false;
  double pos_ = 0, v_ = 0, target_ = 0, speed_ = 0, accel_ = 1000;
  int dir_ = 1;
};

class SimAngle : public safecracker::AngleSensor {
 public:
  const char* name() const override { return "SimAngle"; }
  uint32_t countsPerRev() const override { return kEncoderCounts; }
  safecracker::Status configure(int32_t) override {
    return safecracker::Status::Ok;
  }
  safecracker::Status read(uint16_t& counts) override {
    double turn = fmod(dialDeg, 360.0);
    if (turn < 0) turn += 360.0;
    counts = static_cast<uint16_t>(
        static_cast<uint32_t>(turn / 360.0 * kEncoderCounts) % kEncoderCounts);
    return readResult;
  }
  safecracker::Status selfTest() override {
    return magnetOk ? safecracker::Status::Ok : safecracker::Status::IoError;
  }
  const char* problem() const override { return problemCode; }
  double dialDeg = 0;
  const char* problemCode = nullptr;  // what problem() reports
  safecracker::Status readResult = safecracker::Status::Ok;
  bool magnetOk = true;
};

class SimLoadCell : public safecracker::LoadCellAdc {
 public:
  const char* name() const override { return "SimLoadCell"; }
  safecracker::Status read(int32_t& counts) override {
    counts = stuck ? stuckValue : value;
    return readResult;
  }
  safecracker::Status selfTest() override { return selfTestResult; }
  int32_t value = 0;
  // A chip whose output stays at one value, such as the saturated 7FFFFFh
  // of a load cell wire that is off.
  bool stuck = false;
  int32_t stuckValue = 0;
  safecracker::Status readResult = safecracker::Status::Ok;
  safecracker::Status selfTestResult = safecracker::Status::Ok;
};

// The sample ring in memory, as the robot keeps it when no FRAM chip
// answers. `fail` makes every write fail, as a FRAM write that fails its
// check would.
class SimLogStore {
 protected:
  SimLogStore(uint8_t* buffer, uint32_t size) : memory_(buffer, size) {}
  safecracker::MemoryStore memory_;
};
class SimLog : private SimLogStore, public safecracker::SampleRing {
 public:
  SimLog(uint8_t* buffer, uint32_t size, safecracker::Lockable& writeLock)
      : SimLogStore(buffer, size),
        safecracker::SampleRing(memory_, writeLock, "ram", false, newId) {}
  // A blank ring gets an id that no ring before it had, as the robot's
  // gets one from the chip's random number generator (target_fram.h). A
  // count keeps the simulator's runs repeatable.
  static uint32_t newId() {
    static uint32_t next = 0x51D00000;
    return ++next;
  }
  safecracker::Status append(const safecracker::Sample& sample) override {
    return fail ? safecracker::Status::IoError
                : safecracker::SampleRing::append(sample);
  }
  safecracker::Status markSavedThrough(uint32_t lastSlot) override {
    return failMark ? safecracker::Status::IoError
                    : safecracker::SampleRing::markSavedThrough(lastSlot);
  }
  bool fail = false;
  bool failMark = false;  // the write of the saved mark fails its check
};

// A Wi-Fi station that joins the networks in `networks` when the passphrase
// matches, `joinDelayUs` after join() is called.
class SimWifi : public safecracker::WifiStation {
 public:
  struct Network {
    std::string ssid;
    std::string passphrase;  // empty: an open network
    int8_t rssi;
  };
  explicit SimWifi(const safecracker::Clock& clock) : clock_(clock) {}

  safecracker::Status join(const char* ssid, const char* passphrase) override {
    ++joins;
    joinedSsid = ssid;
    readyUs_ = -1;
    for (const Network& n : networks) {
      if (n.ssid == ssid && n.passphrase == passphrase) {
        readyUs_ = clock_.nowUs() + joinDelayUs;
      }
    }
    return joinResult;
  }
  bool online() override { return readyUs_ >= 0 && clock_.nowUs() >= readyUs_; }
  bool address(char* out, size_t size) override {
    if (!online()) return false;
    (void)snprintf(out, size, "%s", ip.c_str());
    return true;
  }
  safecracker::Status startScan() override {
    ++scans;
    if (!online()) readyUs_ = -1;  // a scan ends a join that is under way
    scanReadyUs_ = clock_.nowUs() + scanDelayUs;
    return scanResultStatus;
  }
  int scanCount() override {
    return clock_.nowUs() >= scanReadyUs_ ? static_cast<int>(networks.size())
                                          : -1;
  }
  bool scanResult(int index, safecracker::WifiNetwork& out) override {
    if (index < 0 || index >= static_cast<int>(networks.size())) return false;
    const Network& n = networks[static_cast<size_t>(index)];
    (void)snprintf(out.ssid, sizeof(out.ssid), "%s", n.ssid.c_str());
    out.rssi = n.rssi;
    out.secured = !n.passphrase.empty();
    return true;
  }

  std::vector<Network> networks = {{"SimNet", "simulator", -52},
                                   {"SimNet", "simulator", -71},
                                   {"OpenNet", "", -60}};
  std::string ip = "127.0.0.1";
  std::string joinedSsid;
  int joins = 0;
  int scans = 0;
  int64_t joinDelayUs = 2000000;
  int64_t scanDelayUs = 1500000;
  safecracker::Status joinResult = safecracker::Status::Ok;
  safecracker::Status scanResultStatus = safecracker::Status::Ok;

 private:
  const safecracker::Clock& clock_;
  int64_t readyUs_ = -1;
  int64_t scanReadyUs_ = 0;
};

class MemCredentials : public safecracker::CredentialStore {
 public:
  bool load(char* ssidOut, char* passphraseOut) override {
    if (ssid.empty()) return false;
    (void)snprintf(ssidOut, safecracker::kSsidMax + 1, "%s", ssid.c_str());
    (void)snprintf(passphraseOut, safecracker::kPassphraseMax + 1, "%s",
                   passphrase.c_str());
    return true;
  }
  safecracker::Status save(const char* ssidIn,
                           const char* passphraseIn) override {
    if (saveResult == safecracker::Status::Ok) {
      ssid = ssidIn;
      passphrase = passphraseIn;
    }
    return saveResult;
  }
  safecracker::Status erase() override {
    ssid.clear();
    passphrase.clear();
    return safecracker::Status::Ok;
  }
  std::string ssid;
  std::string passphrase;
  safecracker::Status saveResult = safecracker::Status::Ok;
};

// The stored host name and the mDNS responder, in memory. `renamed` is a
// name the simulated responder chose after a conflict; the test sets it.
class MemNames : public safecracker::HostNameStore,
                 public safecracker::NameResponder {
 public:
  bool load(char* name) override {
    if (stored.empty()) return false;
    (void)snprintf(name, safecracker::kHostNameMax + 1, "%s", stored.c_str());
    return true;
  }
  safecracker::Status save(const char* name) override {
    ++saves;
    if (saveResult == safecracker::Status::Ok) stored = name;
    return saveResult;
  }
  safecracker::Status setHostName(const char* name) override {
    announced = name;
    return safecracker::Status::Ok;
  }
  bool takeRenamed(char* name) override {
    if (renamed.empty()) return false;
    (void)snprintf(name, safecracker::kHostNameMax + 1, "%s", renamed.c_str());
    renamed.clear();
    return true;
  }
  std::string stored;
  std::string announced;
  std::string renamed;
  int saves = 0;
  safecracker::Status saveResult = safecracker::Status::Ok;
};

class ByteCapture : public safecracker::ByteSink {
 public:
  void writeBytes(const uint8_t* data, size_t len) override {
    bytes.insert(bytes.end(), data, data + len);
  }
  std::vector<uint8_t> bytes;
};

// The whole robot on the host: Core, simulated HAL and simulated lock, on a
// simulated clock. step() advances 1 ms.
// The robot's own measurements for the health record, as a test sets them.
// The loads are not known until the second read, as on the robot.
class Monitor : public safecracker::SystemMonitor {
 public:
  void read(safecracker::SystemHealth& out) override {
    out = now;
    if (reads++ == 0) {
      out.loadPercent[0] = -1;
      out.loadPercent[1] = -1;
    }
  }
  safecracker::SystemHealth now{180000, {12, 30}, 0, 0};
  uint32_t reads = 0;
};

class World {
 public:
  // `before`: this world is the same robot after a restart. Flash, the
  // stored settings, the dial and the lock are as `before` left them, and
  // the clock starts again at 0. With `ringKept` the sample ring is as it
  // was too, as FRAM keeps it through a power cut; without it the ring is
  // blank, as a ring in PSRAM is after one.
  explicit World(const LockParams& p = LockParams(),
                 safecracker::HostLink* link = nullptr,
                 const World* before = nullptr, bool ringKept = true)
      : lock(p),
        rng_(p.seed),
        log(logBuf_, sizeof(logBuf_), logLock),
        sampler(stepper, angleSource, log, spin),
        machine(
            safecracker::Machine::Deps{clock, stepper, angleSource, loadCell,
                                       log, store, links, sampler, flash,
                                       storage},
            safecracker::MachineConfig{
                kStepsPerRev, "sim", true, safecracker::kMotor17Hs19OnTmc2209,
                safecracker::tmc2209::maxRunCurrentMa(kDriverSenseMilliohm)}) {
    (void)links.add(link != nullptr ? *link : capture);
    machine.setSystemMonitor(&monitor);
    if (before != nullptr) {
      store.values = before->store.values;
      fs.files = before->fs.files;
      angle.dialDeg = before->angle.dialDeg;
      dialOffsetDeg = before->angle.dialDeg;  // the step count starts at 0
      if (ringKept) {
        memcpy(logBuf_, before->logBuf_, sizeof(logBuf_));
        memcpy(windowBuf_.data(), before->windowBuf_.data(), windowBuf_.size());
      }
    }
    safecracker::RecoveryReport report{};
    (void)log.open(report);  // a blank store: the ring is formatted
    (void)window.open();
    machine.setFaultWindow(&window);
    runStore.setFaultWindow(&window);
    storage.attach(runStore, checkpoints);
    storage.setFileSystemState(safecracker::FileSystemState::Ready);
    if (p.wheelPack) wheelPack.emplace(*p.wheelPack);
    if (before != nullptr && before->wheelPack) wheelPack = before->wheelPack;
  }

  // Torque the lock puts on the dial at `deg` while it turns in `dir`.
  double torqueMnm(double deg, int dir) const {
    double turn = fmod(deg, 360.0);
    if (turn < 0) turn += 360.0;
    double t = lock.dragMnm * dir;
    const double pastRight = turn - lock.rightContactDeg;
    const double pastLeft = lock.leftContactDeg - turn;
    if (dir > 0 && pastRight >= 0 && pastRight <= lock.rampDeg) {
      t += lock.slopeMnmPerDeg * pastRight;
    } else if (dir < 0 && pastLeft >= 0 && pastLeft <= lock.rampDeg) {
      t -= lock.slopeMnmPerDeg * pastLeft;
    }
    if (!isnan(lock.hardStopDeg) && deg > lock.hardStopDeg) {
      t += lock.hardSlopeMnmPerDeg * (deg - lock.hardStopDeg);
    }
    return t;
  }

  // The samples the Sampler has finished go to the state machine, as the
  // robot's sample queue carries them.
  void deliverSamples() {
    safecracker::Sample s{};
    for (int i = 0; i < 4 && sampler.service(s); ++i) {
      if (samplesToLose > 0) {
        --samplesToLose;  // as the robot's sample queue loses one when full
        continue;
      }
      machine.onSample(s);
    }
  }

  void step() {
    for (int i = 0; i < kEncoderPeriodUs / kPhysicsUs; ++i) {
      stepper.update(kPhysicsUs * 1e-6);
      physicsUs_ += kPhysicsUs;
      // The dial follows the motor unless the lock's torque stalls it. A
      // disabled motor holds no torque, so the drag left in the drive relaxes.
      if (!stepper.enabled()) {
        lastDir_ = 0;
        if (wheelPack) wheelPack->relax();
      }
      const double motorDeg = stepper.position() * 360.0 / kStepsPerRev;
      const double want = motorDeg + dialOffsetDeg;
      const int dir =
          want > angle.dialDeg ? 1 : (want < angle.dialDeg ? -1 : lastDir_);
      const double torque =
          wheelPack ? wheelPack->peekTorque(want) : torqueMnm(want, dir);
      const double stallMnm = stallLimitMnm();
      if (fabs(torque) <= stallMnm) {
        angle.dialDeg = want;
        if (wheelPack) (void)wheelPack->turnTo(want);
        torque_ = torque;
        lastDir_ = dir;
      } else {
        // The motor keeps stepping against the stop and the dial stays.
        dialOffsetDeg = angle.dialDeg - motorDeg;
        torque_ = copysign(stallMnm, torque);
      }
      if (physicsUs_ % kLoadCellPeriodUs == 0 && loadCellRuns) {
        const double noise = gaussian(
            rng_, wheelPack ? wheelPack->params().noiseMnm : lock.noiseMnm);
        loadCell.value =
            lock.tareCounts +
            static_cast<int32_t>(lround((torque_ + noise) * lock.countsPerMnm));
        lcPending_ = true;
        lcTimeUs_ = physicsUs_;
      }
    }
    clock.now = physicsUs_;
    if (encoderRuns) {
      uint16_t counts = 0;
      const safecracker::Status st = angleSource.read(counts);
      sampler.onEncoder(clock.now, st, counts);
    }
    if (lcPending_) {
      lcPending_ = false;
      int32_t raw = 0;
      const safecracker::Status st = loadCell.read(raw);
      sampler.onLoadCell(lcTimeUs_, st, raw, false);
    }
    deliverSamples();
    machine.tick();
    // The Storage task: it runs the job that waits.
    if (storageRuns) {
      (void)storage.work();
    }
  }

  // The torque above which the motor cannot turn the dial now, mN.m.
  double stallLimitMnm() const {
    if (!motor) return lock.stallMnm;
    const double rps = fabs(stepper.velocitySps()) / kStepsPerRev;
    const double mnm = static_cast<double>(safecracker::torqueAtSpeedUnm(
                           *motor, stepper.lastConfig.runCurrentMa,
                           static_cast<int32_t>(rps * 1000.0))) /
                       1000.0;
    return mnm < lock.stallMnm ? mnm : lock.stallMnm;
  }

  void runMs(int64_t ms) {
    for (int64_t i = 0; i < ms; ++i) step();
  }
  // Runs until the machine is in `s`, at most `maxMs`. Returns true if reached.
  bool runUntil(safecracker::State s, int64_t maxMs) {
    for (int64_t i = 0; i < maxMs; ++i) {
      if (machine.state() == s) return true;
      step();
    }
    return machine.state() == s;
  }
  void send(const std::string& line, size_t link = 0) {
    machine.handleLine(line.c_str(), line.size(), link);
  }

  LockParams lock;
  SimClock clock;
  NoLock spin;
  NoLock flash;
  NoLock logLock;
  MemStore store;
  CaptureLink capture;
  safecracker::LinkSwitch links;
  SimStepper stepper;
  SimAngle angle;
  // What the firmware reads: `angle`, or the step count when the setting
  // angle_src is 1 at begin().
  safecracker::StepAngle stepAngle{stepper, kStepsPerRev};
  safecracker::AngleSource angleSource{angle, stepAngle};
  SimLoadCell loadCell;
  std::optional<LockModel> wheelPack;  // set from LockParams::wheelPack
  // The simulated motor's torque against speed (motor_model.h), at the run
  // current the driver was given. Set: the dial stays back whenever the
  // lock's torque is above what the motor gives at its speed, so the motor
  // skips steps at speed as a real one does. Unset: only lock.stallMnm.
  std::optional<safecracker::MotorModel> motor;
  bool encoderRuns = true;   // false: the Encoder task is stuck
  bool loadCellRuns = true;  // false: the load cell gives no data
  double dialOffsetDeg = 0;

 private:
  // The robot's 256 KB FRAM chip: the ring's part, 5,038 slots, and the
  // fault window's part (sample_window.h, kFramRingBytes).
  static constexpr uint32_t kLogBytes = safecracker::kFramRingBytes;
  std::mt19937 rng_;
  uint8_t logBuf_[kLogBytes] = {};
  std::vector<uint8_t> windowBuf_ =
      std::vector<uint8_t>(safecracker::kFramWindowBytes);
  safecracker::MemoryStore windowStore_{windowBuf_.data(),
                                        safecracker::kFramWindowBytes};
  // The run store's stage buffer, at the robot's size (kStageBytes in
  // target_run_store.h).
  std::vector<uint8_t> stage_ = std::vector<uint8_t>(size_t{256} * 1024);

 public:
  SimLog log;
  // The fault window, on the FRAM chip beside the ring.
  safecracker::SampleWindow window{windowStore_, logLock, true};
  // Run storage: the flash file system in memory, the checkpoint copies as
  // two of its files, the run files, and the Storage task's logic. step()
  // runs the job that waits, as the robot's Storage task does; `storageRuns`
  // false holds the job back. A test that needs a robot whose file system
  // did not mount calls storage.setFileSystemState() before
  // machine.begin().
  Power flashPower;
  MemFs fs{flashPower};
  safecracker::FileCheckpointStore checkpointStore{fs};
  safecracker::Checkpoints checkpoints{checkpointStore, flash, stepper};
  safecracker::RunStore runStore{
      safecracker::RunStore::Deps{fs, log, checkpoints, flash, stepper},
      stage_.data(), stage_.size()};
  safecracker::Storage storage{safecracker::Storage::Deps{fs, flash}};
  bool storageRuns = true;
  safecracker::Sampler sampler;
  Monitor monitor;
  // Samples the state machine does not get: numbered, and lost on the way.
  uint32_t samplesToLose = 0;
  safecracker::Machine machine;

 private:
  int64_t physicsUs_ = 0;
  int64_t lcTimeUs_ = 0;
  bool lcPending_ = false;
  double torque_ = 0;
  int lastDir_ = 0;
};

// Settings for the simulated lock above, so a simulator session or a test can
// start without typing them. They belong to the simulator and are not
// defaults of the robot. With the wheel-pack model the torque limit is
// 0.3 N.m: the model's running torque is 0.15 N.m with every wheel carried
// (lock_model.h: 30 for the dial and 40 a wheel), and the design document's
// R11 starts the limit "at 2x measured running torque".
inline void presetSettings(MemStore& store, bool wheelPack = false) {
  store.values = {
      {"lc_cnt_per_mnm", 17000}, {"lc_ref_tare", 123456},
      {"lc_tare_tol", 50000},    {"step_sign", 1},
      {"dial_sign", 1},          {"run_cur_ma", 900},
      {"hold_cur_ma", 450},      {"chopper", 0},
      {"torque_lim_unm", 60000}, {"ferr_lim_mdeg", 3400},
      {"lc_bad_max", 3},         {"lc_age_ms", 50},
      {"enc_age_ms", 10},        {"move_margin_ms", 2000},
      {"resume_tol_mdeg", 500},
  };
  if (wheelPack) {
    store.values["torque_lim_unm"] = 300000;
  }
}

}  // namespace sim
