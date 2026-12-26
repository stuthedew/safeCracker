// The Storage task's logic: the one place that works on the flash file
// system once the tasks run (design, "Tasks": "Copy FRAM to the flash file
// system. Save settings. Serve downloads"; docs/firmware/run-storage.md).
//
// The state machine never touches the file system itself. It asks for one
// job (the list of runs, a format, a new run's file, a save), goes on with
// its passes, and picks the result up when the job has ended. The state machine
// must make a pass at least every 10 ms (machine.h), and this way it does not
// depend on how long a flash job takes. No job has been timed on a board yet.
//
// This is a gatekeeper task: "a task that has sole ownership of a resource.
// Only the gatekeeper task is allowed to access the resource directly - any
// other task needing to access the resource can do so only indirectly by
// using the services of the gatekeeper" (FreeRTOS kernel book, 8.4).
// ArduPilot writes its log the same way, from a thread of its own named
// "log_io" (AP_Logger.cpp, start_io_thread).
//
// Tasks: begin() runs before any task exists. request(), busy(),
// takeResult() and the result getters belong to the task that owns the
// state machine; work() belongs to the Storage task. One job is in course
// at a time, and the job's data changes hands with its phase: the asking
// task writes it only before request() and reads it only after
// takeResult(), and the Storage task touches it only in between.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/checkpoint.h"
#include "safecracker/hal.h"
#include "safecracker/run_store.h"
#include "safecracker/settings.h"

namespace safecracker {

// Wakes the task that calls Storage::work(). The simulator has no such
// task and calls work() on every step.
class StorageWaker {
 public:
  virtual ~StorageWaker() = default;
  virtual void wake() = 0;
};

// The flash file system as the robot found it when it started, or as a
// format job left it (design, "Storage task as built").
enum class FileSystemState : uint8_t {
  Ready,      // it mounted
  Formatted,  // the partition held no file system: it was formatted and
              // mounted at this start, or by the host's command since
  Damaged,    // a file system is there and does not mount. Nothing formats
              // it but the host's command, because that deletes every run
  Failed,     // no file system could be made: the partition is missing or
              // cannot be read, or the format failed
};
const char* fileSystemStateName(FileSystemState s);

// The room a run is given at Start: "a 150-position run is about 2.0 MB, so
// that is the room to ask for at Start until the bench logs give a figure"
// (docs/firmware/run-storage.md, "Full flash"; storage phase 1, every
// sample kept). PX4 sizes its clean-up the same way, so "that a full new
// file always fits after cleanup" (PX4, logging).
constexpr uint32_t kRunRoomBytes = 2000000;
// The run header, as key=value lines: about 32 bytes for each setting and
// a few hundred for the rest (Machine::runHeader).
constexpr size_t kRunInfoMax = 4096;
// The longest line Job::OpenRun adds to the header: "run=" and ten digits.
constexpr size_t kRunLineMax = 16;

class Storage {
 public:
  enum class Job : uint8_t {
    None,
    ListRuns,    // the run files in flash and the free room
    Format,      // a new, empty file system: every run and checkpoint is lost
    OpenRun,     // a new run: room, the next run number, the file with its
                 // header, and the first save
    Save,        // the ring's unsaved records and the checkpoint, to flash
    Stage,       // while the motor turns: the ring's unsaved records into the
                 // stage buffer, for a move that lasts longer than the ring
    Tail,        // after a restart with a run in progress: what the ring
                 // still held goes into the run's file, which stays open
    Resume,      // the resume checks, which open the run's file again
    EndRun,      // the run in progress is ended: the ring's records go into
                 // its file, the checkpoint says "ended", the file is finished
    ReadRun,     // a part of a run's file, for the laptop's copy
    MarkCopied,  // the laptop has the whole run: its file may be deleted
                 // when room is needed
  };

  struct Deps {
    FileSystem& fs;
    Lockable& flashMutex;
  };
  explicit Storage(const Deps& deps) : d_(deps) {}

  // ---- Initialization, before the tasks start -----------------------------

  // The run files and the checkpoint copies. They are given here and not
  // to the constructor because the robot builds them in setup(), in memory
  // it takes from PSRAM (target_run_store.h). Without them run storage
  // counts as not ready.
  void attach(RunStore& runs, Checkpoints& checkpoints) {
    runs_ = &runs;
    checkpoints_ = &checkpoints;
  }
  // What the sketch found when it mounted the file system. Until this is
  // called with Ready or Formatted, nothing reads flash, and the only job
  // accepted is Job::Format.
  void setFileSystemState(FileSystemState s) { fsState_.store(s); }
  void setWaker(StorageWaker* waker) { waker_ = waker; }
  // Reads the newest checkpoint and tells the run store the angle sensor's
  // counts per turn (0: not known). The Machine calls it once its settings
  // have chosen the angle sensor.
  void begin(uint32_t angleCountsPerRev);

  // Run storage can be used: the file system is mounted and attach() gave
  // the run store.
  bool ready() const {
    const FileSystemState s = fsState_.load();
    return attached() &&
           (s == FileSystemState::Ready || s == FileSystemState::Formatted);
  }
  // attach() gave the run store. Without it no job is accepted.
  bool attached() const { return runs_ != nullptr; }
  FileSystemState fileSystemState() const { return fsState_.load(); }
  // What begin() found, or the Format job since. `checkpoint()` holds a
  // record only when the report says CheckpointFound::Valid. Both belong to
  // the Storage task while a job is in course: read them only while busy()
  // is false.
  const CheckpointReport& checkpointReport() const { return report_; }
  const Checkpoint& checkpoint() const { return checkpoint_; }

  // ---- The task that owns the state machine -------------------------------

  // Asks for a job. False, with nothing changed, while another job is in
  // course or its result has not been taken, or when run storage is not
  // ready. Job::Format needs only attached(): it is the way out of a file
  // system that does not mount.
  bool request(Job job);
  // A job was asked for and its result has not been taken yet.
  bool busy() const { return phase_.load() != Phase::Idle; }
  // Which one, or Job::None.
  Job job() const { return busy() ? job_ : Job::None; }
  // True once per job, when it has ended: `job` and `status` say which and
  // how. The getters below then hold its result until the next request().
  bool takeResult(Job& job, Status& status);

  // Result of Job::ListRuns. `moreRuns()`: flash holds more run files than
  // kMaxRuns, and the list leaves the rest out.
  size_t runCount() const { return runCount_; }
  const RunEntry& run(size_t i) const;
  bool moreRuns() const { return moreRuns_; }
  uint32_t freeBytes() const { return freeBytes_; }

  // What Job::OpenRun and Job::Save work on. The asking task fills these
  // while busy() is false, then asks.
  //
  // The run header, kRunInfoMax bytes of key=value lines, and its length.
  // Job::OpenRun adds the line `run=` with the run's number.
  char* runInfo() { return info_; }
  void setRunInfoLen(size_t len);
  // The checkpoint the job saves. The job itself sets the run number (in
  // Job::OpenRun), the generation count and where the copy from the ring
  // has got. After a job that ended with Status::Ok, checkpoint() is this
  // record.
  Checkpoint& draft() { return draft_; }
  // Job::Save only. `closes`: the run has ended and its file is finished
  // after this save, so the laptop may copy it. `atRest`: the driver is
  // disabled, so the job may also read the directory and the free room
  // again for roomForRun().
  void setSave(bool closes, bool atRest) {
    saveCloses_ = closes;
    saveAtRest_ = atRest;
  }
  // After a Job::Save that ended Ok: the size of the run's file, 0 if it
  // could not be read.
  uint32_t savedBytes() const { return savedBytes_; }

  // Job::Resume. The asking task fills the robot's present values while
  // busy() is false, then asks; the job runs planResume() (run_store.h) on
  // the newest checkpoint and resumePlan() holds the answer. The job checks
  // the stored run settings on a copy of its own and changes none: the
  // asking task puts them back itself once the plan says Ok. `check` is
  // called from the Storage task, so it must not read anything that the
  // asking task changes meanwhile (Procedure::accepts reads only the block).
  void setResume(const ResumeNow& now, const ProcedureCheck& check) {
    resumeNow_ = now;
    resumeCheck_ = &check;
  }
  const ResumePlan& resumePlan() const { return resumePlan_; }
  // A run is in progress in the newest checkpoint: Resume and End run are
  // offered (design, "Initial state"). Read only while busy() is false.
  bool runPending() const {
    return ready() && report_.found == CheckpointFound::Valid &&
           checkpoint_.status == RunStatus::InProgress;
  }

  // Job::ReadRun. Up to kRunReadBytes of the file of `runId` from byte
  // `at`; readData() then holds readGot() bytes, and readFileBytes() is the
  // file's size. Status::Refused: the motor turns; Status::NotReady: no
  // such run. The open run is read as far as its last save.
  void setRead(uint32_t runId, uint32_t at) {
    readRun_ = runId;
    readAt_ = at;
  }
  const uint8_t* readData() const { return runs_->readData(); }
  size_t readGot() const { return readGot_; }
  uint32_t readFileBytes() const { return readFileBytes_; }
  // Job::MarkCopied. The laptop's size and CRC-32 of its copy of `runId`
  // (RunStore::markCopied). `atRest`: the driver is disabled, so the job
  // may also read the directory again for roomForRun().
  void setCopied(uint32_t runId, uint32_t bytes, uint32_t crc, bool atRest) {
    readRun_ = runId;
    copiedBytes_ = bytes;
    copiedCrc_ = crc;
    copiedAtRest_ = atRest;
  }

  // The number of the run whose file is open; 0 when none is. Read only
  // while busy() is false.
  uint32_t openRunId() const { return openRunId_; }
  // Copied runs that Job::OpenRun deleted to make room.
  uint32_t deletedRuns() const { return deletedRuns_; }
  // A whole run fits: kRunRoomBytes and the file system's margin are free,
  // or become free once copied runs are deleted. The figures are from the
  // last time the directory was read: at start-up, and after a list, a
  // format and a save made with the driver disabled, which is how every
  // run ends. True also when the directory could not be read: opening the
  // run's file then says what is wrong. Read only while busy() is false.
  bool roomForRun() const;

  // ---- The Storage task ---------------------------------------------------

  // Runs the job that waits, if one does. True when it ran one.
  bool work();

 private:
  enum class Phase : uint8_t { Idle, Requested, Running, Done };

  Status listRuns();
  Status format();
  Status openRun();
  Status save();
  Status saveDraft();
  Status saveTail();
  Status resume();
  Status endRun();
  Status markCopied();
  void survey();

  Deps d_;
  RunStore* runs_ = nullptr;
  Checkpoints* checkpoints_ = nullptr;
  StorageWaker* waker_ = nullptr;
  // Written by the sketch before the tasks start, then only by the Storage
  // task in a Format job; the asking task reads it at any time.
  std::atomic<FileSystemState> fsState_{FileSystemState::Failed};
  CheckpointReport report_{CheckpointFound::None, 0, false, 0};
  Checkpoint checkpoint_{};

  std::atomic<Phase> phase_{Phase::Idle};
  Job job_ = Job::None;
  Status status_ = Status::Ok;

  RunEntry list_[kMaxRuns] = {};
  size_t runCount_ = 0;
  bool moreRuns_ = false;
  uint32_t freeBytes_ = 0;

  char info_[kRunInfoMax] = {};
  size_t infoLen_ = 0;
  Checkpoint draft_{};
  bool saveCloses_ = false;
  bool saveAtRest_ = false;
  ResumeNow resumeNow_{};
  const ProcedureCheck* resumeCheck_ = nullptr;
  ResumePlan resumePlan_{};
  // Job::Tail found another ring than the checkpoint names: the ring was
  // formatted since the run's last save (a ring in RAM after a power cut).
  // Every save writes it into the checkpoint (Checkpoint::ringLost), and
  // begin() reads it back.
  bool ringLost_ = false;
  Settings resumeSettings_;  // the stored run settings are checked on these
  uint32_t readRun_ = 0;     // Job::ReadRun and Job::MarkCopied
  uint32_t readAt_ = 0;
  size_t readGot_ = 0;
  uint32_t readFileBytes_ = 0;
  uint32_t savedBytes_ = 0;
  uint32_t copiedBytes_ = 0;
  uint32_t copiedCrc_ = 0;
  uint32_t openRunId_ = 0;
  uint32_t deletedRuns_ = 0;
  bool copiedAtRest_ = false;
  // From survey(): the free room, and the bytes of the copied runs that
  // may be deleted.
  bool surveyed_ = false;
  uint32_t surveyFree_ = 0;
  uint64_t surveySpare_ = 0;
};

}  // namespace safecracker
