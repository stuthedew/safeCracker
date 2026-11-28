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

#include <map>
#include <random>
#include <string>
#include <vector>

#include "SafecrackerCore.h"
#include "sc/ramlog.h"

namespace sim {

constexpr int32_t kStepsPerRev = 3200;  // 200 full steps x 16 microsteps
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
};

class SimClock : public sc::Clock {
 public:
  int64_t nowUs() const override { return now; }
  int64_t now = 0;
};

class NoLock : public sc::Lockable {
 public:
  void lock() override {
    ++depth;
    ++locks;
  }
  void unlock() override { --depth; }
  int depth = 0;
  int locks = 0;
};

class MemStore : public sc::SettingsStore {
 public:
  bool get(const char* key, int32_t& value) override {
    auto it = values.find(key);
    if (it == values.end()) return false;
    value = it->second;
    return true;
  }
  sc::Status put(const char* key, int32_t value) override {
    if (failWrites) return sc::Status::IoError;
    values[key] = value;
    return sc::Status::Ok;
  }
  sc::Status remove(const char* key) override {
    values.erase(key);
    return sc::Status::Ok;
  }
  std::map<std::string, int32_t> values;
  bool failWrites = false;
};

class CaptureLink : public sc::HostLink {
 public:
  void writeLine(const char* line, size_t len) override {
    lines.emplace_back(line, len);
  }
  std::vector<std::string> lines;
};

// Step pulse generator and driver. Trapezoidal speed profile.
class SimStepper : public sc::StepperDriver {
 public:
  void update(double dt) {
    if (!running_) return;
    const double a = accel_ * dt;
    if (mode_ == Mode::Stop) {
      if (fabs(v_) <= a) {
        v_ = 0;
        running_ = false;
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
      running_ = false;
    }
    pos_ = next;
  }
  double position() const { return pos_; }

  // Test controls
  sc::DriverStatus status{};
  sc::Status statusResult = sc::Status::Ok;
  sc::Status configureResult = sc::Status::Ok;
  bool stopButton = false;
  int configureCount = 0;
  sc::DriverConfig lastConfig{};

 protected:
  sc::Status doConfigure(const sc::DriverConfig& c) override {
    ++configureCount;
    lastConfig = c;
    if (configureResult == sc::Status::Ok) status.reset = false;
    return configureResult;
  }
  sc::Status doEnable() override { return sc::Status::Ok; }
  void doDisable() override {
    running_ = false;
    v_ = 0;
  }
  sc::Status doSetSpeed(uint32_t mHz) override {
    speed_ = mHz / 1000.0;
    return sc::Status::Ok;
  }
  sc::Status doSetAcceleration(uint32_t a) override {
    accel_ = a;
    return sc::Status::Ok;
  }
  sc::Status doMove(int32_t steps) override {
    if (steps == 0) return sc::Status::Ok;
    target_ = round(pos_) + steps;
    dir_ = steps > 0 ? 1 : -1;
    mode_ = Mode::Move;
    running_ = true;
    return sc::Status::Ok;
  }
  sc::Status doRun(bool forward) override {
    dir_ = forward ? 1 : -1;
    mode_ = Mode::Run;
    running_ = true;
    return sc::Status::Ok;
  }
  void doStopMove() override {
    if (running_) mode_ = Mode::Stop;
  }
  void doForceStop() override {
    running_ = false;
    v_ = 0;
  }
  bool doIsRunning() const override { return running_; }
  int32_t doPulsePosition() const override {
    return static_cast<int32_t>(lround(pos_));
  }
  sc::Status doReadStatus(sc::DriverStatus& out) override {
    out = status;
    return statusResult;
  }
  bool doStopButtonPressed() override { return stopButton; }

 private:
  enum class Mode : uint8_t { Move, Run, Stop };
  Mode mode_ = Mode::Move;
  bool running_ = false;
  double pos_ = 0, v_ = 0, target_ = 0, speed_ = 0, accel_ = 1000;
  int dir_ = 1;
};

class SimAngle : public sc::AngleSensor {
 public:
  const char* name() const override { return "SimAngle"; }
  uint32_t countsPerRev() const override { return kEncoderCounts; }
  sc::Status configure(int32_t) override { return sc::Status::Ok; }
  sc::Status read(uint16_t& counts) override {
    double turn = fmod(dialDeg, 360.0);
    if (turn < 0) turn += 360.0;
    counts = static_cast<uint16_t>(
        static_cast<uint32_t>(turn / 360.0 * kEncoderCounts) % kEncoderCounts);
    return readResult;
  }
  sc::Status selfTest() override {
    return magnetOk ? sc::Status::Ok : sc::Status::IoError;
  }
  double dialDeg = 0;
  sc::Status readResult = sc::Status::Ok;
  bool magnetOk = true;
};

class SimLoadCell : public sc::LoadCellAdc {
 public:
  const char* name() const override { return "SimLoadCell"; }
  sc::Status read(int32_t& counts) override {
    counts = value;
    return readResult;
  }
  sc::Status selfTest() override { return selfTestResult; }
  int32_t value = 0;
  sc::Status readResult = sc::Status::Ok;
  sc::Status selfTestResult = sc::Status::Ok;
};

// Sample log in RAM. `fail` makes every write fail, as a FRAM write that
// fails its check would.
class SimLog : public sc::RamLog {
 public:
  using sc::RamLog::RamLog;
  sc::Status append(const sc::Sample& sample) override {
    return fail ? sc::Status::IoError : sc::RamLog::append(sample);
  }
  bool fail = false;
};

// A Wi-Fi station that joins the networks in `networks` when the passphrase
// matches, `joinDelayUs` after join() is called.
class SimWifi : public sc::WifiStation {
 public:
  struct Network {
    std::string ssid;
    std::string passphrase;  // empty: an open network
    int8_t rssi;
  };
  explicit SimWifi(const sc::Clock& clock) : clock_(clock) {}

  sc::Status join(const char* ssid, const char* passphrase) override {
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
  sc::Status startScan() override {
    ++scans;
    if (!online()) readyUs_ = -1;  // a scan ends a join that is under way
    scanReadyUs_ = clock_.nowUs() + scanDelayUs;
    return scanResultStatus;
  }
  int scanCount() override {
    return clock_.nowUs() >= scanReadyUs_ ? static_cast<int>(networks.size())
                                          : -1;
  }
  bool scanResult(int index, sc::WifiNetwork& out) override {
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
  sc::Status joinResult = sc::Status::Ok;
  sc::Status scanResultStatus = sc::Status::Ok;

 private:
  const sc::Clock& clock_;
  int64_t readyUs_ = -1;
  int64_t scanReadyUs_ = 0;
};

class MemCredentials : public sc::CredentialStore {
 public:
  bool load(char* ssidOut, char* passphraseOut) override {
    if (ssid.empty()) return false;
    (void)snprintf(ssidOut, sc::kSsidMax + 1, "%s", ssid.c_str());
    (void)snprintf(passphraseOut, sc::kPassphraseMax + 1, "%s",
                   passphrase.c_str());
    return true;
  }
  sc::Status save(const char* ssidIn, const char* passphraseIn) override {
    if (saveResult == sc::Status::Ok) {
      ssid = ssidIn;
      passphrase = passphraseIn;
    }
    return saveResult;
  }
  std::string ssid;
  std::string passphrase;
  sc::Status saveResult = sc::Status::Ok;
};

class ByteCapture : public sc::ByteSink {
 public:
  void writeBytes(const uint8_t* data, size_t len) override {
    bytes.insert(bytes.end(), data, data + len);
  }
  std::vector<uint8_t> bytes;
};

// The whole robot on the host: Core, simulated HAL and simulated lock, on a
// simulated clock. step() advances 1 ms.
class World {
 public:
  explicit World(const LockParams& p = LockParams(),
                 sc::HostLink* link = nullptr)
      : lock(p),
        rng_(p.seed),
        log(logBuf_, kLogSamples),
        sampler(stepper, angle, log, spin),
        machine(sc::Machine::Deps{clock, stepper, angle, loadCell, log, store,
                                  links, sampler, flash},
                sc::MachineConfig{kStepsPerRev, "sim", true}) {
    (void)links.add(link != nullptr ? *link : capture);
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

  void step() {
    for (int i = 0; i < kEncoderPeriodUs / kPhysicsUs; ++i) {
      stepper.update(kPhysicsUs * 1e-6);
      physicsUs_ += kPhysicsUs;
      // The dial follows the motor unless the lock's torque stalls it. A
      // disabled motor holds no torque, so the drag left in the drive relaxes.
      if (!stepper.enabled()) {
        lastDir_ = 0;
      }
      const double motorDeg = stepper.position() * 360.0 / kStepsPerRev;
      const double want = motorDeg + dialOffsetDeg;
      const int dir =
          want > angle.dialDeg ? 1 : (want < angle.dialDeg ? -1 : lastDir_);
      const double torque = torqueMnm(want, dir);
      if (fabs(torque) <= lock.stallMnm) {
        angle.dialDeg = want;
        torque_ = torque;
        lastDir_ = dir;
      } else {
        // The motor keeps stepping against the stop and the dial stays.
        dialOffsetDeg = angle.dialDeg - motorDeg;
        torque_ = copysign(lock.stallMnm, torque);
      }
      if (physicsUs_ % kLoadCellPeriodUs == 0 && loadCellRuns) {
        std::normal_distribution<double> noise(0.0, lock.noiseMnm);
        loadCell.value =
            lock.tareCounts + static_cast<int32_t>(lround(
                                  (torque_ + noise(rng_)) * lock.countsPerMnm));
        lcPending_ = true;
        lcTimeUs_ = physicsUs_;
      }
    }
    clock.now = physicsUs_;
    if (encoderRuns) {
      uint16_t counts = 0;
      const sc::Status st = angle.read(counts);
      sampler.onEncoder(clock.now, st, counts);
    }
    if (lcPending_) {
      lcPending_ = false;
      int32_t raw = 0;
      const sc::Status st = loadCell.read(raw);
      sampler.onLoadCell(lcTimeUs_, st, raw, false);
    }
    sc::Sample s{};
    for (int i = 0; i < 4 && sampler.service(s); ++i) {
      machine.onSample(s);
    }
    machine.tick();
  }

  void runMs(int64_t ms) {
    for (int64_t i = 0; i < ms; ++i) step();
  }
  // Runs until the machine is in `s`, at most `maxMs`. Returns true if reached.
  bool runUntil(sc::State s, int64_t maxMs) {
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
  MemStore store;
  CaptureLink capture;
  sc::LinkSwitch links;
  SimStepper stepper;
  SimAngle angle;
  SimLoadCell loadCell;
  bool encoderRuns = true;   // false: the Encoder task is stuck
  bool loadCellRuns = true;  // false: the load cell gives no data
  double dialOffsetDeg = 0;

 private:
  static constexpr uint32_t kLogSamples = 8192;
  std::mt19937 rng_;
  sc::Sample logBuf_[kLogSamples];

 public:
  SimLog log;
  sc::Sampler sampler;
  sc::Machine machine;

 private:
  int64_t physicsUs_ = 0;
  int64_t lcTimeUs_ = 0;
  bool lcPending_ = false;
  double torque_ = 0;
  int lastDir_ = 0;
};

// Settings for the simulated lock above, so a simulator session or a test can
// start without typing them. They belong to the simulator and are not
// defaults of the robot.
inline void presetSettings(MemStore& store) {
  store.values = {
      {"lc_cnt_per_mnm", 17000}, {"lc_ref_tare", 123456},
      {"lc_tare_tol", 50000},    {"step_sign", 1},
      {"dial_sign", 1},          {"run_cur_ma", 900},
      {"hold_cur_ma", 450},      {"chopper", 0},
      {"torque_lim_unm", 60000}, {"ferr_lim_mdeg", 3400},
      {"feed_mnps", 1000},       {"reset_mrps", 1000},
      {"accel_sps2", 6400},      {"lc_bad_max", 3},
      {"lc_age_ms", 50},         {"enc_age_ms", 10},
      {"move_margin_ms", 2000},  {"resume_tol_mdeg", 500},
  };
}

}  // namespace sim
