// Saving a run to flash from the state machine: the run's file at Start, a
// save at each save point, and what a failed save leads to
// (docs/firmware/run-storage.md, "What the state machine must call"; design,
// "Saving a run as built").
#include <string>
#include <vector>

#include "helpers.h"
#include "run_file.h"
#include "run_rig.h"
#include "safecracker/checkpoint.h"
#include "safecracker/procedure.h"
#include "safecracker/storage.h"

using safecracker::Checkpoint;
using safecracker::CheckpointFound;
using safecracker::Fault;
using safecracker::RunStatus;
using safecracker::State;
using safecracker::Status;
using test::ParsedRun;
using test::parseRun;
using test::Rig;

using test::expectWhole;
using test::fileOf;
using test::holdsLine;
using test::kRun1;
using test::kRun2;
using test::quietSamples;
using test::stored;
using test::toManualIdle;
using test::toRunIdle;
using test::wheelPack;

namespace {

TEST(RunSave, AStartMakesTheRunsFileWithItsHeader) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  ASSERT_TRUE(
      r.cmd("\"op\":\"start\",\"time\":\"2026-11-29T02:30:00.250-06:00\""))
      << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_file", 100));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(d["run"], 1);
  EXPECT_EQ(d["deleted"], 0);
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));

  const ParsedRun f = fileOf(r, kRun1);
  expectWhole(f);
  for (const char* line :
       {"fw=sim\n", "proto=2\n", "boot_n=1\n", "mode=Manual\n",
        "host_time=2026-11-29T02:30:00.250-06:00\n",
        "robot_us=", "angle=", "angle_cpr=4096\n", "load=", "log=", "sim=1\n",
        "steps_rev=", "set.grad=100\n", "set.run_store=1\n",
        "set.fin_past_mnum=\n", "run=1\n"}) {
    EXPECT_NE(f.info.find(line), std::string::npos) << line << f.info;
  }
  EXPECT_EQ(f.info.find("zero_mdeg"), std::string::npos);  // not set yet
  EXPECT_LT(f.info.size(), safecracker::kRunInfoMax);
  // What led up to Start is in the file: the boot record, and the Start
  // command with the link it came from.
  EXPECT_TRUE(holdsLine(f, "\"code\":\"boot\""));
  EXPECT_TRUE(holdsLine(f, "\"op\":\"start\""));
  // The first checkpoint names the run. A Manual session has nothing to
  // resume.
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.runId, 1u);
  EXPECT_EQ(cp.status, RunStatus::Ended);
  EXPECT_EQ(cp.procedure.len, 0);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
}

TEST(RunSave, AStartTimeThatIsNoDateIsRefused) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  for (const char* bad :
       {"\"now\"", "\"2026-11-29\"", "\"2026-11-29T02:30:00Z\\nfw=x\"", "17",
        "\"2026-11-29 02:30:00.250-06:00\"",
        "\"2026-11-29T02:30:00.250000000000-06:00\""}) {
    EXPECT_FALSE(r.cmd(std::string("\"op\":\"start\",\"time\":") + bad)) << bad;
    EXPECT_EQ(r.lastWhy, "bad_command");
  }
  EXPECT_EQ(r.m().state(), State::Idle);
  // Without a time the run starts, and its header says there was none.
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_NE(fileOf(r, kRun1).info.find("host_time=\n"), std::string::npos);
}

TEST(RunSave, AStopSavesEveryRecordOnce) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":20,\"dir\":1"));
  r.keepAlive(4000);
  EXPECT_EQ(r.count("evt", "save"), 0);  // nothing was due yet
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(d["run"], 1);
  // Nothing resumes a Manual session: its file is finished at the Stop, so
  // the laptop may copy it.
  EXPECT_EQ(d["end"], true);
  EXPECT_FALSE(r.w().runStore.isOpen());
  EXPECT_FALSE(r.w().stepper.enabled());

  const ParsedRun f = fileOf(r, kRun1);
  expectWhole(f);
  EXPECT_GT(f.sampleChunks, 0);
  EXPECT_TRUE(holdsLine(f, "\"op\":\"goto\""));
  EXPECT_TRUE(holdsLine(f, "\"t\":\"done\""));
  EXPECT_TRUE(holdsLine(f, "\"name\":\"Stopping\""));
  // Every sample of the file is the ring's own.
  ASSERT_GT(f.samples.size(), 300u);
  for (const auto& [number, s] : f.samples) {
    safecracker::Sample ring{};
    ASSERT_EQ(r.w().log.read(s.seq, ring), Status::Ok);
    EXPECT_EQ(ring.raw, s.raw);
    EXPECT_EQ(ring.tUs, s.tUs);
    EXPECT_EQ(ring.angleMdeg, s.angleMdeg);
  }
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  EXPECT_EQ(r.w().log.savedThrough(), f.lastRecord);
  EXPECT_TRUE(cp.zeroSet);
  EXPECT_EQ(cp.encCpr, 4096);
  EXPECT_GT(cp.settingCount, 20);
}

TEST(RunSave, ARunSavesAfterEachTrialCombinationAndEndsItsFile) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));  // opens the lock
  r.w().capture.lines.clear();
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_file", 100));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["run"], 2);  // run 1 was the Manual session
  // The first checkpoint is the run at its start, in progress.
  Checkpoint cp = stored(r);
  EXPECT_EQ(cp.runId, 2u);
  EXPECT_EQ(cp.status, RunStatus::InProgress);
  EXPECT_EQ(cp.procedure.version, safecracker::kProcedureBlockVersion);
  EXPECT_EQ(cp.procedure.len, safecracker::kProcedureBlockBytes);
  EXPECT_EQ(cp.procedure.bytes[4], 0);  // the first trial combination is due

  // Each finished combination is a save point, taken in Execute.
  ASSERT_TRUE(r.runUntilEvent("trial", 200000));
  ASSERT_TRUE(r.runUntilEvent("save", 100));
  EXPECT_EQ(r.m().state(), State::Execute);
  cp = stored(r);
  EXPECT_EQ(cp.procedure.bytes[4], 1);  // the second one is due
  EXPECT_EQ(cp.status, RunStatus::InProgress);

  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
  EXPECT_EQ(r.count("evt", "trial"), 3);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(d["end"], true);
  EXPECT_GE(r.count("evt", "save"), 3);
  cp = stored(r);
  EXPECT_EQ(cp.status, RunStatus::Ended);
  EXPECT_EQ(cp.runId, 2u);
  EXPECT_FALSE(r.w().runStore.isOpen());  // the laptop may copy the file

  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  EXPECT_TRUE(holdsLine(f, "\"code\":\"trial\""));
  EXPECT_TRUE(holdsLine(f, "\"name\":\"Completing\""));
  EXPECT_NE(f.info.find("mode=Production\n"), std::string::npos);
  EXPECT_NE(f.info.find("zero_mdeg="), std::string::npos);
  // No move began while a save was in course: no sample of the run is
  // marked as following a gap in a move's first samples... the gap flag is
  // on a sample after each save made with the driver enabled.
  int gaps = 0;
  for (const auto& [number, s] : f.samples) {
    gaps += (s.flags & safecracker::kFlagGap) != 0 ? 1 : 0;
  }
  EXPECT_GE(gaps, 2);
}

// A save point during a save queues one more save. The only save point
// that can come during a save is a fault's (Aborting wants a Last save):
// Holding and Stopping wait for a save in course, and so does the
// procedure before each step, its end among them. The queued Last save
// keeps the run in progress, so it can be resumed after the fault.
TEST(RunSave, AFaultDuringASaveQueuesTheLastSave) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(1500);
  r.w().storageRuns = false;
  const int saves = r.count("evt", "save");
  ASSERT_TRUE(r.cmd("\"op\":\"hold\""));
  // The motor stops, and the hold's save is asked of the Storage task.
  for (int ms = 0; ms < 5000 && !r.w().storage.busy(); ++ms) {
    r.w().step();
  }
  ASSERT_TRUE(r.w().storage.busy());
  ASSERT_EQ(r.m().state(), State::Holding);
  r.w().stepper.pressStopButton();
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 2000));
  EXPECT_EQ(r.count("evt", "save"), saves);
  r.w().storageRuns = true;
  r.w().runMs(500);
  EXPECT_EQ(r.count("evt", "save"), saves + 2);  // the hold's, then Last
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["run"], 2);
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_FALSE(d["end"].as<bool>());
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.runId, 2u);
  EXPECT_EQ(cp.status, RunStatus::InProgress);
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_TRUE(holdsLine(f, "\"code\":\"fault\""));
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  r.w().stepper.releaseStopButton();
  ASSERT_TRUE(r.cmd("\"op\":\"clear\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
}

TEST(RunSave, AHoldSavesAndAStopKeepsTheRunInProgress) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(2000);
  const int before = r.count("evt", "save");
  ASSERT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 3000));
  EXPECT_EQ(r.count("evt", "save"), before + 1);  // Holding saved
  EXPECT_TRUE(r.w().stepper.enabled());
  ASSERT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 1000));
  r.w().runMs(1000);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(d["end"], false);
  // A stopped run can be resumed (run storage step 3): its checkpoint says
  // in progress, and its file stays open.
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.status, RunStatus::InProgress);
  EXPECT_TRUE(r.w().runStore.isOpen());
  expectWhole(fileOf(r, kRun2));
  // After the last save the ring is released again as it fills.
  r.w().runMs((r.w().log.capacity() / 2 + 160) * 1000LL / 80);
  EXPECT_LT(r.w().log.unsavedCount(), r.w().log.capacity() / 2 + 8);
}

// End run: the host's Reset in Production mode (design, "Commands").
TEST(RunSave, ResetEndsTheStoppedRunAndANewStartMakesTheNextFile) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(1500);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  const size_t size2 = r.w().fs.files[kRun2].size();
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  // The run has ended in the checkpoint, and its file took what the ring
  // held since the stop: the Reset command among it.
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_TRUE(d["end"].as<bool>());
  EXPECT_EQ(d["run"], 2);
  EXPECT_EQ(stored(r).status, RunStatus::Ended);
  EXPECT_EQ(stored(r).runId, 2u);
  EXPECT_FALSE(r.w().runStore.isOpen());
  EXPECT_GT(r.w().fs.files[kRun2].size(), size2);
  const ParsedRun f2 = fileOf(r, kRun2);
  expectWhole(f2);
  EXPECT_TRUE(holdsLine(f2, "\"op\":\"reset\""));
  // A run that has ended cannot be resumed.
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "run_ended");
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));

  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_file", 100));
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["run"], 3);
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.runId, 3u);
  EXPECT_EQ(cp.procedure.bytes[4], 0);  // from its first combination again
  const ParsedRun f = fileOf(r, "/run_00000003.scr");
  expectWhole(f);
  EXPECT_TRUE(holdsLine(f, "\"op\":\"start\""));
  EXPECT_EQ(f.records.begin()->first, fileOf(r, kRun2).lastRecord + 1);
}

TEST(RunSave, AFaultSavesTheRunUpToTheFaultRecord) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(1500);
  EXPECT_TRUE(r.w().stepper.isRunning());
  r.m().faultRaised(Fault::Encoder);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  ASSERT_TRUE(r.runUntilEvent("save", 500));
  EXPECT_EQ(r.m().state(), State::Aborted);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_TRUE(holdsLine(f, "\"code\":\"fault\""));
  EXPECT_TRUE(holdsLine(f, "\"name\":\"Aborted\""));
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);  // Clear, then resume
  // A list of runs is taken as before once the save has ended.
  EXPECT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
}

TEST(RunSave, TheSaveRuleSavesWithoutAHoldWhenTheRingIsThreeQuartersUnsaved) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  const uint32_t capacity = r.w().log.capacity();
  r.w().capture.lines.clear();
  // Nothing moves and nothing is commanded: only the samples arrive.
  r.keepAlive(static_cast<int>((capacity * 3 / 4 + 160) * 1000LL / 80));
  EXPECT_EQ(r.count("evt", "save"), 1);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_EQ(r.count("evt", "state"), 0);  // Execute throughout
  EXPECT_LT(r.w().log.unsavedCount(), capacity / 4);
  expectWhole(fileOf(r, kRun1));
  // A move asked for during the save waits: here the save is over.
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":5,\"dir\":1")) << r.lastWhy;
}

TEST(RunSave, AFailedSaveInARunHoldsAndUnholdTriesAgain) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  const uint32_t mark = r.w().log.savedThrough();
  r.w().fs.failOpens = 1;  // the save after the first combination fails
  ASSERT_TRUE(r.runUntilEvent("save", 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], false);
  EXPECT_EQ(d["why"], "save_failed");
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "save_failed");
  EXPECT_EQ(r.w().log.savedThrough(), mark);  // the ring kept the records
  const int saves = r.count("evt", "save");
  r.w().runMs(3000);
  EXPECT_EQ(r.count("evt", "save"), saves);  // no retry until Unhold
  ASSERT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.runUntilEvent("save", 2000));
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(stored(r).procedure.bytes[4], 1);
  expectWhole(fileOf(r, kRun2));
  // A full flash holds with its own cause.
  r.w().fs.capacity = 0;
  ASSERT_TRUE(r.runUntilEvent("save", 200000));
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["why"], "flash_full");
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  ASSERT_TRUE(r.last("evt", "state", d));
  EXPECT_EQ(d["why"], "flash_full");
}

TEST(RunSave, AFailedLastSaveKeepsTheRecordsForTheNextRunsFile) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  r.keepAlive(1000);
  r.w().fs.failOpens = 1;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));  // the stop is not held up
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], false);
  const uint32_t mark = r.w().log.savedThrough();
  // A restart would lose a ring kept in PSRAM, and an update could not
  // read it.
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "log_unsaved");
  EXPECT_FALSE(r.m().updateAllowed());
  // The ring is not released while it holds the run's last records.
  r.w().runMs((r.w().log.capacity() / 2 + 160) * 1000LL / 80);
  EXPECT_EQ(r.w().log.savedThrough(), mark);
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_EQ(f.records.begin()->first, mark + 1);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_TRUE(r.cmd("\"op\":\"restart\"")) << r.lastWhy;
}

// A format deletes the run's file, so its records in the ring wait for
// nothing.
TEST(RunSave, AFormatEndsTheWaitOfTheRecordsLeftInTheRing) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  r.w().fs.failOpens = 1;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "log_unsaved");
  ASSERT_TRUE(r.cmd("\"op\":\"storage_format\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("storage", 1000));
  EXPECT_TRUE(r.cmd("\"op\":\"restart\"")) << r.lastWhy;
}

TEST(RunSave, AFailedSaveInManualModeEndsTheStoringNotTheSession) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  r.w().fs.failOpens = 1;
  const uint32_t capacity = r.w().log.capacity();
  r.keepAlive(static_cast<int>((capacity * 3 / 4 + 160) * 1000LL / 80));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], false);
  EXPECT_EQ(r.m().state(), State::Execute);
  // The session goes on for longer than the ring is: no fault.
  r.keepAlive(static_cast<int>((capacity + 160) * 1000LL / 80));
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.count("evt", "save"), 1);
  EXPECT_TRUE(r.cmd("\"op\":\"goto\",\"to\":5,\"dir\":1")) << r.lastWhy;
}

TEST(RunSave, StartNeedsRunStorageUnlessRunsAreNotStored) {
  Rig r;
  quietSamples(r);
  r.w().storage.setFileSystemState(safecracker::FileSystemState::Damaged);
  toManualIdle(r);
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "no_storage");
  // The setting run_store at 0: the run starts and nothing is stored.
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"run_store\",\"v\":0"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 200000));
  EXPECT_EQ(r.count("evt", "run_file"), 0);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  EXPECT_EQ(r.count("evt", "save"), 0);
  EXPECT_TRUE(r.w().fs.files.empty());
}

TEST(RunSave, StartIsRefusedWhenNoWholeRunFits) {
  Rig r;
  quietSamples(r);
  // Room for one run and the file system's margin, less a stored run that
  // the laptop has not copied yet.
  r.w().fs.capacity =
      safecracker::kRunRoomBytes + safecracker::kFlashMarginBytes + 1000;
  r.w().fs.files["/run_00000007.scr"] = std::vector<uint8_t>(40000, 0);
  toManualIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"runs\""));
  r.w().runMs(50);
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "flash_full");
  EXPECT_EQ(r.m().state(), State::Idle);
  // Once it is copied it may be deleted, and so counts as room.
  r.w().fs.files["/run_00000007.cpy"] = r.w().fs.files["/run_00000007.scr"];
  r.w().fs.files.erase("/run_00000007.scr");
  ASSERT_TRUE(r.cmd("\"op\":\"runs\""));
  r.w().runMs(50);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_file", 100));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(d["run"], 8);  // one above the highest run in flash
  EXPECT_EQ(d["deleted"], 1);
  EXPECT_EQ(r.w().fs.files.count("/run_00000007.cpy"), 0u);
}

TEST(RunSave, AFileThatCannotBeMadeIsAFaultBeforeTheDriverIsEnabled) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  r.w().fs.failOpens = 1;
  ASSERT_TRUE(r.cmd("\"op\":\"start\""));
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  EXPECT_EQ(r.m().fault(), Fault::RunStore);
  EXPECT_FALSE(r.w().stepper.enabled());
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["ok"], false);
  EXPECT_EQ(d["why"], "save_failed");
  EXPECT_TRUE(d["run"].isNull());
  // Clear, Reset, and the next Start makes its file.
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.last("evt", "run_file", d));
  EXPECT_EQ(d["ok"], true);
}

TEST(RunSave, AStopWhileTheFileIsMadeEndsTheRunWithItsFileSaved) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  r.w().storageRuns = false;  // the Storage task has not come to the job
  ASSERT_TRUE(r.cmd("\"op\":\"start\""));
  r.w().runMs(20);
  EXPECT_EQ(r.m().state(), State::Starting);
  EXPECT_FALSE(r.w().stepper.enabled());  // Starting waits for the file
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  r.w().runMs(20);
  EXPECT_EQ(r.m().state(), State::Stopping);  // and so does the stop
  r.w().storageRuns = true;
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_EQ(r.count("evt", "run_file"), 1);
  EXPECT_EQ(r.count("evt", "save"), 1);
  expectWhole(fileOf(r, kRun1));
  // Nothing of it is left waiting: the ring is released again.
  EXPECT_TRUE(r.cmd("\"op\":\"restart\"")) << r.lastWhy;
}

// The new file takes what the ring holds, so nothing of it is released
// while the Storage task makes the file.
TEST(RunSave, TheRingIsNotReleasedWhileTheRunsFileIsMade) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  r.w().storageRuns = false;
  ASSERT_TRUE(r.cmd("\"op\":\"start\""));
  const uint32_t mark = r.w().log.savedThrough();
  const uint32_t capacity = r.w().log.capacity();
  r.w().runMs((capacity / 2 + 160) * 1000LL / 80);
  ASSERT_EQ(r.m().state(), State::Starting);
  ASSERT_GT(r.w().log.unsavedCount(), capacity / 2);
  EXPECT_EQ(r.w().log.savedThrough(), mark);
}

TEST(RunSave, ARobotSettingWaitsForAStorageJob) {
  Rig r;
  quietSamples(r);
  r.toIdle();
  r.w().storageRuns = false;
  ASSERT_TRUE(r.cmd("\"op\":\"runs\""));
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"lc_noise_lim\",\"v\":120"));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"grad\",\"v\":100"));  // run layer
  r.w().storageRuns = true;
  r.w().runMs(50);
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_noise_lim\",\"v\":120"));
}

// A jog held for longer than the ring lasts. Flash is not written while the
// motor turns, so the ring's records go to the run store's buffer and the
// ring takes new ones; the save after the jog writes them all.
TEST(RunSave, AMoveLongerThanTheRingIsStoredWhole) {
  Rig r;
  quietSamples(r);
  r.toManualExecute();
  const uint32_t capacity = r.w().log.capacity();
  const int kSeconds = 130;  // the ring holds 102 s of samples alone
  ASSERT_GT(kSeconds * 80u, capacity);
  for (int i = 0; i < kSeconds * 10; ++i) {
    r.w().send(
        "{\"t\":\"cmd\",\"id\":900,\"op\":\"jog\",\"dir\":1,\"nps\":1.0}");
    r.keepAlive(100);
    ASSERT_EQ(r.m().state(), State::Execute) << "after " << i / 10 << " s";
    ASSERT_TRUE(r.w().stepper.isRunning() || i == 0);
  }
  EXPECT_EQ(r.count("evt", "save"), 0);  // the motor never stood
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_LT(r.w().log.unsavedCount(), capacity);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  const ParsedRun f = fileOf(r, kRun1);
  expectWhole(f);
  EXPECT_GT(f.samples.size(), static_cast<size_t>(kSeconds) * 79);
  EXPECT_EQ(stored(r).lastRecord, f.lastRecord);
}

// The same in a run: a Final turn watched over a whole turn of the dial at
// 0.5 number/s lasts about 200 s.
TEST(RunSave, ALongFinalTurnIsStoredWhole) {
  Rig r(wheelPack());
  quietSamples(r);
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_mnps\",\"v\":500"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[10,20,30]"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("trial", 400000));
  EXPECT_EQ(r.count("evt", "fault"), 0);
  ASSERT_TRUE(r.runUntilEvent("save", 200));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_GT(f.samples.size(), r.w().log.capacity());
}

// On the robot the copy for a long move takes the Storage task some time.
// A move that ends meanwhile is followed by the next one only when the
// task is idle again and the save that is now due has been made.
TEST(RunSave, TheNextMoveWaitsForACopyInCourse) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  // Slow turns: the dialing of one trial combination lasts longer than
  // three quarters of the ring, and the move under way when the copy is
  // asked ends before the last quarter fills (with the Storage task held
  // back here, the ring cannot be given more room). At 0.15 rev/s both
  // hold for the 63 s ring.
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"rapid_mrps\",\"v\":150"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().storageRuns = false;  // the Storage task does not get to its job
  for (int i = 0; i < 120000 && !r.w().storage.busy(); ++i) r.w().step();
  ASSERT_TRUE(r.w().storage.busy());  // the copy was asked for
  ASSERT_TRUE(r.w().stepper.isRunning());
  for (int i = 0; i < 40000 && r.w().stepper.isRunning(); ++i) r.w().step();
  ASSERT_FALSE(r.w().stepper.isRunning());  // the move has ended
  r.w().runMs(500);
  EXPECT_FALSE(r.w().stepper.isRunning());  // and the next one waits
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  r.w().storageRuns = true;
  r.w().runMs(100);
  EXPECT_TRUE(r.w().stepper.isRunning());
  ASSERT_TRUE(r.runUntilEvent("trial", 400000));
  ASSERT_TRUE(r.runUntilEvent("save", 200));
  EXPECT_EQ(r.count("evt", "fault"), 0);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  expectWhole(fileOf(r, kRun2));
}

}  // namespace
