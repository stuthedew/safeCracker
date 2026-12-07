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
  ringLost_ = report_.found == CheckpointFound::Valid && checkpoint_.ringLost;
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
    case Job::Tail:
      status_ = saveTail();
      break;
    case Job::Resume:
      status_ = resume();
      break;
    case Job::EndRun:
      status_ = endRun();
      break;
    case Job::ReadRun:
      SAFECRACKER_ASSERT(runs_ != nullptr);  // request() checked ready()
      status_ = runs_->readRun(readRun_, readAt_, readGot_, readFileBytes_);
      break;
    case Job::MarkCopied:
      status_ = markCopied();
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

// The laptop has copied a run. Once the file carries its copied name, the
// room it takes counts as room a new run may have (survey).
Status Storage::markCopied() {
  SAFECRACKER_ASSERT(runs_ != nullptr);  // request() checked ready()
  const Status s = runs_->markCopied(readRun_, copiedBytes_, copiedCrc_);
  if (s == Status::Ok && copiedAtRest_) {
    survey();
  }
  return s;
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
  ringLost_ = false;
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
  draft_.ringLost = ringLost_;
  const Status s = runs_->commit(draft_);
  savedBytes_ = 0;
  if (s == Status::Ok) {
    // The file's size after the save, for the `save` event: the laptop's
    // copy of the run in progress knows from it how far behind it is.
    (void)runs_->openFileBytes(savedBytes_);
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

// After a restart with a run in progress: the ring may hold records that
// the last save before the restart did not reach (a sample ring in FRAM
// keeps them through a power cut), and it holds this start's boot record.
// They belong to the run, so they go into its file now. Left in the ring
// they would be released unsaved once the ring is half full
// (Machine::releaseLog), because no run is being stored while the robot
// waits for Resume or End run. The checkpoint keeps its dial position and
// its procedure block: only where the copy from the ring has got changes.
// The file stays open, as it does after a Stop.
//
// A write-ahead log is treated the same way after a crash: "If the last
// connection to a database crashed, then the first new connection to open
// the database will start a recovery process" (SQLite, write-ahead
// logging, https://www.sqlite.org/wal.html).
Status Storage::saveTail() {
  SAFECRACKER_ASSERT(runs_ != nullptr);
  if (!runPending()) {
    return Status::NotReady;
  }
  const Status s = runs_->reopenRun(checkpoint_.runId);
  if (s != Status::Ok) {
    openRunId_ = 0;
    return s;
  }
  openRunId_ = checkpoint_.runId;
  // The save puts this ring's id into the checkpoint, so the fact that the
  // ring is another one goes into the checkpoint with it (saveDraft). A
  // second restart before the resume then still finds it there. ext4 keeps
  // what it found in its stored record in the same way: the superblock's
  // state holds "Errors detected", and "a file system error will cause
  // e2fsck(8) to check the file system on the next boot"
  // (docs.kernel.org/filesystems/ext4/super.html; tune2fs(8), option -e).
  ringLost_ = ringLost_ || checkpoint_.ringId != runs_->ringId();
  draft_ = checkpoint_;
  return saveDraft();
}

// The resume checks (docs/firmware/run-storage.md, "Resume"). On Ok the
// run's file is open again. The stored run settings are checked on this
// class's own copy, so nothing the state machine reads changes here.
Status Storage::resume() {
  SAFECRACKER_ASSERT(runs_ != nullptr && resumeCheck_ != nullptr);
  resumeSettings_ = Settings();
  resumePlan_ = planResume(checkpoint_, report_, resumeNow_, *resumeCheck_,
                           *runs_, resumeSettings_);
  resumePlan_.ringChanged = resumePlan_.ringChanged || ringLost_;
  const bool ok = resumePlan_.why == ResumeWhy::Ok;
  // The loss is reported by the resume that goes on from it, once. A later
  // resume of the same run answers for the saves since then. The run's next
  // save takes the mark out of the checkpoint.
  if (ok) {
    ringLost_ = false;
  }
  // A refusal after the file was opened leaves it open, as a Stop does.
  openRunId_ = runs_->isOpen() ? checkpoint_.runId : 0;
  return ok ? Status::Ok : Status::Refused;
}

// End run. The order is that of a save that ends a run: the ring's records
// into the file, then the checkpoint with "ended". When the file cannot be
// opened again the checkpoint alone is saved, so that the run is not
// offered again; its last records then stay in the ring for the next
// run's file.
Status Storage::endRun() {
  SAFECRACKER_ASSERT(runs_ != nullptr && checkpoints_ != nullptr);
  if (!runPending()) {
    return Status::Ok;  // nothing to end
  }
  const uint32_t id = checkpoint_.runId;
  const bool open = (runs_->isOpen() && runs_->runId() == id) ||
                    runs_->reopenRun(id) == Status::Ok;
  draft_ = checkpoint_;
  draft_.status = RunStatus::Ended;
  Status s = Status::Ok;
  if (open) {
    s = saveDraft();
  } else {
    s = checkpoints_->save(draft_);
    if (s == Status::Ok) {
      checkpoint_ = draft_;
    }
  }
  if (s == Status::Ok) {
    runs_->closeRun();
    openRunId_ = 0;
  }
  survey();
  return s;
}

}  // namespace safecracker
