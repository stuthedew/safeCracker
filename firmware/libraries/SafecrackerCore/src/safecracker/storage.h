// The Storage task's logic: the one place that works on the flash file
// system once the tasks run (design, "Tasks": "Copy FRAM to the flash file
// system. Save settings. Serve downloads"; docs/firmware/run-storage.md).
//
// The state machine never touches the file system itself. It asks for one
// job, goes on with its passes, and picks the result up when the job has
// ended. The state machine must make a pass at least every 10 ms
// (machine.h), and this way it does not depend on how long a flash job
// takes. No job has been timed on a board yet.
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

class Storage {
 public:
  enum class Job : uint8_t {
    None,
    ListRuns,  // the run files in flash and the free room
    Format,    // a new, empty file system: every run and checkpoint is lost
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
  // True once per job, when it has ended: `job` and `status` say which and
  // how. The getters below then hold its result until the next request().
  bool takeResult(Job& job, Status& status);

  // Result of Job::ListRuns. `moreRuns()`: flash holds more run files than
  // kMaxRuns, and the list leaves the rest out.
  size_t runCount() const { return runCount_; }
  const RunEntry& run(size_t i) const;
  bool moreRuns() const { return moreRuns_; }
  uint32_t freeBytes() const { return freeBytes_; }

  // ---- The Storage task ---------------------------------------------------

  // Runs the job that waits, if one does. True when it ran one.
  bool work();

 private:
  enum class Phase : uint8_t { Idle, Requested, Running, Done };

  Status listRuns();
  Status format();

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
};

}  // namespace safecracker
