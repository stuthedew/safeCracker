// The decision to keep a new firmware image or go back to the previous one
// (design, "Firmware update", steps 4 and 6 to 8).
#include <gtest/gtest.h>

#include <string>

#include "helpers.h"
#include "safecracker/update_guard.h"
#include "sim.h"

namespace {

using safecracker::UpdateChecks;
using safecracker::UpdateGuard;
using safecracker::UpdateResult;
using safecracker::UpdateVerdict;

constexpr UpdateChecks kAllPass{true, true, true};

struct GuardRig {
  sim::SimClock clock;
  sim::MemStore store;
  UpdateGuard guard{clock, store};
  bool marked() {
    int32_t v = 0;
    return store.get(safecracker::kUpdateMarkKey, v) && v != 0;
  }
};

TEST(UpdateGuard, AnOrdinaryStartHasNothingToDecide) {
  GuardRig r;
  r.guard.begin(false, false);
  EXPECT_FALSE(r.guard.pending());
  EXPECT_EQ(r.guard.result(), UpdateResult::None);
  EXPECT_EQ(r.guard.tick(kAllPass), UpdateVerdict::None);
  EXPECT_EQ(r.guard.tick({false, false, false}), UpdateVerdict::None);
}

TEST(UpdateGuard, AUsbImageIsConfirmedWithoutWifi) {
  GuardRig r;
  r.guard.begin(true, false);  // no mark: the image did not arrive over Wi-Fi
  EXPECT_TRUE(r.guard.pending());
  EXPECT_FALSE(r.guard.arrivedOverWifi());
  EXPECT_EQ(r.guard.tick({true, true, false}), UpdateVerdict::Confirm);
  r.guard.confirmed();
  EXPECT_FALSE(r.guard.pending());
  EXPECT_EQ(r.guard.result(), UpdateResult::Confirmed);
  EXPECT_EQ(r.guard.tick(kAllPass), UpdateVerdict::None);
}

TEST(UpdateGuard, AWifiImageWaitsForWifi) {
  GuardRig r;
  ASSERT_EQ(r.guard.imageWrittenOverWifi(), safecracker::Status::Ok);
  EXPECT_TRUE(r.marked());
  r.guard.begin(true, false);
  EXPECT_TRUE(r.guard.arrivedOverWifi());
  EXPECT_EQ(r.guard.tick({true, true, false}), UpdateVerdict::Waiting);
  r.clock.now += 20'000'000;
  EXPECT_EQ(r.guard.tick({true, true, false}), UpdateVerdict::Waiting);
  EXPECT_EQ(r.guard.tick(kAllPass), UpdateVerdict::Confirm);
  r.guard.confirmed();
  EXPECT_FALSE(r.marked());
  EXPECT_EQ(r.guard.result(), UpdateResult::Confirmed);
}

TEST(UpdateGuard, AWifiImageThatNeverRejoinsGoesBackAfterTheWindow) {
  GuardRig r;
  ASSERT_EQ(r.guard.imageWrittenOverWifi(), safecracker::Status::Ok);
  r.guard.begin(true, false);
  r.clock.now += safecracker::kUpdateConfirmUs - 1;
  EXPECT_EQ(r.guard.tick({true, true, false}), UpdateVerdict::Waiting);
  r.clock.now += 1;
  EXPECT_EQ(r.guard.tick({true, true, false}), UpdateVerdict::RollBack);
  EXPECT_TRUE(r.marked());  // the previous firmware reads it
}

// Each check on its own holds the confirmation back and ends in a rollback.
TEST(UpdateGuard, EachFailedCheckGoesBackAfterTheWindow) {
  const UpdateChecks failing[] = {{false, true, true}, {true, false, true}};
  for (const UpdateChecks& c : failing) {
    GuardRig r;
    r.guard.begin(true, false);
    EXPECT_EQ(r.guard.tick(c), UpdateVerdict::Waiting);
    r.clock.now += safecracker::kUpdateConfirmUs;
    EXPECT_EQ(r.guard.tick(c), UpdateVerdict::RollBack);
  }
}

TEST(UpdateGuard, ThePreviousFirmwareReportsTheRollbackOnce) {
  GuardRig r;
  ASSERT_EQ(r.guard.imageWrittenOverWifi(), safecracker::Status::Ok);
  r.guard.begin(false, false);  // the running image is not the new one
  EXPECT_EQ(r.guard.result(), UpdateResult::RolledBack);
  EXPECT_FALSE(r.guard.pending());
  EXPECT_FALSE(r.marked());
  EXPECT_EQ(r.guard.tick(kAllPass), UpdateVerdict::None);

  UpdateGuard next(r.clock, r.store);  // the start after that
  next.begin(false, false);
  EXPECT_EQ(next.result(), UpdateResult::None);
}

// The bootloader's record of an image that did not confirm itself tells a
// rollback too. It needs no mark, so it also covers a USB upload, and it
// stays until the next update.
TEST(UpdateGuard, TheBootloadersRecordReportsARollbackAtEveryStart) {
  GuardRig r;
  r.guard.begin(false, true);
  EXPECT_EQ(r.guard.result(), UpdateResult::RolledBack);
  EXPECT_FALSE(r.guard.pending());
  EXPECT_EQ(r.guard.tick(kAllPass), UpdateVerdict::None);

  UpdateGuard next(r.clock, r.store);  // the start after that
  next.begin(false, true);
  EXPECT_EQ(next.result(), UpdateResult::RolledBack);

  UpdateGuard updated(r.clock, r.store);  // a new image is pending
  updated.begin(true, false);
  EXPECT_EQ(updated.result(), UpdateResult::Pending);
}

TEST(UpdateGuard, ResultNames) {
  EXPECT_STREQ(safecracker::updateResultName(UpdateResult::None), "none");
  EXPECT_STREQ(safecracker::updateResultName(UpdateResult::Pending), "pending");
  EXPECT_STREQ(safecracker::updateResultName(UpdateResult::Confirmed),
               "confirmed");
  EXPECT_STREQ(safecracker::updateResultName(UpdateResult::RolledBack),
               "rolled_back");
}

}  // namespace

// The Machine's part in an update: when one may begin, what it refuses
// meanwhile, and what the host is told.
namespace {

using safecracker::State;
using test::Rig;

TEST(Update, AllowedInIdleStoppedAndAbortedWithTheDriverDisabled) {
  Rig r;
  r.toIdle();
  EXPECT_TRUE(r.m().updateAllowed());
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  EXPECT_TRUE(r.m().updateAllowed());
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  EXPECT_FALSE(r.m().updateAllowed());  // Resetting: the self-test runs
  // Aborted: the update may be the repair, and the driver is disabled.
  r.w().stepper.pressStopButton();
  r.w().runMs(5);
  ASSERT_EQ(r.m().state(), State::Aborted);
  EXPECT_TRUE(r.m().updateAllowed());
  ASSERT_TRUE(r.m().updateBegin());
  r.m().updateEnd(false, "receive");
  EXPECT_EQ(r.m().state(), State::Aborted);  // the fault stays latched

  Rig manual;
  manual.toManualExecute();
  EXPECT_FALSE(manual.m().updateAllowed());
  EXPECT_FALSE(manual.m().updateBegin());
  JsonDocument d;
  EXPECT_FALSE(manual.last("evt", "update", d));
}

TEST(Update, StartIsRefusedUntilANewImageIsConfirmed) {
  Rig r;
  r.toProductionIdle();
  r.m().onImageUnconfirmed();
  EXPECT_FALSE(r.m().updateAllowed());
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "update_pending");
  EXPECT_EQ(r.m().state(), State::Idle);
  r.m().onImageConfirmed();
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

TEST(Update, AFailedUpdateLeavesTheRobotAsItWas) {
  Rig r;
  r.toProductionIdle();
  const int locksBefore = r.w().flash.locks;
  ASSERT_TRUE(r.m().updateBegin());
  EXPECT_EQ(r.w().flash.depth, 1);  // the flash mutex is held
  EXPECT_EQ(r.w().flash.locks, locksBefore + 1);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "start");
  EXPECT_FALSE(r.m().updateBegin());  // one at a time
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "updating");
  // A format writes flash too.
  EXPECT_FALSE(r.cmd("\"op\":\"storage_format\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");

  r.m().updateEnd(false, "receive");
  EXPECT_EQ(r.w().flash.depth, 0);
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "failed");
  EXPECT_EQ(d["why"], "receive");
  EXPECT_TRUE(r.m().updateAllowed());
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

// While an image is written the flash mutex is held, and a robot setting is
// saved under the same mutex: it is refused until the update has ended. A
// run setting is kept in memory only and is still taken.
TEST(Update, ARobotSettingWaitsForTheUpdateToEnd) {
  Rig r;
  r.toProductionIdle();
  ASSERT_TRUE(r.m().updateBegin());
  EXPECT_FALSE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":45000"));
  EXPECT_EQ(r.lastWhy, "updating");
  EXPECT_EQ(r.w().store.values["torque_lim_unm"], 60000);
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":5"));
  r.m().updateEnd(false, "receive");
  EXPECT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":45000"));
  EXPECT_EQ(r.w().store.values["torque_lim_unm"], 45000);
}

// The status event says whether the firmware checks a signature.
TEST(Update, TheStatusNamesTheUpdateKey) {
  Rig r;
  r.toProductionIdle();
  r.m().onUpdateResult(UpdateResult::None);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "status");
  EXPECT_EQ(d["key"], false);
  EXPECT_TRUE(d["key_id"].isNull());
  r.m().setUpdateKey("cd52158354339fbe");
  r.m().onUpdateResult(UpdateResult::None);
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["key"], true);
  EXPECT_EQ(d["key_id"], "cd52158354339fbe");
}

// An attempt that ends before the first write locks nothing, and the host
// still hears of it.
TEST(Update, AFailureBeforeTheFirstWriteIsReportedAndChangesNothing) {
  Rig r;
  r.toProductionIdle();
  const int locksBefore = r.w().flash.locks;
  r.m().updateEnd(false, "begin");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "failed");
  EXPECT_EQ(d["why"], "begin");
  EXPECT_EQ(r.w().flash.locks, locksBefore);
  EXPECT_EQ(r.w().flash.depth, 0);
  EXPECT_TRUE(r.m().updateAllowed());
  EXPECT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
}

TEST(Update, ProgressIsReportedOncePerTenPercent) {
  Rig r;
  r.toIdle();
  ASSERT_TRUE(r.m().updateBegin());
  const size_t before = r.w().capture.lines.size();
  for (uint32_t done = 0; done <= 1000; done += 10) {
    r.m().updateProgress(done, 1000);
  }
  EXPECT_EQ(r.w().capture.lines.size(), before + 11);  // 0, 10, ... 100
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "receiving");
  EXPECT_EQ(d["pct"], 100);
  r.m().updateProgress(5, 0);        // a size of 0 is ignored
  r.m().updateProgress(2000, 1000);  // more than the whole is ignored
  EXPECT_EQ(r.w().capture.lines.size(), before + 11);

  r.m().updateEnd(true, nullptr);
  EXPECT_EQ(r.w().flash.depth, 0);
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "written");
  // The restart follows, so Start stays refused.
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "updating");
}

TEST(Update, TheLastResultFollowsEachHello) {
  Rig r;
  r.toIdle();
  r.m().onUpdateResult(safecracker::UpdateResult::RolledBack);
  r.w().capture.lines.clear();
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "update", d));
  EXPECT_EQ(d["phase"], "status");
  EXPECT_EQ(d["last"], "rolled_back");
}

}  // namespace
