#include "safecracker/storage.h"

#include <stdio.h>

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
  survey();
}

void Storage::setRunInfoLen(size_t len) {
  SAFECRACKER_ASSERT(phase_.load() == Phase::Idle);
  SAFECRACKER_ASSERT(len + kRunLineMax <= kRunInfoMax);
  infoLen_ = len;
}

bool Storage::roomForRun() const {
  if (!surveyed_) {
    return true;
  }
  return surveyFree_ + surveySpare_ >=
         static_cast<uint64_t>(kRunRoomBytes) + kFlashMarginBytes;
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
  switch (job_) {
    case Job::ListRuns:
      status_ = listRuns();
      break;
    case Job::Format:
      status_ = format();
      break;
    case Job::OpenRun:
      status_ = openRun();
      break;
    case Job::Save:
      status_ = save();
      break;
    case Job::Stage:
      SAFECRACKER_ASSERT(runs_ != nullptr);  // request() checked ready()
      status_ = runs_->stageAhead();
      break;
    case Job::None:
      SAFECRACKER_ASSERT(false);  // request() takes no such job
      status_ = Status::Invalid;
      break;
  }
  phase_.store(Phase::Done);  // from here the result is the asking task's
  return true;
}

// What roomForRun() goes by: the free room, and the bytes of the copied
// runs that RunStore::makeRoom() may delete. Deleting a file frees about
// its size; the file system's own figure for the free room "is best
// effort" (lfs.h, quoted in docs/firmware/run-storage.md, "Margin"). When
// the figures say a run fits and makeRoom() then finds it does not, the
// run's file is not opened and Starting ends in the fault run_store.
void Storage::survey() {
  SAFECRACKER_ASSERT(runs_ != nullptr);
  const bool had = report_.found == CheckpointFound::Valid;
  uint64_t spare = 0;
  const Status s = runs_->copiedBytes(had ? checkpoint_.runId : 0, spare);
  d_.flashMutex.lock();
  surveyFree_ = d_.fs.freeBytes();
  d_.flashMutex.unlock();
  surveySpare_ = spare;
  surveyed_ = s == Status::Ok || s == Status::Full;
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
  // The same figures as survey() takes, from the list just read.
  const bool had = report_.found == CheckpointFound::Valid;
  surveySpare_ = 0;
  for (size_t i = 0; i < runCount_; ++i) {
    if (list_[i].copied && !(had && list_[i].runId == checkpoint_.runId)) {
      surveySpare_ += list_[i].bytes;
    }
  }
  surveyFree_ = freeBytes_;
  surveyed_ = s == Status::Ok || s == Status::Full;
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
  // The file of a run that was stopped went with the rest.
  runs_->closeRun();
  openRunId_ = 0;
  surveyed_ = false;
  if (s != Status::Ok) {
    fsState_.store(FileSystemState::Failed);
    report_ = CheckpointReport{CheckpointFound::None, 0, false, 0};
    return s;
  }
  // The checkpoint copies went with the files: load() finds none and starts
  // the generation count again.
  checkpoints_->load(checkpoint_, report_);
  fsState_.store(FileSystemState::Formatted);
  survey();
  return Status::Ok;
}

// A run starts (docs/firmware/run-storage.md, "What the state machine must
// call", items 7 and 2). The order: the earlier run is ended, room is made,
// the file is written with its header, and the first save puts the new
// run's checkpoint in place of the old one. That save also moves what the
// ring held before Start into the file: the commands and settings changes
// that led to the run, and the samples since the last save.
//
// PX4 starts a log the same way: "cleaning up old logs when starting a new
// log", then a new file "for each arming session" (PX4, logging).
Status Storage::openRun() {
  SAFECRACKER_ASSERT(runs_ != nullptr && checkpoints_ != nullptr);
  openRunId_ = 0;
  deletedRuns_ = 0;
  const bool had = report_.found == CheckpointFound::Valid;
  // Until a run can be resumed, a new Start ends the run before it. The
  // checkpoint says so before anything of the new run is written, so a
  // power cut from here on never offers the old run again.
  if (had && checkpoint_.status == RunStatus::InProgress) {
    checkpoint_.status = RunStatus::Ended;
    const Status ended = checkpoints_->save(checkpoint_);
    if (ended != Status::Ok) {
      checkpoint_.status = RunStatus::InProgress;  // as flash still has it
      return ended;
    }
  }
  runs_->closeRun();
  const uint32_t keep = had ? checkpoint_.runId : 0;
  // The number is taken before room is made, so that it is above the runs
  // that making room deletes.
  const uint32_t id = runs_->nextRunId(keep);
  Status s = runs_->makeRoom(kRunRoomBytes, keep, deletedRuns_);
  if (s != Status::Ok) {
    return s;
  }
  const int n = snprintf(info_ + infoLen_, kRunInfoMax - infoLen_, "run=%lu\n",
                         static_cast<unsigned long>(id));
  SAFECRACKER_ASSERT(n > 0 && static_cast<size_t>(n) <= kRunLineMax);
  s = runs_->openRun(id, info_, infoLen_ + static_cast<size_t>(n));
  if (s != Status::Ok) {
    return s;
  }
  openRunId_ = id;
  draft_.runId = id;
  return saveDraft();
}

Status Storage::saveDraft() {
  const Status s = runs_->commit(draft_);
  if (s == Status::Ok) {
    checkpoint_ = draft_;
    report_.found = CheckpointFound::Valid;
    report_.otherVersion = 0;
  }
  return s;
}

Status Storage::save() {
  SAFECRACKER_ASSERT(runs_ != nullptr);
  const Status s = saveDraft();
  if (s == Status::Ok && saveCloses_) {
    runs_->closeRun();
    openRunId_ = 0;
  }
  if (saveAtRest_) {
    survey();
  }
  return s;
}

}  // namespace safecracker
