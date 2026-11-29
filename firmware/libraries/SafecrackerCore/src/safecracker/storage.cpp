#include "safecracker/storage.h"

#include "safecracker/assert.h"

namespace safecracker {

const char* fileSystemStateName(FileSystemState s) {
  switch (s) {
    case FileSystemState::Ready:
      return "ready";
    case FileSystemState::Formatted:
      return "formatted";
    case FileSystemState::Damaged:
      return "damaged";
    case FileSystemState::Failed:
      return "failed";
  }
  SAFECRACKER_ASSERT(false);
  return "failed";
}

void Storage::begin(uint32_t angleCountsPerRev) {
  SAFECRACKER_ASSERT(phase_.load() == Phase::Idle);  // no task runs yet
  SAFECRACKER_ASSERT((runs_ == nullptr) == (checkpoints_ == nullptr));
  report_ = CheckpointReport{CheckpointFound::None, 0, false, 0};
  if (!ready()) {
    return;
  }
  // The run file keeps the counts in 16 bits; a sensor with more per turn
  // has its angle stored in 0.001 degree instead (run_store.h).
  runs_->setAngleCountsPerRev(angleCountsPerRev <= UINT16_MAX
                                  ? static_cast<uint16_t>(angleCountsPerRev)
                                  : 0);
  checkpoints_->load(checkpoint_, report_);
}

bool Storage::request(Job job) {
  SAFECRACKER_ASSERT(job != Job::None);
  const bool possible = job == Job::Format ? attached() : ready();
  if (!possible || phase_.load() != Phase::Idle) {
    return false;
  }
  job_ = job;
  phase_.store(Phase::Requested);  // from here the job is the Storage task's
  if (waker_ != nullptr) {
    waker_->wake();
  }
  return true;
}

bool Storage::takeResult(Job& job, Status& status) {
  if (phase_.load() != Phase::Done) {
    return false;
  }
  job = job_;
  status = status_;
  phase_.store(Phase::Idle);
  return true;
}

const RunEntry& Storage::run(size_t i) const {
  SAFECRACKER_ASSERT(i < runCount_);
  return list_[i];
}

bool Storage::work() {
  if (phase_.load() != Phase::Requested) {
    return false;
  }
  phase_.store(Phase::Running);
  SAFECRACKER_ASSERT(job_ == Job::ListRuns || job_ == Job::Format);
  status_ = job_ == Job::Format ? format() : listRuns();
  phase_.store(Phase::Done);  // from here the result is the asking task's
  return true;
}

Status Storage::listRuns() {
  runCount_ = 0;
  moreRuns_ = false;
  SAFECRACKER_ASSERT(runs_ != nullptr);  // request() checked ready()
  const Status s = runs_->listRuns(list_, kMaxRuns, runCount_);
  SAFECRACKER_ASSERT(runCount_ <= kMaxRuns);
  d_.flashMutex.lock();
  freeBytes_ = d_.fs.freeBytes();
  d_.flashMutex.unlock();
  if (s == Status::Full) {
    moreRuns_ = true;
    return Status::Ok;
  }
  if (s != Status::Ok) {
    runCount_ = 0;
  }
  return s;
}

// The host's command, or nothing: the firmware never starts this job
// itself. ArduPilot has the same job on its littlefs log flash, run from its
// I/O thread and reported when it ends: "Format flash: OK"
// (AP_Filesystem_FlashMemory_LittleFS.cpp, format_handler).
Status Storage::format() {
  SAFECRACKER_ASSERT(runs_ != nullptr && checkpoints_ != nullptr);
  runCount_ = 0;
  moreRuns_ = false;
  d_.flashMutex.lock();
  const Status s = d_.fs.format();
  d_.flashMutex.unlock();
  if (s != Status::Ok) {
    fsState_.store(FileSystemState::Failed);
    report_ = CheckpointReport{CheckpointFound::None, 0, false, 0};
    return s;
  }
  // The checkpoint copies went with the files: load() finds none and starts
  // the generation count again.
  checkpoints_->load(checkpoint_, report_);
  fsState_.store(FileSystemState::Formatted);
  return Status::Ok;
}

}  // namespace safecracker
