// The host's `restart` command (firmware/README.md, "Host protocol").
#include "helpers.h"

using safecracker::State;
using test::Rig;

TEST(Restart, IsAcceptedInIdleAndThenRefusesStart) {
  Rig r;
  r.toIdle();
  r.runSettings();
  EXPECT_FALSE(r.m().restartRequested());
  EXPECT_TRUE(r.cmd("\"op\":\"restart\"")) << r.lastWhy;
  EXPECT_TRUE(r.m().restartRequested());
  // Until the chip restarts nothing new begins.
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "restarting");
  EXPECT_FALSE(r.m().updateAllowed());
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "restarting");
}

TEST(Restart, IsAcceptedInStoppedAndInAborted) {
  Rig stopped;
  stopped.toIdle();
  ASSERT_TRUE(stopped.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(stopped.w().runUntil(State::Stopped, 1000));
  EXPECT_TRUE(stopped.cmd("\"op\":\"restart\"")) << stopped.lastWhy;

  // A board with no angle sensor waits in Aborted, and the restart is what
  // applies the setting that chooses the step count.
  Rig aborted;
  aborted.w().angle.magnetOk = false;
  aborted.m().begin(safecracker::ResetReason::PowerOn);
  aborted.w().runMs(300);
  ASSERT_EQ(aborted.m().state(), State::Aborted);
  EXPECT_TRUE(aborted.cmd("\"op\":\"set\",\"k\":\"angle_src\",\"v\":1"));
  EXPECT_TRUE(aborted.cmd("\"op\":\"restart\"")) << aborted.lastWhy;
  EXPECT_TRUE(aborted.m().restartRequested());
}

TEST(Restart, IsRefusedWhileTheDriverIsEnabled) {
  Rig r;
  r.toManualExecute();
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_FALSE(r.m().restartRequested());
  EXPECT_TRUE(r.w().stepper.enabled());
}

TEST(Restart, IsRefusedWhileAnUpdateIsWrittenOrAwaitsConfirmation) {
  Rig r;
  r.toIdle();
  r.m().holdStart("update_pending");  // a restart would roll the image back
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "update_pending");
  r.m().holdStart(nullptr);
  ASSERT_TRUE(r.m().updateBegin());
  EXPECT_FALSE(r.cmd("\"op\":\"restart\""));
  EXPECT_EQ(r.lastWhy, "updating");
  EXPECT_FALSE(r.m().restartRequested());
}
