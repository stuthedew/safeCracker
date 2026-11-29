// The health record: how the robot itself ran, apart from what it measured
// (docs/firmware-architecture.md, "What is saved besides samples" and "The
// health record as built").
//
// The counts cover the time since the record before, as ArduPilot's
// performance record does: its scheduler calls perf_info.reset() after each
// one (AP_Scheduler::update_logging).
#include "safecracker/assert.h"
#include "safecracker/machine.h"

namespace safecracker {

void Machine::healthRestart(int64_t now) {
  health_ = HealthRecord{};
  healthT0_ = now;
  healthBad0_ = badLines_;
  healthNotStored0_ = linesNotStored_;
}

// Every sample, in every state: the time since the sample before it, and
// the numbers that never arrived.
void Machine::healthSample(const Sample& s) {
  if (healthSampleUs_ >= 0 && s.seq > healthSeq_) {
    health_.missed += s.seq - healthSeq_ - 1;
    // The sensor tasks are suspended for a flash write, and the first sample
    // after it carries kFlagGap. That pause has a known cause and its own
    // record in the run file, so it is not counted here.
    const int64_t gap = s.tUs - healthSampleUs_;
    if ((s.flags & kFlagGap) == 0 && gap > health_.gapUs) {
      health_.gapUs = static_cast<uint32_t>(gap);
    }
  }
  healthSampleUs_ = s.tUs;
  healthSeq_ = s.seq;
}

// A run begins in Starting. Its last record is written where it stops,
// completes or faults, before the save of that state.
void Machine::healthRunState(State s) {
  if (s == State::Starting) {
    healthRunning_ = true;
    healthRestart(d_.clock.nowUs());
    if (monitor_ != nullptr) {
      // The loads of the first record are measured from this read on.
      monitor_->read(healthSys0_);
    }
    return;
  }
  const bool ends =
      s == State::Stopping || s == State::Completing || s == State::Aborting;
  if (ends && healthRunning_) {
    healthRecord(d_.clock.nowUs());
    healthRunning_ = false;
  }
}

void Machine::healthService(int64_t now) {
  const uint32_t unsaved = d_.log.unsavedCount();
  if (unsaved > health_.ringMax) {
    health_.ringMax = unsaved;
  }
  const bool positionEnded = out_.takePositionEnded();
  if (!healthRunning_) {
    return;
  }
  const bool due =
      state_ == State::Execute && now - healthT0_ >= kHealthPeriodUs;
  if (positionEnded || due) {
    healthRecord(now);
  }
}

void Machine::healthRecord(int64_t now) {
  SAFECRACKER_ASSERT(now >= healthT0_);
  SAFECRACKER_ASSERT(badLines_ >= healthBad0_);
  health_.ms = static_cast<uint32_t>((now - healthT0_) / 1000);
  health_.badLines = badLines_ - healthBad0_;
  health_.linesNotStored = linesNotStored_ - healthNotStored0_;
  if (monitor_ == nullptr) {
    out_.health(lastSeq_, health_, nullptr);
  } else {
    SystemHealth sys{};
    monitor_->read(sys);
    SystemHealth sent = sys;
    sent.linesDropped = sys.linesDropped - healthSys0_.linesDropped;
    sent.linkDrops = sys.linkDrops - healthSys0_.linkDrops;
    out_.health(lastSeq_, health_, &sent);
    healthSys0_ = sys;
  }
  healthRestart(now);
}

}  // namespace safecracker
