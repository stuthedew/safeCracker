#include "safecracker/sampler.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {
int64_t absDiff(int64_t a, int64_t b) { return a > b ? a - b : b - a; }
}  // namespace

Sampler::Sampler(StepperDriver& stepper, AngleSensor& angle, SampleLog& log,
                 Lockable& lock)
    : stepper_(stepper), angle_(angle), log_(log), lock_(lock) {}

void Sampler::configure(const SamplerLimits& limits) {
  SAFECRACKER_ASSERT(limits.stepsPerRev > 0);
  SAFECRACKER_ASSERT(limits.stepSign == 1 || limits.stepSign == -1);
  SAFECRACKER_ASSERT(limits.reversalMdeg >= kReversalMdeg);
  lock_.lock();
  lim_ = limits;
  lock_.unlock();
  configured_.store(true);
}

int32_t ferrLimitAt(const SamplerLimits& lim, int64_t speedMHz) {
  if (lim.ferrMinMdeg <= 0 || lim.maxSpeedMHz <= 0) {
    return lim.ferrLimitMdeg;
  }
  const int64_t v = speedMHz < 0 ? -speedMHz : speedMHz;
  if (v >= lim.maxSpeedMHz) {
    return lim.ferrLimitMdeg;
  }
  const int64_t span =
      static_cast<int64_t>(lim.ferrLimitMdeg) - lim.ferrMinMdeg;
  return static_cast<int32_t>(lim.ferrMinMdeg + span * v / lim.maxSpeedMHz);
}

// The step rate over the last kRateSpan encoder samples, in 0.001 Hz.
int64_t Sampler::stepRateMHz(int64_t tUs, int32_t pulses) {
  const int oldest = rateCount_ < kRateSpan ? 0 : rateHead_;
  const PulseSample then = rate_[oldest];
  const bool have = rateCount_ > 0;
  rate_[rateHead_] = {tUs, pulses};
  rateHead_ = (rateHead_ + 1) % kRateSpan;
  rateCount_ = rateCount_ < kRateSpan ? rateCount_ + 1 : kRateSpan;
  const int64_t dt = tUs - then.tUs;
  if (!have || dt <= 0) {
    return 0;
  }
  return (static_cast<int64_t>(pulses) - then.pulses) * 1000000000 / dt;
}

void Sampler::syncFollowing() {
  lock_.lock();
  syncPulse_ = stepper_.pulsePosition();
  syncMdeg_ = angleMdeg_.load();
  ferrMdeg_.store(0);
  lock_.unlock();
}

void Sampler::markReversal() {
  reversalMdeg_.store(angleMdeg_.load());
  reversal_.store(true);
}

void Sampler::setFlashBusy(bool busy) {
  if (!busy && flashBusy_.load()) {
    gap_.store(true);
    // The age checks start again from now.
    lock_.lock();
    haveLc_ = false;
    haveEnc_ = false;
    lock_.unlock();
  }
  flashBusy_.store(busy);
}

// Fault reaction, steps 1 to 4: this task stops the pulses, disables the
// driver and sets the latch itself, then tells the Procedure task.
void Sampler::raise(Fault f, const char* why) {
  SAFECRACKER_ASSERT(f != Fault::None && f < Fault::Count);
  why_[static_cast<uint8_t>(f)].store(why);  // before the fault is seen
  stepper_.faultReaction();
  freezeWindow();
  if (sink_ != nullptr) {
    sink_->faultRaised(f);
  }
}

void Sampler::freezeWindow() {
  if (window_ != nullptr) {
    (void)window_->freeze();  // a failed write leaves it taking samples
  }
}

// Adds one encoder reading to the running angle, taking the shortest way
// round from the previous reading. Returns the angle in 0.001 degrees.
int32_t Sampler::unwrap(uint16_t counts) {
  const int32_t cpr = static_cast<int32_t>(angle_.countsPerRev());
  SAFECRACKER_ASSERT(cpr > 0);  // a constant of the sensor's driver; divisor
  if (ringCount_ == 0) {
    lastCounts_ = counts;  // the first reading: there is no step to take
  }
  int32_t delta =
      static_cast<int32_t>(counts) - static_cast<int32_t>(lastCounts_);
  if (delta > cpr / 2) {
    delta -= cpr;
  } else if (delta < -cpr / 2) {
    delta += cpr;
  }
  lastCounts_ = counts;
  cumCounts_ += delta;
  return static_cast<int32_t>(cumCounts_ * 360000 / cpr);
}

void Sampler::onEncoder(int64_t tUs, Status st, uint16_t counts) {
  SAFECRACKER_ASSERT(ringHead_ >= 0 && ringHead_ < kRing);
  SAFECRACKER_ASSERT(ringCount_ >= 0 && ringCount_ <= kRing);
  const bool active =
      stepper_.enabled() && configured_.load() && !flashBusy_.load();
  if (st != Status::Ok) {
    if (active) {
      raise(Fault::Encoder, angle_.problem());
    }
    return;
  }
  const int32_t mdeg = unwrap(counts);

  lock_.lock();
  ringHead_ = (ringHead_ + 1) % kRing;
  ring_[ringHead_] = {tUs, mdeg};
  if (ringCount_ < kRing) {
    ++ringCount_;
  }
  lastEncUs_ = tUs;
  haveEnc_ = true;
  const int32_t syncPulse = syncPulse_;
  const int32_t syncMdeg = syncMdeg_;
  const bool haveLc = haveLc_;
  const int64_t lastLcUs = lastLcUs_;
  lock_.unlock();
  angleMdeg_.store(mdeg);
  encCounts_.store(counts);

  if (reversal_.load() &&
      absDiff(mdeg, reversalMdeg_.load()) >= lim_.reversalMdeg) {
    reversal_.store(false);
  }
  if (!active) {
    return;
  }
  // Following error: commanded position from the pulse counter on the step
  // pin, minus the encoder position. An angle that is itself the step count
  // would always agree, so the check is off and is reported as off.
  if (angle_.fromSteps()) {
    ferrMdeg_.store(0);
    if (haveLc && tUs - lastLcUs > lim_.lcAgeUs) {
      raise(Fault::LoadCellData, "stale");
    }
    return;
  }
  const int32_t pulseNow = stepper_.pulsePosition();
  const int64_t rateMHz = stepRateMHz(tUs, pulseNow);
  const int64_t pulses = static_cast<int64_t>(pulseNow) - syncPulse;
  const int64_t commanded = pulses * lim_.stepSign * 360000 / lim_.stepsPerRev;
  const int64_t err = commanded - (static_cast<int64_t>(mdeg) - syncMdeg);
  ferrMdeg_.store(static_cast<int32_t>(err));
  if (absDiff(err, 0) > ferrLimitAt(lim_, rateMHz)) {
    raise(Fault::FollowingError);
    return;
  }
  // The two sensor tasks check each other's newest sample.
  if (haveLc && tUs - lastLcUs > lim_.lcAgeUs) {
    raise(Fault::LoadCellData, "stale");
  }
}

namespace {
// HX711: "When input differential signal goes out of the 24 bit range, the
// output data will be saturated at 800000h (MIN) or 7FFFFFh (MAX)"
// (datasheet p. 4), as signed counts.
constexpr int32_t kLcSaturatedMax = 0x7FFFFF;
constexpr int32_t kLcSaturatedMin = -0x800000;
}  // namespace

// The kind of a bad load cell sample, as the load_cell_data fault's `why`.
// Timeout: the next sample became ready before the read ended (the Load
// cell task read it late). Invalid with a saturated value: the input is
// out of the converter's range, which a load cell wire that is off gives
// (on-target check 4, docs/firmware/sensors.md). Invalid otherwise: DOUT
// stayed low after the 25th clock pulse, which "will pull DOUT pin back to
// high" (datasheet p. 4).
const char* Sampler::badSampleWhy(Status st, int32_t raw) {
  if (st == Status::Timeout) {
    return "overrun";
  }
  if (st == Status::IoError) {
    return "no_excitation";
  }
  if (raw == kLcSaturatedMax || raw == kLcSaturatedMin) {
    return "saturated";
  }
  return st == Status::Invalid ? "dout_low" : "bad_samples";
}

// The sample_log fault's `why`, from the status of the ring's append or
// mark write (SampleRing): Full when the record would overwrite one not yet
// saved to flash, NotReady when the ring did not open at start-up, IoError
// when the record read back differs from what was written
// (SampleRing::writeChecked).
const char* Sampler::logWhy(Status st) {
  switch (st) {
    case Status::Full:
      return "ring_full";
    case Status::NotReady:
      return "ring_closed";
    case Status::IoError:
      return "write_check";
    default:
      return nullptr;
  }
}

void Sampler::onLoadCell(int64_t tUs, Status st, int32_t raw, bool late) {
  SAFECRACKER_ASSERT(badRun_ >= 0);
  const bool active =
      stepper_.enabled() && configured_.load() && !flashBusy_.load();
  uint16_t flags = late ? kFlagLate : 0;
  if (st != Status::Ok) {
    flags |= kFlagBad;
    ++badRun_;
    lcBadWhy_.store(badSampleWhy(st, raw));
    if (active && badRun_ >= lim_.lcBadMax) {
      raise(Fault::LoadCellData, lcBadWhy_.load());
    }
  } else {
    badRun_ = 0;
    lastRaw_.store(raw);
    // Torque limit: two-sided, measured from the reference tare value, and
    // checked before pairing or logging.
    if (active && absDiff(raw, lim_.refTare) > lim_.torqueLimitCounts) {
      raise(Fault::TorqueLimit);
    }
  }
  lock_.lock();
  lastLcUs_ = tUs;
  haveLc_ = true;
  const bool haveEnc = haveEnc_;
  const int64_t lastEncUs = lastEncUs_;
  lock_.unlock();
  if (active && haveEnc && tUs - lastEncUs > lim_.encAgeUs) {
    raise(Fault::Encoder, "stale");
  }
  if (gap_.exchange(false)) {
    flags |= kFlagGap;
  }
  if (reversal_.load()) {
    flags |= kFlagNotForFit;
  }
  // Whether a sample is stored is settled when it is taken, so a sample
  // taken in a state that uses the samples is stored even if the state has
  // ended before its angle is known. A data logger with a condition on its
  // table works the same way: "If the TrigVar is 0, a new record will not
  // be saved to the datatable" (Campbell Scientific, CRBasic, DataTable).
  if (!storing_.load()) {
    flags |= kFlagNotStored;
  }
  if (pending_) {
    // The previous sample never got its angle: keep it, marked.
    pendingSample_.flags |= kFlagUnpaired;
    pendingSample_.angleMdeg = angleMdeg_.load();
    store(pendingSample_, active);
  }
  pendingSample_ = {
      seq_.fetch_add(1), tUs, stepper_.pulsePosition(), 0, raw, flags};
  pending_ = true;
}

// Appends a sample to the log unless it is marked as not stored.
void Sampler::store(const Sample& s, bool faultOnFailure) {
  if ((s.flags & kFlagNotStored) != 0) {
    notStored_.fetch_add(1);
    if (window_ != nullptr) {
      (void)window_->add(s);  // refused while frozen: the fault's seconds stay
    }
    return;
  }
  const Status st = log_.append(s);
  if (st != Status::Ok && faultOnFailure) {
    raise(Fault::SampleLog, logWhy(st));  // F9 no longer holds
  }
}

void Sampler::continueFrom(uint32_t seq) {
  // Only before the first sample: a number is never given twice between
  // two start-ups.
  SAFECRACKER_ASSERT(!pending_ && seq_.load() == 0);
  seq_.store(seq);
}

// Linear interpolation between the encoder samples before and after tUs.
// Encoder timestamps are moved back by the encoder latency.
bool Sampler::interpolate(int64_t tUs, int32_t& mdeg) const {
  SAFECRACKER_ASSERT(ringCount_ >= 0 && ringCount_ <= kRing);
  if (ringCount_ == 0) {
    return false;
  }
  const EncSample newest = ring_[ringHead_];
  if (newest.tUs - lim_.encLatencyUs < tUs) {
    return false;  // the sample after tUs does not exist yet
  }
  EncSample after = newest;
  for (int i = 1; i < ringCount_; ++i) {
    const EncSample before = ring_[(ringHead_ - i + kRing) % kRing];
    const int64_t tb = before.tUs - lim_.encLatencyUs;
    const int64_t ta = after.tUs - lim_.encLatencyUs;
    if (tb <= tUs) {
      const int64_t span = ta - tb;
      mdeg = span > 0
                 ? before.mdeg +
                       static_cast<int32_t>(
                           (static_cast<int64_t>(after.mdeg) - before.mdeg) *
                           (tUs - tb) / span)
                 : after.mdeg;
      return true;
    }
    after = before;
  }
  mdeg = after.mdeg;  // older than the ring: the oldest sample is the best left
  return true;
}

bool Sampler::service(Sample& out) {
  if (!pending_) {
    return false;
  }
  int32_t mdeg = 0;
  lock_.lock();
  const bool ok = interpolate(pendingSample_.tUs - lim_.lcLatencyUs, mdeg);
  lock_.unlock();
  if (!ok) {
    return false;
  }
  pendingSample_.angleMdeg = mdeg;
  pending_ = false;
  out = pendingSample_;
  store(out, stepper_.enabled());
  return true;
}

}  // namespace safecracker
