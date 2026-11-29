// The fault window: the newest 60 s of the samples that are not stored,
// kept on the FRAM chip, frozen at a fault or a restart, and put into the
// run's file by the next save (design, "The fault window as built").
#include <gtest/gtest.h>

#include <string>

#include "helpers.h"
#include "run_file.h"
#include "run_rig.h"
#include "safecracker/devices/sample_window.h"

using safecracker::Fault;
using safecracker::kFlagNotStored;
using safecracker::kWindowSamples;
using safecracker::State;
using test::expectWhole;
using test::fileOf;
using test::kRun2;
using test::ParsedRun;
using test::quietSamples;
using test::Rig;
using test::toManualIdle;
using test::toRunIdle;
using test::wheelPack;

namespace {

// A run held after 2 s in Execute. Returns the first sample of the hold.
uint32_t holdARun(Rig& r) {
  quietSamples(r);
  toRunIdle(r);
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  EXPECT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(2000);
  EXPECT_TRUE(r.cmd("\"op\":\"hold\""));
  EXPECT_TRUE(r.w().runUntil(State::Held, 1000));
  r.w().runMs(200);
  return r.w().sampler.nextSeq();
}

// The window's samples in a file: consecutive numbers, each not stored.
void expectWindow(const ParsedRun& f, uint32_t first, uint32_t last) {
  ASSERT_FALSE(f.window.empty());
  EXPECT_EQ(f.window.begin()->first, first);
  EXPECT_EQ(f.window.rbegin()->first, last);
  EXPECT_EQ(f.window.size(), last - first + 1);
  for (const auto& [seq, s] : f.window) {
    EXPECT_NE(s.flags & kFlagNotStored, 0);
    EXPECT_EQ(s.seq, seq);
  }
}

}  // namespace

TEST(FaultWindow, AFaultInAHoldFilesTheSixtySecondsBeforeIt) {
  Rig r(wheelPack());
  const uint32_t held = holdARun(r);
  r.keepAlive(90000);  // longer than the window
  EXPECT_EQ(r.w().window.count(), kWindowSamples);
  const uint32_t atFault = r.w().sampler.nextSeq();
  r.w().dialOffsetDeg += 5.0;  // the dial is knocked: following error
  r.w().runMs(20);
  ASSERT_EQ(r.m().state(), State::Aborted);
  EXPECT_EQ(r.m().fault(), Fault::FollowingError);
  r.w().runMs(2000);  // the save after the fault
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);

  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  // The 4,800 samples before the fault, all of them taken in the hold.
  const uint32_t newest = f.window.rbegin()->first;
  EXPECT_GE(newest + 2, atFault);
  EXPECT_LE(newest, atFault + 2);
  expectWindow(f, newest - kWindowSamples + 1, newest);
  EXPECT_GT(newest - kWindowSamples + 1, held);
  // Released after the save: it takes the samples of Aborted again.
  EXPECT_FALSE(r.w().window.frozen());
  r.w().runMs(1000);
  EXPECT_GT(r.w().window.count(), 70u);
}

TEST(FaultWindow, AFaultInExecuteFilesTheHoldBeforeIt) {
  Rig r(wheelPack());
  const uint32_t held = holdARun(r);
  r.keepAlive(10000);
  const uint32_t heldLast = r.w().sampler.nextSeq() - 1;
  ASSERT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 2000));
  r.w().runMs(3000);
  r.m().faultRaised(Fault::Encoder);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  r.w().runMs(2000);  // the save after the fault
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  // The samples of the hold, and the few of the unhold's first moment
  // that were taken before the motor turned.
  EXPECT_LE(f.window.begin()->first, held + 1);
  EXPECT_GE(f.window.rbegin()->first, heldLast);
  EXPECT_LE(f.window.size(), heldLast - held + 1 + 80);
}

TEST(FaultWindow, APowerCutInAHoldKeepsTheSecondsBeforeItForTheResume) {
  Rig r(wheelPack());
  (void)holdARun(r);
  r.keepAlive(30000);
  const uint32_t lastBefore = r.w().sampler.nextSeq() - 1;
  // The power goes: the ring and the window stay on the FRAM chip.
  Rig after(r, true);
  quietSamples(after);
  after.m().begin(safecracker::ResetReason::PowerOn);
  EXPECT_TRUE(after.w().window.frozen());
  // The count goes on above every sample the window holds.
  EXPECT_GT(after.w().sampler.nextSeq(), lastBefore);
  ASSERT_TRUE(after.w().runUntil(State::Stopped, 2000));
  after.w().runMs(2000);  // what the ring held goes into the run's file
  const ParsedRun f = fileOf(after, kRun2);
  ASSERT_FALSE(f.window.empty());
  EXPECT_EQ(f.window.rbegin()->first, lastBefore);
  EXPECT_GE(f.window.size(), 29u * 80u);
  EXPECT_FALSE(after.w().window.frozen());
}

TEST(FaultWindow, AFaultInIdleWaitsForTheNextRunsFile) {
  Rig r;
  quietSamples(r);
  toManualIdle(r);
  r.keepAlive(20000);
  const uint32_t atFault = r.w().sampler.nextSeq();
  r.w().stepper.pressStopButton();
  r.w().runMs(200);
  ASSERT_EQ(r.m().state(), State::Aborted);
  EXPECT_TRUE(r.w().window.frozen());
  const uint32_t kept = r.w().window.count();
  EXPECT_GE(kept, 19u * 80u);
  // Frozen: the samples of Aborted do not go in.
  r.w().runMs(2000);
  EXPECT_EQ(r.w().window.count(), kept);

  r.w().stepper.releaseStopButton();
  r.w().runMs(200);
  ASSERT_TRUE(r.cmd("\"op\":\"clear\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  r.w().runMs(500);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_file", d));
  const uint32_t run = d["run"];
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(run, path, sizeof path);
  const ParsedRun f = fileOf(r, path);
  expectWhole(f);
  ASSERT_EQ(f.window.size(), kept);
  EXPECT_LE(f.window.rbegin()->first, atFault + 2);
  EXPECT_FALSE(r.w().window.frozen());
}

TEST(FaultWindow, WithoutAWindowTheRobotRunsAsBefore) {
  Rig r(wheelPack());
  r.m().setFaultWindow(nullptr);
  r.w().runStore.setFaultWindow(nullptr);
  (void)holdARun(r);
  r.keepAlive(5000);
  r.w().dialOffsetDeg += 5.0;
  r.w().runMs(20);
  ASSERT_EQ(r.m().state(), State::Aborted);
  r.w().runMs(2000);  // the save after the fault
  const ParsedRun f = fileOf(r, kRun2);
  expectWhole(f);
  EXPECT_TRUE(f.window.empty());
}
