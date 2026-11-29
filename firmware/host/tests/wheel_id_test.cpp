// Which wheel a gate belongs to, from scripted test widths (wheel_id.h).
#include "safecracker/wheel_id.h"

#include <gtest/gtest.h>

namespace {

using safecracker::identifyWheel;
using safecracker::WheelIdResult;

// The model's first gate: high level 7, gate width 6.25, halfway 6.625.
constexpr int32_t kHigh = 7000;
constexpr int32_t kLow = 6250;

TEST(WheelId, TheOneTestThatReadsHighOwnsTheGate) {
  const int32_t w[3] = {6250, 6300, 7000};
  const bool t[3] = {true, true, true};
  const WheelIdResult r = identifyWheel(w, t, 3, kHigh, kLow);
  EXPECT_TRUE(r.clear);
  EXPECT_EQ(r.wheel, 3);
  EXPECT_EQ(r.half, 6625);
}

TEST(WheelId, AWidthAtTheHalfwayLevelStillReadsLow) {
  // The same rule as the low area of a graph: at or below the halfway level.
  const int32_t w[3] = {6625, 6250, 6626};
  const bool t[3] = {true, true, true};
  const WheelIdResult r = identifyWheel(w, t, 3, kHigh, kLow);
  EXPECT_TRUE(r.clear);
  EXPECT_EQ(r.wheel, 3);
}

TEST(WheelId, NoTestReadingHighIsNotClear) {
  const int32_t w[3] = {6250, 6300, 6400};
  const bool t[3] = {true, true, true};
  const WheelIdResult r = identifyWheel(w, t, 3, kHigh, kLow);
  EXPECT_FALSE(r.clear);
  EXPECT_EQ(r.wheel, 0);
}

TEST(WheelId, TwoTestsReadingHighAreNotClear) {
  const int32_t w[3] = {7000, 6250, 6900};
  const bool t[3] = {true, true, true};
  const WheelIdResult r = identifyWheel(w, t, 3, kHigh, kLow);
  EXPECT_FALSE(r.clear);
  EXPECT_EQ(r.wheel, 0);
}

TEST(WheelId, AWheelNotTestedIsLeftOut) {
  // Wheel 3 is known and parked on its gate; its width slot is not read.
  const int32_t w[3] = {5500, 6250, 9999};
  const bool t[3] = {true, true, false};
  const WheelIdResult r = identifyWheel(w, t, 3, 6250, 5500);
  EXPECT_TRUE(r.clear);
  EXPECT_EQ(r.wheel, 2);
}

TEST(WheelId, FourWheels) {
  const int32_t w[4] = {6250, 6250, 6250, 7000};
  const bool t[4] = {true, true, true, true};
  const WheelIdResult r = identifyWheel(w, t, 4, kHigh, kLow);
  EXPECT_TRUE(r.clear);
  EXPECT_EQ(r.wheel, 4);
}

}  // namespace
