// Sampling and the time-critical fault checks. The Encoder task calls
// onEncoder() every 1 ms and the Load cell task calls onLoadCell() for every
// load cell sample; on the host the simulator calls both in time order.
// Design: docs/firmware-architecture.md, "Motion and sampling timing" and
// "Fault reaction". Integer arithmetic only.
//
// Three tasks use one Sampler: the Encoder task, the Load cell task and the
// Procedure task. What more than one of them touches is either an atomic of
// one machine word or is read and written under the lock, which is a
// spinlock critical section on the robot (design, "Tasks and cores": "Data
// shared between tasks sits in a short spinlock critical section"). The two
// timestamps the tasks check each other with are 64 bits wide. The robot's
// processor stores them in two steps, and the Encoder task can interrupt the
// Load cell task between the two, so they are under the lock.
#pragma once
#include <stdint.h>

#include <atomic>

#include "safecracker/faults.h"
#include "safecracker/hal.h"

namespace safecracker {

// Limits in the units the checks use. Written only while the driver is
// disabled; the sensor tasks use them only while it is enabled, and for
// pairing under the lock.
struct SamplerLimits {
  int32_t refTare;            // counts
  int32_t torqueLimitCounts;  // distance from refTare, either direction
  int32_t ferrLimitMdeg;
  // The limit at rest, 0: none, and ferrLimitMdeg applies at every speed.
  // Set, the limit is a straight line from it at rest to ferrLimitMdeg at
  // maxSpeedMHz (ferrLimitAt).
  int32_t ferrMinMdeg;
  int64_t maxSpeedMHz;  // step rate at the maximum dial speed, 0.001 Hz
  int32_t stepSign;     // +1 or -1
  int32_t stepsPerRev;
  // Angle travel after a reversal before samples count again: kReversalMdeg,
  // plus the play when the angle is the step count.
  int32_t reversalMdeg;
  int32_t lcBadMax;
  int64_t lcAgeUs;
  int64_t encAgeUs;
  int64_t lcLatencyUs;
  int64_t encLatencyUs;
};

// The following error limit at a step rate of `speedMHz` (0.001 Hz, either
// sign). Without a limit at rest it is lim.ferrLimitMdeg. With one it is
// LinuxCNC's ramp of error trip points ("If MIN_FERROR is smaller than
// FERROR, the two produce a ramp of error trip points", LinuxCNC INI
// configuration), drawn as a straight line from the limit at rest to
// ferrLimitMdeg at the maximum dial speed, and ferrLimitMdeg above it.
// LinuxCNC's own line starts at 0 and is floored at MIN_FERROR; here the
// error has a part that does not depend on speed (the encoder's
// nonlinearity and the drive's windup and play), so the line starts at the
// limit at rest (docs/firmware-architecture.md, "Following error").
int32_t ferrLimitAt(const SamplerLimits& lim, int64_t speedMHz);

// Samples within this encoder travel after a reversal are marked as not for
// fitting (one-load-cell review, 26 Nov).
constexpr int32_t kReversalMdeg = 1000;

class Sampler {
 public:
  Sampler(StepperDriver& stepper, AngleSensor& angle, SampleLog& log,
          Lockable& lock);

  void setFaultSink(FaultSink* sink) { sink_ = sink; }
  void configure(const SamplerLimits& limits);
  // Sets the reference for the following error. Call at standstill, after
  // the driver is enabled.
  void syncFollowing();
  // The next samples are marked not-for-fitting until the encoder has moved
  // kReversalMdeg.
  void markReversal();
  // While flash is busy the sensor tasks are suspended: the missed-sample
  // checks pause and the next sample is marked as following a gap.
  void setFlashBusy(bool busy);
  // Whether the samples are stored. Off: a sample is checked against the
  // limits, paired with its angle and returned by service() as before, it
  // carries kFlagNotStored, and it does not go to the log. The state
  // machine switches it (Machine::samplesInUse). On until it is switched.
  void setStoring(bool storing) { storing_.store(storing); }
  // Samples not stored since start-up.
  uint32_t notStored() const { return notStored_.load(); }
  // Where the samples that are not stored are kept for a fault (FaultWindow
  // in hal.h). Without one they are only sent. Call before the sensor tasks
  // start.
  void setFaultWindow(FaultWindow* window) { window_ = window; }
  // A fault: the fault window keeps what it holds until its samples are in
  // the run's file. Any task.
  void freezeWindow();

  // Encoder task. `st` is the status of the read.
  void onEncoder(int64_t tUs, Status st, uint16_t counts);
  // Load cell task. `late` marks a timestamp that was taken late.
  void onLoadCell(int64_t tUs, Status st, int32_t raw, bool late);
  // Load cell task, after onLoadCell(): pairs the waiting sample with a dial
  // angle once the encoder sample after it exists, writes it to the log
  // unless it is marked as not stored, and returns it. Returns false while
  // nothing is ready.
  bool service(Sample& out);

  int32_t angleMdeg() const { return angleMdeg_.load(); }
  // The encoder's own reading at its last good read, 0 to countsPerRev() - 1.
  // A checkpoint stores it, because the cumulative angle starts again at
  // every start-up and this reading does not (docs/firmware/run-storage.md).
  uint16_t encCounts() const { return encCounts_.load(); }
  int32_t lastRaw() const { return lastRaw_.load(); }
  int32_t followingErrorMdeg() const { return ferrMdeg_.load(); }
  uint32_t nextSeq() const { return seq_.load(); }
  // The cause given with the last raise of `f` (the fault record's `why`),
  // or nullptr.
  const char* why(Fault f) const {
    SAFECRACKER_ASSERT(f < Fault::Count);
    return why_[static_cast<uint8_t>(f)].load();
  }
  // The kind of the newest bad load cell sample ("overrun", "saturated",
  // "dout_low", "no_excitation"), or nullptr before the first one.
  const char* lcBadWhy() const { return lcBadWhy_.load(); }
  // The sequence number of the first sample. Call once at initialization,
  // with the log's nextSeq(): after a restart the ring still holds samples,
  // and it refuses a sequence number that goes back.
  void continueFrom(uint32_t seq);

 private:
  struct EncSample {
    int64_t tUs;
    int32_t mdeg;
  };
  static constexpr int kRing = 16;
  // The step rate for the following error limit is taken over this many
  // encoder samples (8 ms at 1 ms), so that one pulse more or less moves it
  // little. Encoder task only.
  static constexpr int kRateSpan = 8;
  struct PulseSample {
    int64_t tUs;
    int32_t pulses;
  };
  PulseSample rate_[kRateSpan] = {};
  int rateHead_ = 0;
  int rateCount_ = 0;
  int64_t stepRateMHz(int64_t tUs, int32_t pulses);

  void raise(Fault f, const char* why = nullptr);
  static const char* badSampleWhy(Status st, int32_t raw);

 public:
  static const char* logWhy(Status st);

 private:
  void store(const Sample& s, bool faultOnFailure);
  bool interpolate(int64_t tUs, int32_t& mdeg) const;
  int32_t unwrap(uint16_t counts);

  StepperDriver& stepper_;
  AngleSensor& angle_;
  SampleLog& log_;
  Lockable& lock_;
  FaultWindow* window_ = nullptr;
  FaultSink* sink_ = nullptr;
  SamplerLimits lim_{};

  // Under the lock: the time of each task's newest sample, the newest
  // encoder samples and the reference of the following error.
  int64_t lastEncUs_ = 0;
  int64_t lastLcUs_ = 0;
  EncSample ring_[kRing]{};
  int ringHead_ = 0;  // index of the newest entry
  int ringCount_ = 0;
  int32_t syncPulse_ = 0;
  int32_t syncMdeg_ = 0;
  bool haveEnc_ = false;
  bool haveLc_ = false;

  // The Load cell task's own
  bool pending_ = false;
  int32_t badRun_ = 0;
  Sample pendingSample_{};

  // The Encoder task's own
  int64_t cumCounts_ = 0;
  uint16_t lastCounts_ = 0;

  // Atomics of one machine word or less, for any task
  std::atomic<uint16_t> encCounts_{0};
  std::atomic<int32_t> angleMdeg_{0};
  std::atomic<int32_t> ferrMdeg_{0};
  std::atomic<int32_t> reversalMdeg_{0};
  std::atomic<int32_t> lastRaw_{0};
  std::atomic<const char*> why_[static_cast<uint8_t>(Fault::Count)] = {};
  std::atomic<const char*> lcBadWhy_{nullptr};
  std::atomic<uint32_t> seq_{0};
  std::atomic<bool> configured_{false};
  std::atomic<bool> reversal_{false};
  std::atomic<bool> flashBusy_{false};
  std::atomic<bool> storing_{true};
  std::atomic<uint32_t> notStored_{0};
  std::atomic<bool> gap_{false};
};

}  // namespace safecracker
