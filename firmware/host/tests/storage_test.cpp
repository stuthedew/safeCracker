// The Storage task's logic and the state machine's use of it: the
// checkpoint read at start-up and the list of runs for the laptop
// (docs/firmware/run-storage.md, "What the state machine must call").
#include "safecracker/storage.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "helpers.h"

using safecracker::CheckpointFound;
using safecracker::FileSystemState;
using safecracker::State;
using safecracker::Status;
using safecracker::Storage;
using test::Rig;

namespace {

// A run file of `bytes` bytes. Only its name and size matter to the list.
void putRun(sim::World& w, uint32_t runId, size_t bytes, bool copied) {
  char path[safecracker::kRunPathBytes];
  if (copied) {
    safecracker::copiedRunPath(runId, path, sizeof(path));
  } else {
    safecracker::runPath(runId, path, sizeof(path));
  }
  w.fs.files[path] = std::vector<uint8_t>(bytes, 0x5A);
}

// Saves `cp` as an earlier start of the robot did.
Status saveCheckpoint(sim::World& w, safecracker::Checkpoint& cp) {
  safecracker::Checkpoints earlier(w.checkpointStore, w.flash, w.stepper);
  auto found = std::make_unique<safecracker::Checkpoint>();
  safecracker::CheckpointReport report{};
  earlier.load(*found, report);
  return earlier.save(cp);
}

// The `run` lines sent since `from`, as "id:bytes:copied".
std::vector<std::string> runLines(Rig& r, size_t from = 0) {
  std::vector<std::string> out;
  JsonDocument doc;
  for (size_t i = from; i < r.w().capture.lines.size(); ++i) {
    if (deserializeJson(doc, r.w().capture.lines[i]) ==
            DeserializationError::Ok &&
        doc["t"] == "evt" && doc["code"] == "run") {
      out.push_back(std::to_string(doc["run"].as<uint32_t>()) + ":" +
                    std::to_string(doc["bytes"].as<uint32_t>()) + ":" +
                    (doc["copied"].as<bool>() ? "1" : "0"));
    }
  }
  return out;
}

// ------------------------------------------------------------ Storage

TEST(Storage, AJobIsAskedForRunByTheStorageTaskAndTakenOnce) {
  sim::World w;
  putRun(w, 1, 1000, true);
  putRun(w, 2, 3000, false);
  w.fs.files["/notes.txt"] = {1, 2, 3};  // not a run file: left out
  w.storage.begin(4096);
  Storage::Job job = Storage::Job::None;
  Status status = Status::IoError;
  EXPECT_FALSE(w.storage.busy());
  EXPECT_FALSE(w.storage.work());  // nothing waits
  EXPECT_FALSE(w.storage.takeResult(job, status));

  ASSERT_TRUE(w.storage.request(Storage::Job::ListRuns));
  EXPECT_TRUE(w.storage.busy());
  EXPECT_FALSE(w.storage.request(Storage::Job::ListRuns));  // one at a time
  EXPECT_FALSE(w.storage.takeResult(job, status));          // not run yet
  EXPECT_TRUE(w.storage.work());
  EXPECT_FALSE(w.storage.work());  // a job runs once
  // The result waits until it is taken, and no new job starts over it.
  EXPECT_TRUE(w.storage.busy());
  EXPECT_FALSE(w.storage.request(Storage::Job::ListRuns));
  ASSERT_TRUE(w.storage.takeResult(job, status));
  EXPECT_EQ(job, Storage::Job::ListRuns);
  EXPECT_EQ(status, Status::Ok);
  EXPECT_FALSE(w.storage.takeResult(job, status));
  EXPECT_FALSE(w.storage.busy());

  ASSERT_EQ(w.storage.runCount(), 2u);
  EXPECT_FALSE(w.storage.moreRuns());
  uint32_t bytes[3] = {0, 0, 0};
  bool copied[3] = {false, false, false};
  for (size_t i = 0; i < 2; ++i) {
    ASSERT_LE(w.storage.run(i).runId, 2u);
    bytes[w.storage.run(i).runId] = w.storage.run(i).bytes;
    copied[w.storage.run(i).runId] = w.storage.run(i).copied;
  }
  EXPECT_EQ(bytes[1], 1000u);
  EXPECT_TRUE(copied[1]);
  EXPECT_EQ(bytes[2], 3000u);
  EXPECT_FALSE(copied[2]);
  EXPECT_EQ(w.storage.freeBytes(), w.fs.capacity - 4003);
}

TEST(Storage, WithoutAFileSystemNoJobIsAcceptedAndNothingIsRead) {
  sim::World w;
  w.storage.setFileSystemState(FileSystemState::Damaged);
  const size_t ops = w.flashPower.ops;
  w.storage.begin(4096);
  EXPECT_EQ(w.storage.checkpointReport().found, CheckpointFound::None);
  EXPECT_FALSE(w.storage.request(Storage::Job::ListRuns));
  EXPECT_FALSE(w.storage.busy());
  EXPECT_EQ(w.flashPower.ops, ops);
}

TEST(Storage, AFormatEmptiesFlashAndStartsTheCheckpointsAgain) {
  sim::World w;
  putRun(w, 1, 1000, false);
  auto cp = std::make_unique<safecracker::Checkpoint>();
  cp->status = safecracker::RunStatus::InProgress;
  cp->runId = 1;
  ASSERT_EQ(saveCheckpoint(w, *cp), Status::Ok);
  w.storage.begin(4096);
  ASSERT_EQ(w.storage.checkpointReport().found, CheckpointFound::Valid);
  EXPECT_EQ(w.storage.fileSystemState(), FileSystemState::Ready);

  ASSERT_TRUE(w.storage.request(Storage::Job::Format));
  EXPECT_TRUE(w.storage.work());
  Storage::Job job = Storage::Job::None;
  Status status = Status::IoError;
  ASSERT_TRUE(w.storage.takeResult(job, status));
  EXPECT_EQ(job, Storage::Job::Format);
  EXPECT_EQ(status, Status::Ok);
  EXPECT_TRUE(w.fs.files.empty());
  EXPECT_EQ(w.storage.fileSystemState(), FileSystemState::Formatted);
  EXPECT_TRUE(w.storage.ready());
  EXPECT_EQ(w.storage.checkpointReport().found, CheckpointFound::None);
  // The checkpoints start again: the next save is generation 1.
  cp->runId = 2;
  ASSERT_EQ(w.checkpoints.save(*cp), Status::Ok);
  EXPECT_EQ(cp->generation, 1u);
}

TEST(Storage, AFormatIsTheWayOutOfAFileSystemThatDoesNotMount) {
  sim::World w;
  w.storage.setFileSystemState(FileSystemState::Damaged);
  w.storage.begin(4096);
  EXPECT_FALSE(w.storage.ready());
  EXPECT_FALSE(w.storage.request(Storage::Job::ListRuns));
  ASSERT_TRUE(w.storage.request(Storage::Job::Format));
  EXPECT_TRUE(w.storage.work());
  Storage::Job job = Storage::Job::None;
  Status status = Status::IoError;
  ASSERT_TRUE(w.storage.takeResult(job, status));
  EXPECT_EQ(status, Status::Ok);
  EXPECT_TRUE(w.storage.ready());
  EXPECT_TRUE(w.storage.request(Storage::Job::ListRuns));
}

TEST(Storage, AFormatThatFailsLeavesRunStorageOff) {
  sim::World w;
  w.storage.begin(4096);
  w.fs.failFormats = 1;
  ASSERT_TRUE(w.storage.request(Storage::Job::Format));
  EXPECT_TRUE(w.storage.work());
  Storage::Job job = Storage::Job::None;
  Status status = Status::Ok;
  ASSERT_TRUE(w.storage.takeResult(job, status));
  EXPECT_EQ(status, Status::IoError);
  EXPECT_EQ(w.storage.fileSystemState(), FileSystemState::Failed);
  EXPECT_FALSE(w.storage.ready());
  EXPECT_STREQ(safecracker::fileSystemStateName(w.storage.fileSystemState()),
               "failed");
}

TEST(Storage, BeginReadsTheNewestCheckpoint) {
  sim::World w;
  safecracker::Checkpoint cp{};
  cp.status = safecracker::RunStatus::InProgress;
  cp.runId = 7;
  ASSERT_EQ(saveCheckpoint(w, cp), Status::Ok);
  cp.status = safecracker::RunStatus::Ended;
  ASSERT_EQ(saveCheckpoint(w, cp), Status::Ok);
  w.storage.begin(4096);
  ASSERT_EQ(w.storage.checkpointReport().found, CheckpointFound::Valid);
  EXPECT_EQ(w.storage.checkpoint().runId, 7u);
  EXPECT_EQ(w.storage.checkpoint().status, safecracker::RunStatus::Ended);
}

// ------------------------------------------------- the state machine

TEST(RunList, HelloReportsRunStorageAsStartUpFoundIt) {
  Rig none;
  none.toIdle();
  none.w().send("{\"t\":\"hello\",\"proto\":1}");
  JsonDocument doc;
  ASSERT_TRUE(none.last("evt", "storage", doc));
  EXPECT_TRUE(doc["fs"].as<bool>());
  EXPECT_EQ(doc["ck"], "none");
  EXPECT_FALSE(doc["ck_other_bad"].as<bool>());
  EXPECT_TRUE(doc["run"].isNull());
  EXPECT_TRUE(doc["ended"].isNull());

  Rig saved;
  safecracker::Checkpoint cp{};
  cp.status = safecracker::RunStatus::InProgress;
  cp.runId = 12;
  ASSERT_EQ(saveCheckpoint(saved.w(), cp), Status::Ok);
  // The other copy is torn, as a power cut during its save leaves it.
  saved.w().fs.files["/ckpt1.bin"] = {1, 2, 3};
  // A run in progress: the robot waits in Stopped for Resume or End run.
  saved.m().begin(safecracker::ResetReason::PowerOn);
  saved.w().runMs(500);
  EXPECT_EQ(saved.m().state(), safecracker::State::Stopped);
  saved.w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(saved.last("evt", "storage", doc));
  EXPECT_EQ(doc["ck"], "valid");
  EXPECT_TRUE(doc["ck_other_bad"].as<bool>());
  EXPECT_EQ(doc["run"], 12);
  EXPECT_FALSE(doc["ended"].as<bool>());

  Rig unmounted;
  unmounted.w().storage.setFileSystemState(FileSystemState::Damaged);
  unmounted.toIdle();
  unmounted.w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(unmounted.last("evt", "storage", doc));
  EXPECT_FALSE(doc["fs"].as<bool>());
  EXPECT_EQ(doc["ck"], "none");
  EXPECT_EQ(doc["fs_state"], "damaged");
  EXPECT_FALSE(unmounted.cmd("\"op\":\"runs\""));
  EXPECT_EQ(unmounted.lastWhy, "no_storage");
}

// ------------------------------------------------------- storage_format

TEST(StorageFormat, EmptiesFlashAndReportsStorageAgain) {
  Rig r;
  putRun(r.w(), 3, 2048, false);
  auto cp = std::make_unique<safecracker::Checkpoint>();
  cp->status = safecracker::RunStatus::InProgress;
  cp->runId = 3;
  ASSERT_EQ(saveCheckpoint(r.w(), *cp), Status::Ok);
  r.m().begin(safecracker::ResetReason::PowerOn);
  r.w().runMs(500);  // Stopped: the run is in progress
  JsonDocument before;
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(r.last("evt", "storage", before));
  ASSERT_EQ(before["ck"], "valid");
  EXPECT_EQ(before["fs_state"], "ready");
  const size_t from = r.w().capture.lines.size();
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  r.w().runMs(50);
  JsonDocument doc;
  bool reported = false;
  for (size_t i = from; i < r.w().capture.lines.size(); ++i) {
    if (deserializeJson(doc, r.w().capture.lines[i]) ==
            DeserializationError::Ok &&
        doc["t"] == "evt" && doc["code"] == "storage") {
      reported = true;
      break;
    }
  }
  ASSERT_TRUE(reported);
  EXPECT_TRUE(doc["fs"].as<bool>());
  EXPECT_EQ(doc["fs_state"], "formatted");
  EXPECT_EQ(doc["ck"], "none");
  EXPECT_TRUE(doc["run"].isNull());
  EXPECT_TRUE(r.w().fs.files.empty());
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_EQ(doc["n"], 0);
}

TEST(StorageFormat, MountsAFileSystemThatDidNot) {
  Rig r;
  r.w().storage.setFileSystemState(FileSystemState::Damaged);
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  r.w().runMs(50);
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "storage", doc));
  EXPECT_TRUE(doc["fs"].as<bool>());
  EXPECT_EQ(doc["fs_state"], "formatted");
  EXPECT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
}

TEST(StorageFormat, AFormatThatFailsIsReported) {
  Rig r;
  r.toIdle();
  r.w().fs.failFormats = 1;
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  r.w().runMs(50);
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "storage", doc));
  EXPECT_FALSE(doc["fs"].as<bool>());
  EXPECT_EQ(doc["fs_state"], "failed");
  // A second try is the way out, as after a mount that failed.
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  r.w().runMs(50);
  ASSERT_TRUE(r.last("evt", "storage", doc));
  EXPECT_EQ(doc["fs_state"], "formatted");
}

TEST(StorageFormat, IsRefusedWhileAJobRunsAndSoIsARestart) {
  Rig r;
  putRun(r.w(), 1, 100, false);
  r.toIdle();
  r.w().storageRuns = false;  // the Storage task is held back
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  EXPECT_FALSE(r.cmd("\"op\":\"storage_format\""));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));  // a job is not cut short
  EXPECT_EQ(r.lastWhy, "busy");
  r.w().storageRuns = true;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  EXPECT_FALSE(r.w().fs.files.empty());
}

TEST(StorageFormat, IsRefusedWhileTheDriverIsEnabled) {
  Rig r;
  putRun(r.w(), 1, 100, false);
  r.toManualExecute();
  EXPECT_FALSE(r.cmd("\"op\":\"storage_format\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  r.w().runMs(20);
  EXPECT_FALSE(r.w().fs.files.empty());
}

TEST(StorageFormat, AHelloDuringTheFormatIsAnsweredWhenItHasEnded) {
  Rig r;
  r.toIdle();
  r.w().storageRuns = false;
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  const size_t from = r.w().capture.lines.size();
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  r.w().runMs(20);
  JsonDocument doc;
  for (size_t i = from; i < r.w().capture.lines.size(); ++i) {
    ASSERT_EQ(deserializeJson(doc, r.w().capture.lines[i]),
              DeserializationError::Ok);
    EXPECT_FALSE(doc["t"] == "evt" && doc["code"] == "storage")
        << r.w().capture.lines[i];
  }
  r.w().storageRuns = true;
  r.w().runMs(20);
  ASSERT_TRUE(r.last("evt", "storage", doc));
  EXPECT_EQ(doc["fs_state"], "formatted");
}

TEST(RunList, RunsListsEachRunFileAndClosesWithTheCount) {
  Rig r;
  putRun(r.w(), 3, 2048, false);
  putRun(r.w(), 2, 500000, true);
  r.toIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  std::vector<std::string> lines = runLines(r);
  std::sort(lines.begin(), lines.end());
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "2:500000:1");
  EXPECT_EQ(lines[1], "3:2048:0");
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_TRUE(doc["ok"].as<bool>());
  EXPECT_EQ(doc["n"], 2);
  EXPECT_FALSE(doc["more"].as<bool>());
  EXPECT_EQ(doc["free"].as<uint32_t>(), r.w().fs.capacity - 502048);
  // The closing line comes after the runs.
  EXPECT_NE(r.w().capture.lines.back().find("\"code\":\"runs\""),
            std::string::npos);
}

TEST(RunList, AnEmptyFlashGivesTheClosingLineAlone) {
  Rig r;
  r.toIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  EXPECT_TRUE(runLines(r).empty());
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_TRUE(doc["ok"].as<bool>());
  EXPECT_EQ(doc["n"], 0);
}

TEST(RunList, IsRefusedWhileTheDriverIsEnabled) {
  Rig r;
  r.toManualExecute();
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_FALSE(r.w().storage.busy());
}

TEST(RunList, IsAcceptedInStoppedAbortedAndIdle) {
  Rig r;
  r.toIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));

  Rig aborted;
  aborted.w().angle.magnetOk = false;
  aborted.m().begin(safecracker::ResetReason::PowerOn);
  aborted.w().runMs(300);
  ASSERT_EQ(aborted.m().state(), State::Aborted);
  EXPECT_TRUE(aborted.cmd("\"op\":\"runs\"")) << aborted.lastWhy;
  ASSERT_TRUE(aborted.runUntilEvent("runs", 50));
}

TEST(RunList, StartAndASecondListWaitForTheJob) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.w().storageRuns = false;  // the Storage task has not got to the job yet
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  r.w().runMs(5);
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  EXPECT_EQ(r.lastWhy, "busy");
  // Starting would enable the driver while flash is read.
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_EQ(r.m().state(), State::Idle);
  EXPECT_EQ(r.count("evt", "runs"), 0);
  r.w().storageRuns = true;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

TEST(RunList, ALongListGoesOutInPortionsTheLinkHasRoomFor) {
  Rig r;
  for (uint32_t id = 1; id <= safecracker::kMaxRuns; ++id) {
    putRun(r.w(), id, 100 + id, id % 2 == 0);
  }
  r.toIdle();
  r.w().loadCellRuns = false;  // no live samples between the portions
  r.w().runMs(20);
  const size_t queue = safecracker::kOutboundQueueBytes - 1;
  r.w().capture.roomBytes = queue;
  const size_t from = r.w().capture.lines.size();
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  int passes = 0;
  for (; r.count("evt", "runs") == 0 && passes < 100; ++passes) {
    r.w().runMs(1);
    // The reserve stays free for the answer to another message.
    EXPECT_GE(r.w().capture.roomBytes, safecracker::kAnswerReserveBytes);
    if (passes % 3 == 2) {
      r.w().capture.roomBytes = queue;  // the sending task has caught up
    }
  }
  EXPECT_GT(passes, 3);  // one portion did not hold the whole list
  const std::vector<std::string> lines = runLines(r, from);
  ASSERT_EQ(lines.size(), safecracker::kMaxRuns);
  std::set<std::string> distinct(lines.begin(), lines.end());
  EXPECT_EQ(distinct.size(), safecracker::kMaxRuns);  // each run once
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_EQ(doc["n"], static_cast<int>(safecracker::kMaxRuns));
  EXPECT_FALSE(doc["more"].as<bool>());
}

TEST(RunList, MoreRunFilesThanTheListHoldsAreFlagged) {
  Rig r;
  for (uint32_t id = 1; id <= safecracker::kMaxRuns + 1; ++id) {
    putRun(r.w(), id, 10, false);
  }
  r.toIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_TRUE(doc["ok"].as<bool>());
  EXPECT_EQ(doc["n"], static_cast<int>(safecracker::kMaxRuns));
  EXPECT_TRUE(doc["more"].as<bool>());
}

TEST(RunList, AHelloEndsAListInCourse) {
  Rig r;
  putRun(r.w(), 1, 10, false);
  r.toIdle();
  r.w().storageRuns = false;
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  r.w().send("{\"t\":\"hello\",\"proto\":1}");  // a new session
  r.w().storageRuns = true;
  r.w().runMs(20);
  EXPECT_EQ(r.count("evt", "run"), 0);
  EXPECT_EQ(r.count("evt", "runs"), 0);
  // The job's result was taken, so the next list is accepted.
  EXPECT_FALSE(r.w().storage.busy());
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  EXPECT_EQ(r.count("evt", "run"), 1);
}

TEST(RunList, ADirectoryThatCannotBeReadEndsWithOkFalse) {
  Rig r;
  putRun(r.w(), 1, 10, false);
  r.toIdle();
  r.w().fs.failLists = 1;  // a flash read error
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  EXPECT_EQ(r.count("evt", "run"), 0);
  JsonDocument doc;
  ASSERT_TRUE(r.last("evt", "runs", doc));
  EXPECT_FALSE(doc["ok"].as<bool>());
  EXPECT_EQ(doc["n"], 0);
  EXPECT_FALSE(doc["more"].as<bool>());
  EXPECT_EQ(doc["free"], 0);
}

}  // namespace
