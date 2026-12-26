// Resume and End run from the state machine: a run that was stopped, met a
// fault or lost power goes on from its checkpoint, or is ended
// (docs/firmware/run-storage.md, "Resume"; design, "Resume as built").
#include <string>
#include <vector>

#include "helpers.h"
#include "run_file.h"
#include "run_rig.h"
#include "safecracker/checkpoint.h"
#include "safecracker/storage.h"

using safecracker::Checkpoint;
using safecracker::Fault;
using safecracker::ResetReason;
using safecracker::RunStatus;
using safecracker::State;
using test::expectWhole;
using test::fileOf;
using test::holdsLine;
using test::kRun2;
using test::ParsedRun;
using test::quietSamples;
using test::Rig;
using test::stored;
using test::toRunIdle;
using test::wheelPack;

namespace {

// A run of three trial combinations, the last of which opens the lock, as
// far as Execute. It is run 2: the Manual session that set the dial
// position was run 1.
void startRun(Rig& r) {
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
}

// The run as far as the save after its first trial combination: the motor
// stands, and the dial is where the checkpoint says it is.
void toFirstSave(Rig& r) {
  startRun(r);
  ASSERT_TRUE(r.runUntilEvent("trial", 200000));
  ASSERT_TRUE(r.runUntilEvent("save", 100));
  ASSERT_EQ(stored(r).procedure.bytes[4], 1);  // the second one is due
}

// The `n` and `opened` of every `trial` event sent, in order.
std::vector<std::string> trials(Rig& r) {
  std::vector<std::string> out;
  JsonDocument d;
  for (const auto& line : r.w().capture.lines) {
    if (deserializeJson(d, line) == DeserializationError::Ok &&
        d["t"] == "evt" && d["code"] == "trial") {
      std::string s;
      serializeJson(d["n"], s);
      out.push_back(s + (d["opened"].as<bool>() ? " opened" : " closed"));
    }
  }
  return out;
}

// The same robot after a power cut, started again and given half a second.
std::unique_ptr<Rig> powerCycled(Rig& before, bool ringKept = true,
                                 ResetReason why = ResetReason::PowerOn) {
  auto r = std::make_unique<Rig>(before, ringKept);
  quietSamples(*r);
  r->m().begin(why);
  r->w().runMs(500);
  return r;
}

// Sets the dial position to the true one in a Manual session, from Stopped
// in Production mode and back to it.
void setDialPosition(Rig& r) {
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  if (!r.m().settings().isSet(safecracker::Key::Graduations)) {
    // After a restart the run's settings are at their defaults until a
    // resume puts them back. The host sends the lock profile again, as it
    // does before any Manual session.
    r.runSettings();
  }
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  double turn = fmod(r.w().angle.dialDeg, 360.0);
  if (turn < 0) turn += 360.0;
  const std::string n = std::to_string(turn / 3.6);  // 100 numbers a turn
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":" + n)) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"production\""));
}

TEST(RunResume, AStoppedRunGoesOnFromItsCheckpoint) {
  Rig r(wheelPack());
  toFirstSave(r);
  r.w().runMs(4000);  // into the second combination
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  r.w().capture.lines.clear();

  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  EXPECT_EQ(r.m().state(), State::Resetting);
  ASSERT_TRUE(r.runUntilEvent("run_resume", 2000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_resume", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_EQ(d["run"], 2);
  // The dial position of this start-up is still in force.
  EXPECT_TRUE(d["zero_set"].as<bool>());
  EXPECT_FALSE(d["gap"].as<bool>());
  // Reset, then Start, issued by the robot itself.
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_EQ(r.count("evt", "run_file"), 0);  // the run's file is not new

  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
  // The first combination was finished and is not dialed again.
  EXPECT_EQ(trials(r), (std::vector<std::string>{"[40,50,60] closed",
                                                 "[35,80,53] opened"}));
  EXPECT_EQ(r.count("evt", "fault"), 0);
  const Checkpoint cp = stored(r);
  EXPECT_EQ(cp.runId, 2u);
  EXPECT_EQ(cp.status, RunStatus::Ended);
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  EXPECT_TRUE(holdsLine(f, "\"op\":\"run_resume\""));
  EXPECT_TRUE(holdsLine(f, "\"code\":\"run_resume\""));
  EXPECT_EQ(r.w().fs.files.count("/run_00000003.scr"), 0u);
}

// A run that goes on has its file already, so it needs no room for a whole
// new run (Machine::storageRefusal).
TEST(RunResume, ARunGoesOnWhenFlashHasNoRoomForANewOne) {
  Rig r(wheelPack());
  toFirstSave(r);
  size_t used = 0;
  for (const auto& [name, bytes] : r.w().fs.files) used += bytes.size();
  r.w().fs.capacity = used + safecracker::kFlashMarginBytes + 1000000;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  ASSERT_FALSE(r.w().storage.roomForRun());
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 5000));
  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_EQ(stored(r).runId, 2u);
  expectWhole(fileOf(r, kRun2));
}

// The same lock, the same list: a run cut by a power loss between two
// combinations ends as the run that was not cut does.
TEST(RunResume, AfterAPowerCutTheRunEndsAsTheUncutRunDoes) {
  Rig whole(wheelPack());
  startRun(whole);
  ASSERT_TRUE(whole.w().runUntil(State::Complete, 600000));
  const std::vector<std::string> want = trials(whole);
  ASSERT_EQ(want.size(), 3u);

  Rig a(wheelPack());
  toFirstSave(a);
  std::vector<std::string> got = trials(a);
  auto b = powerCycled(a);
  // "Power-on with a run in progress: Stopped, with Resume and End run
  // offered" (design, "Initial state").
  EXPECT_EQ(b->m().state(), State::Stopped);
  JsonDocument d;
  b->w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(b->last("evt", "storage", d));
  EXPECT_EQ(d["run"], 2);
  EXPECT_FALSE(d["ended"].as<bool>());
  // What the ring still held went into the run's file: this start's boot
  // record among it.
  ASSERT_TRUE(b->last("evt", "save", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_FALSE(d["end"].as<bool>());
  EXPECT_EQ(stored(*b).status, RunStatus::InProgress);

  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  // The dial position comes from the checkpoint and the angle sensor.
  EXPECT_FALSE(d["zero_set"].as<bool>());
  EXPECT_LE(abs(d["moved_mdeg"].as<int>()), 100);
  ASSERT_TRUE(b->w().runUntil(State::Complete, 600000));
  for (const auto& t : trials(*b)) got.push_back(t);
  EXPECT_EQ(got, want);
  EXPECT_EQ(b->count("evt", "fault"), 0);

  const ParsedRun f = fileOf(*b, kRun2);
  expectWhole(f);
  int boots = 0;
  for (const auto& [number, rec] : f.records) {
    if (!rec.sample && rec.text.find("\"code\":\"boot\"") != std::string::npos)
      ++boots;
  }
  // The record of the start after the cut. The one before the run is in
  // the file of the Manual session that set the dial position.
  EXPECT_EQ(boots, 1);
  EXPECT_EQ(stored(*b).status, RunStatus::Ended);
}

// The decision of 28 Nov: "Set zero, then resume". A cut during a move
// leaves the dial away from where the last save saw it.
TEST(RunResume, ADialThatMovedIsRefusedUntilItsPositionIsSet) {
  Rig a(wheelPack());
  toFirstSave(a);
  a.w().runMs(4000);  // the dial is turning toward the second combination
  ASSERT_TRUE(a.w().stepper.isRunning());
  auto b = powerCycled(a);
  ASSERT_EQ(b->m().state(), State::Stopped);
  // `hello` carries the count of the robot's starts, so the host can tell
  // this restart from a reconnect.
  JsonDocument d;
  a.w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(a.last("hello", nullptr, d));
  const uint32_t before = d["boot_n"].as<uint32_t>();
  EXPECT_GE(before, 1u);
  b->w().send("{\"t\":\"hello\",\"proto\":1}");
  ASSERT_TRUE(b->last("hello", nullptr, d));
  EXPECT_EQ(d["boot_n"].as<uint32_t>(), before + 1);

  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  EXPECT_FALSE(d["ok"].as<bool>());
  EXPECT_EQ(d["why"], "dial_moved");
  EXPECT_EQ(d["run"], 2);
  ASSERT_TRUE(b->w().runUntil(State::Stopped, 2000));
  EXPECT_FALSE(b->w().stepper.enabled());
  EXPECT_EQ(stored(*b).status, RunStatus::InProgress);

  // A Manual session jogs or sets the dial position. It leaves the run in
  // progress and makes no file of its own.
  const size_t files = b->w().fs.files.size();
  const int saves = b->count("evt", "save");
  setDialPosition(*b);
  EXPECT_EQ(b->w().fs.files.size(), files);
  EXPECT_EQ(b->count("evt", "run_file"), 0);
  // And it sends no `save`: the dashboard takes a `save` with the run's
  // number and "end":true as the end of the run.
  EXPECT_EQ(b->count("evt", "save"), saves);
  EXPECT_EQ(stored(*b).status, RunStatus::InProgress);
  EXPECT_EQ(stored(*b).runId, 2u);

  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  EXPECT_TRUE(d["zero_set"].as<bool>());
  EXPECT_TRUE(d["moved_mdeg"].isNull());
  ASSERT_TRUE(b->w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(*b), (std::vector<std::string>{"[40,50,60] closed",
                                                  "[35,80,53] opened"}));
  // The cut came during a move, so the file names the records the ring's
  // stage buffer lost only if the move had outlasted the ring: it had not.
  expectWhole(fileOf(*b, kRun2));
}

// The ring is lost in one power cut, and the robot starts once more before
// the resume, this time with the ring it formatted kept (FRAM). The save at
// the first restart put the new ring's id into the checkpoint, so only the
// checkpoint's own mark still says that records were lost.
TEST(RunResume, ARingLostIsStillReportedAfterAnotherRestart) {
  Rig a(wheelPack());
  toFirstSave(a);
  auto b = powerCycled(a, false);
  ASSERT_EQ(b->m().state(), State::Stopped);
  EXPECT_TRUE(stored(*b).ringLost);
  auto c = powerCycled(*b);
  ASSERT_EQ(c->m().state(), State::Stopped);
  ASSERT_TRUE(c->cmd("\"op\":\"run_resume\"")) << c->lastWhy;
  ASSERT_TRUE(c->runUntilEvent("run_resume", 2000));
  JsonDocument d;
  ASSERT_TRUE(c->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  EXPECT_TRUE(d["gap"].as<bool>());
  // The run's next save takes the mark out of the checkpoint.
  ASSERT_TRUE(c->w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(c->runUntilEvent("save", 60000));
  EXPECT_FALSE(stored(*c).ringLost);
  ASSERT_TRUE(c->w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(*c).size(), 2u);
}

// A sample ring that does not survive a power cut (no FRAM): the records
// after the last save are lost, the file says so, and the run goes on.
TEST(RunResume, ARingLostInThePowerCutLeavesAGapAndTheRunGoesOn) {
  Rig a(wheelPack());
  toFirstSave(a);
  auto b = powerCycled(a, false);
  ASSERT_EQ(b->m().state(), State::Stopped);
  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  EXPECT_TRUE(d["gap"].as<bool>());
  // The loss is reported once. A second resume of the same run, after
  // saves into the new ring, has no gap.
  ASSERT_TRUE(b->w().runUntil(State::Execute, 3000));
  b->w().runMs(4000);
  ASSERT_TRUE(b->cmd("\"op\":\"stop\""));
  ASSERT_TRUE(b->w().runUntil(State::Stopped, 5000));
  b->w().capture.lines.clear();
  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  EXPECT_FALSE(d["gap"].as<bool>());
  ASSERT_TRUE(b->w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(*b).size(), 2u);
  const ParsedRun f = fileOf(*b, kRun2);
  EXPECT_EQ(f.badChunks, 0);
  EXPECT_EQ(f.dupes, 0);
  EXPECT_EQ(f.rings, 2);  // the records of the new ring carry its id
  EXPECT_EQ(stored(*b).status, RunStatus::Ended);
}

// The run setting auto_resume: "the one case where motion starts without a
// command" (design, "Initial state").
TEST(RunResume, AutoResumeGoesOnWithoutACommand) {
  Rig a(wheelPack());
  quietSamples(a);
  toRunIdle(a);
  ASSERT_TRUE(a.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(a.cmd("\"op\":\"set\",\"k\":\"auto_resume\",\"v\":1"));
  ASSERT_TRUE(a.cmd("\"op\":\"start\"")) << a.lastWhy;
  ASSERT_TRUE(a.runUntilEvent("trial", 200000));
  ASSERT_TRUE(a.runUntilEvent("save", 100));

  auto b = std::make_unique<Rig>(a, true);
  quietSamples(*b);
  b->m().begin(ResetReason::PowerOn);
  ASSERT_TRUE(b->runUntilEvent("run_resume", 3000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  ASSERT_TRUE(b->w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(*b).size(), 2u);

  // Without the setting the robot waits, and a restart that is a fault
  // (a watchdog reset) never resumes by itself.
  Rig c(wheelPack());
  quietSamples(c);
  toRunIdle(c);
  ASSERT_TRUE(c.cmd("\"op\":\"set\",\"k\":\"auto_resume\",\"v\":1"));
  ASSERT_TRUE(c.cmd("\"op\":\"start\"")) << c.lastWhy;
  ASSERT_TRUE(c.runUntilEvent("trial", 200000));
  ASSERT_TRUE(c.runUntilEvent("save", 100));
  auto e = powerCycled(c, true, ResetReason::Watchdog);
  e->w().runMs(3000);
  EXPECT_EQ(e->m().state(), State::Aborted);
  EXPECT_EQ(e->count("evt", "run_resume"), 0);
  // Clear, then Resume as after any fault.
  ASSERT_TRUE(e->cmd("\"op\":\"clear\""));
  ASSERT_TRUE(e->w().runUntil(State::Stopped, 2000));
  e->w().runMs(1000);
  EXPECT_EQ(e->m().state(), State::Stopped);
  ASSERT_TRUE(e->cmd("\"op\":\"run_resume\"")) << e->lastWhy;
  ASSERT_TRUE(e->w().runUntil(State::Execute, 5000));
}

// A fault before the automatic resume has run cancels it: after a fault,
// Resume is the operator's command, so Clear leaves the robot in Stopped.
// Here the Stop button is pressed as the robot powers up.
TEST(RunResume, AFaultBeforeTheAutoResumeCancelsIt) {
  Rig a(wheelPack());
  quietSamples(a);
  toRunIdle(a);
  ASSERT_TRUE(a.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(a.cmd("\"op\":\"set\",\"k\":\"auto_resume\",\"v\":1"));
  ASSERT_TRUE(a.cmd("\"op\":\"start\"")) << a.lastWhy;
  ASSERT_TRUE(a.runUntilEvent("trial", 200000));
  ASSERT_TRUE(a.runUntilEvent("save", 100));

  auto b = std::make_unique<Rig>(a, true);
  quietSamples(*b);
  b->w().stepper.pressStopButton();
  b->m().begin(ResetReason::PowerOn);
  ASSERT_TRUE(b->w().runUntil(State::Aborted, 2000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "fault", d));
  EXPECT_EQ(d["fault"], "stop_button");
  b->w().runMs(2000);  // the ring's records go into the run's file
  b->w().stepper.releaseStopButton();
  ASSERT_TRUE(b->cmd("\"op\":\"clear\"")) << b->lastWhy;
  ASSERT_TRUE(b->w().runUntil(State::Stopped, 2000));
  b->w().runMs(3000);
  EXPECT_EQ(b->m().state(), State::Stopped);
  EXPECT_EQ(b->count("evt", "run_resume"), 0);
  // Resume is still offered.
  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->w().runUntil(State::Execute, 5000));
}

TEST(RunResume, IsRefusedWhereThereIsNothingToResume) {
  Rig r(wheelPack());
  quietSamples(r);
  r.toIdle();
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");  // Idle
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "no_checkpoint");
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");  // Manual mode

  Rig unmounted;
  unmounted.w().storage.setFileSystemState(
      safecracker::FileSystemState::Damaged);
  unmounted.toIdle();
  ASSERT_TRUE(unmounted.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(unmounted.w().runUntil(State::Stopped, 1000));
  EXPECT_FALSE(unmounted.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(unmounted.lastWhy, "no_storage");
}

// A run whose file is gone cannot go on. End run still ends it, so that it
// is not offered at every start.
TEST(RunResume, AMissingRunFileIsRefusedAndEndRunStillEndsTheRun) {
  Rig a(wheelPack());
  toFirstSave(a);
  a.w().fs.files.erase(kRun2);
  auto b = powerCycled(a);
  ASSERT_EQ(b->m().state(), State::Stopped);
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "save", d));  // the ring's records had no file
  EXPECT_FALSE(d["ok"].as<bool>());
  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  EXPECT_FALSE(d["ok"].as<bool>());
  EXPECT_EQ(d["why"], "run_file_missing");
  ASSERT_TRUE(b->w().runUntil(State::Stopped, 2000));
  // The run's settings were not put back: a refused resume changes none.
  EXPECT_FALSE(b->m().settings().isSet(safecracker::Key::CrMidMnum));

  ASSERT_TRUE(b->cmd("\"op\":\"reset\""));
  ASSERT_TRUE(b->w().runUntil(State::Idle, 2000));
  EXPECT_EQ(stored(*b).status, RunStatus::Ended);
  ASSERT_TRUE(b->cmd("\"op\":\"stop\""));
  ASSERT_TRUE(b->w().runUntil(State::Stopped, 1000));
  EXPECT_FALSE(b->cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(b->lastWhy, "run_ended");
}

// The checks pass, and the Start that follows is refused: the run stays in
// progress and the robot is back in Stopped.
TEST(RunResume, ARefusedStartLeavesTheRunInProgress) {
  Rig r(wheelPack());
  toFirstSave(r);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  // A robot setting that Start needs is taken away while the run waits.
  // Settings change in Idle, which a Manual session reaches without ending
  // the run.
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"unset\",\"k\":\"lc_cnt_per_mnm\"")) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"production\""));
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_resume", 2000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_resume", d));
  EXPECT_FALSE(d["ok"].as<bool>());
  EXPECT_EQ(d["why"], "not_set:lc_cnt_per_mnm");
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  EXPECT_FALSE(r.w().stepper.enabled());
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  // With the setting back the run goes on.
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_cnt_per_mnm\",\"v\":17000"));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"production\""));
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 5000));
}

// Stop during the resume gives it up; the run can be resumed again.
TEST(RunResume, AStopDuringTheChecksGivesTheResumeUp) {
  Rig r(wheelPack());
  toFirstSave(r);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  r.w().runMs(100);  // in the self-test
  ASSERT_EQ(r.m().state(), State::Resetting);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  r.w().runMs(2000);
  EXPECT_EQ(r.m().state(), State::Stopped);
  EXPECT_EQ(r.count("evt", "run_resume"), 0);
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 5000));
}

// The answer of a resume that was given up comes during a later Reset. That
// Reset is End run, and the answer does not turn it into a resume.
TEST(RunResume, AnAnswerThatComesAfterAStopDoesNotResume) {
  Rig r(wheelPack());
  toFirstSave(r);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  r.w().storageRuns = false;  // the Storage task is held back
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  r.w().runMs(2000);
  ASSERT_EQ(r.m().state(), State::Resetting);
  ASSERT_EQ(r.w().storage.job(), safecracker::Storage::Job::Resume);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  r.w().runMs(2000);
  ASSERT_EQ(r.m().state(), State::Resetting);
  r.w().storageRuns = true;
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  r.w().runMs(1000);
  EXPECT_EQ(r.m().state(), State::Idle);
  EXPECT_EQ(r.count("evt", "run_resume"), 0);
  EXPECT_EQ(stored(r).status, RunStatus::Ended);
}

// A run that met a fault goes on after Clear ("Resume, after a stop or a
// fault", design, "Commands").
TEST(RunResume, ARunThatMetAFaultGoesOnAfterClear) {
  Rig r(wheelPack());
  toFirstSave(r);
  r.w().runMs(3000);
  r.m().faultRaised(Fault::Encoder);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 2000));
  r.w().runMs(500);  // the save after the fault
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(r).size(), 3u);
  expectWhole(fileOf(r, kRun2));
}

// A stall or a hard stop in a run may have let the dial holder slip, so the
// save after the fault stores no dial position, and the resume waits for
// Set zero: before Clear, after it, and after a power cut.
TEST(RunResume, AStallInARunNeedsSetZeroBeforeTheResume) {
  Rig r(wheelPack());
  toFirstSave(r);
  r.w().runMs(3000);
  r.m().faultRaised(Fault::FollowingError);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 2000));
  r.w().runMs(500);  // the save after the fault
  EXPECT_EQ(stored(r).status, RunStatus::InProgress);
  EXPECT_FALSE(stored(r).zeroSet);
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");

  // The same after a power cut: only the checkpoint remembers it.
  auto b = powerCycled(r);
  ASSERT_EQ(b->m().state(), State::Stopped);
  EXPECT_FALSE(b->cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(b->lastWhy, "dial_position_lost");
  setDialPosition(*b);
  ASSERT_TRUE(b->cmd("\"op\":\"run_resume\"")) << b->lastWhy;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 2000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  ASSERT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
  EXPECT_TRUE(d["zero_set"].as<bool>());
  ASSERT_TRUE(b->w().runUntil(State::Complete, 600000));
  // The first combination was finished before the fault.
  EXPECT_EQ(trials(*b), (std::vector<std::string>{"[40,50,60] closed",
                                                  "[35,80,53] opened"}));
  expectWhole(fileOf(*b, kRun2));
}

// A Manual session while a run waits saves no checkpoint. A stall in it
// still holds the resume until Set zero.
TEST(RunResume, AStallInTheManualSessionBeforeAResumeNeedsSetZero) {
  Rig r(wheelPack());
  toFirstSave(r);
  r.w().runMs(3000);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.m().faultRaised(Fault::TorqueLimit);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 2000));
  r.w().runMs(500);
  EXPECT_TRUE(stored(r).zeroSet);  // nothing saved in the session
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"production\""));
  EXPECT_FALSE(r.cmd("\"op\":\"run_resume\""));
  EXPECT_EQ(r.lastWhy, "dial_position_lost");
  setDialPosition(r);
  ASSERT_TRUE(r.cmd("\"op\":\"run_resume\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Complete, 600000));
  EXPECT_EQ(trials(r).size(), 3u);
}

// End run after a power cut: the ring's records go into the run's file
// first, then the checkpoint says the run has ended.
TEST(RunResume, EndRunAfterAPowerCutFinishesTheRunsFile) {
  Rig a(wheelPack());
  toFirstSave(a);
  a.w().runMs(2000);
  auto b = powerCycled(a);
  ASSERT_EQ(b->m().state(), State::Stopped);
  ASSERT_TRUE(b->cmd("\"op\":\"reset\""));
  ASSERT_TRUE(b->w().runUntil(State::Idle, 2000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "save", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_TRUE(d["end"].as<bool>());
  const Checkpoint cp = stored(*b);
  EXPECT_EQ(cp.status, RunStatus::Ended);
  EXPECT_EQ(cp.runId, 2u);
  EXPECT_FALSE(b->w().runStore.isOpen());
  const ParsedRun f = fileOf(*b, kRun2);
  expectWhole(f);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  EXPECT_TRUE(holdsLine(f, "\"op\":\"reset\""));
  // The next restart finds nothing in progress and goes to Idle by itself.
  auto c = powerCycled(*b);
  ASSERT_TRUE(c->w().runUntil(State::Idle, 2000));
}

// End run puts the records that a failed last save left in the ring into
// the run's file, so nothing waits in the ring any more.
TEST(RunResume, EndRunTakesTheRecordsAFailedSaveLeftInTheRing) {
  Rig r(wheelPack());
  toFirstSave(r);
  r.w().fs.failOpens = 1;
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "log_unsaved");
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 3000));
  EXPECT_EQ(stored(r).status, RunStatus::Ended);
  expectWhole(fileOf(r, kRun2));
  EXPECT_TRUE(r.cmd("\"op\":\"restart\"")) << r.lastWhy;
}

// After a restart the ring's records go into the run's file before anything
// else is asked of the Storage task: a list of runs is refused until then,
// and the automatic resume waits.
TEST(RunResume, TheRingsRecordsAreSavedBeforeAListOrAnAutoResume) {
  Rig a(wheelPack());
  quietSamples(a);
  toRunIdle(a);
  ASSERT_TRUE(a.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(a.cmd("\"op\":\"set\",\"k\":\"auto_resume\",\"v\":1"));
  ASSERT_TRUE(a.cmd("\"op\":\"start\"")) << a.lastWhy;
  ASSERT_TRUE(a.runUntilEvent("trial", 200000));
  ASSERT_TRUE(a.runUntilEvent("save", 100));

  auto b = std::make_unique<Rig>(a, true);
  quietSamples(*b);
  b->w().storageRuns = false;
  b->m().begin(ResetReason::PowerOn);
  EXPECT_FALSE(b->cmd("\"op\":\"runs\""));
  EXPECT_EQ(b->lastWhy, "busy");
  b->w().runMs(500);
  ASSERT_EQ(b->w().storage.job(), safecracker::Storage::Job::Tail);
  EXPECT_EQ(b->count("evt", "run_resume"), 0);
  b->w().storageRuns = true;
  ASSERT_TRUE(b->runUntilEvent("run_resume", 3000));
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "run_resume", d));
  EXPECT_TRUE(d["ok"].as<bool>()) << d["why"].as<const char*>();
}

// The Machine releases half of a ring of unsaved records so that a robot
// left enabled keeps logging (Faults.TheRingKeepsTakingSamplesPastItsLength).
// After a power cut those records are the end of the run's file: while the
// Storage task copies them in, none is released.
TEST(RunResume, TheRingIsNotReleasedWhileItsRecordsGoIntoTheRunsFile) {
  Rig a(wheelPack());
  toFirstSave(a);
  // No save in the cut run's last half ring, so it is still unsaved at the
  // cut, short of the 75% save rule.
  a.w().storageRuns = false;
  const uint32_t capacity = a.w().log.capacity();
  for (int ms = 0; ms < 60000 && a.w().log.unsavedCount() < capacity / 2 + 80;
       ms += 10) {
    a.w().runMs(10);
  }
  ASSERT_EQ(a.m().state(), State::Execute);
  ASSERT_GE(a.w().log.unsavedCount(), capacity / 2 + 80);
  ASSERT_LT(a.w().log.unsavedCount(), capacity * 3 / 4);
  const uint32_t lastBeforeCut = a.w().log.headNumber() - 1;

  auto b = std::make_unique<Rig>(a, true);
  quietSamples(*b);
  b->w().storageRuns = false;  // the copy of the ring's records is asked
  b->m().begin(ResetReason::PowerOn);
  b->w().runMs(500);
  ASSERT_EQ(b->m().state(), State::Stopped);
  ASSERT_TRUE(b->w().storage.busy());
  EXPECT_GE(b->w().log.unsavedCount(), capacity / 2);

  b->w().storageRuns = true;
  b->w().runMs(500);
  JsonDocument d;
  ASSERT_TRUE(b->last("evt", "save", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  const ParsedRun f = fileOf(*b, kRun2);
  expectWhole(f);
  const Checkpoint cp = stored(*b);
  EXPECT_EQ(cp.status, RunStatus::InProgress);
  EXPECT_EQ(cp.lastRecord, f.lastRecord);
  // The file holds every record from before the cut, and the boot record
  // of the start after it.
  EXPECT_GT(f.lastRecord, lastBeforeCut);
  EXPECT_TRUE(holdsLine(f, "\"code\":\"boot\""));
}

}  // namespace
