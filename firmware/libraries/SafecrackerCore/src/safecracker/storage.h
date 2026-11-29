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

class Storage {
 public:
  enum class Job : uint8_t {
    None,
    ListRuns,  // the run files in flash and the free room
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
  // Whether the file system mounted. Until this is called with true, no
  // job is accepted and nothing reads flash.
  void setFileSystemReady(bool ready) { fsReady_ = ready; }
  void setWaker(StorageWaker* waker) { waker_ = waker; }
  // Reads the newest checkpoint and tells the run store the angle sensor's
  // counts per turn (0: not known). The Machine calls it once its settings
  // have chosen the angle sensor.
  void begin(uint32_t angleCountsPerRev);

  // Run storage can be used: the file system mounted and attach() gave the
  // run store.
  bool ready() const { return fsReady_ && runs_ != nullptr; }
  // What begin() found. `checkpoint()` holds a record only when the report
  // says CheckpointFound::Valid.
  const CheckpointReport& checkpointReport() const { return report_; }
  const Checkpoint& checkpoint() const { return checkpoint_; }

  // ---- The task that owns the state machine -------------------------------

  // Asks for a job. False, with nothing changed, while another job is in
  // course or its result has not been taken, or when run storage is not
  // ready.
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

  Deps d_;
  RunStore* runs_ = nullptr;
  Checkpoints* checkpoints_ = nullptr;
  StorageWaker* waker_ = nullptr;
  bool fsReady_ = false;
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
