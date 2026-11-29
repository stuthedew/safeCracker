#include <gtest/gtest.h>
#include <string.h>

#include <random>
#include <vector>

#include "safecracker/fit.h"
#include "safecracker/settings.h"
#include "sim.h"

namespace {

using safecracker::Key;

TEST(Settings, UnknownInputsHaveNoDefault) {
  safecracker::Settings s;
  // F20: values the design does not know read as not set.
  for (Key k : {Key::LcCountsPerMnm, Key::LcRefTare, Key::RunCurrentMa,
                Key::HoldCurrentMa, Key::Chopper, Key::TorqueLimitUnm,
                Key::FerrLimitMdeg, Key::FeedMnps, Key::RapidMrps,
                Key::AccelMrps2, Key::Graduations, Key::ReadStopUnm}) {
    EXPECT_FALSE(s.isSet(k)) << safecracker::Settings::def(k).name;
  }
  // Defaults the design fixes.
  EXPECT_EQ(s.get(Key::LcLatencyUs), 0);
  EXPECT_EQ(s.get(Key::EncLatencyUs), 2200);
  EXPECT_EQ(s.get(Key::ScToff), -1);  // -1 keeps the driver's own default
  EXPECT_EQ(s.get(Key::AutoResume), 0);
  // Machine limits before the skipped-step test (dial speeds document).
  EXPECT_EQ(s.get(Key::MaxSpeedMrps), 4000);
  EXPECT_EQ(s.get(Key::MaxAccelMrps2), 32000);
  EXPECT_EQ(safecracker::Settings::def(Key::MaxSpeedMrps).layer,
            safecracker::Layer::Robot);
  EXPECT_EQ(safecracker::Settings::def(Key::RapidMrps).layer,
            safecracker::Layer::Run);
}

TEST(Settings, NamesFitTheNvsKeyLimitAndAreUnique) {
  for (size_t i = 0; i < safecracker::kKeyCount; ++i) {
    const char* name = safecracker::Settings::def(static_cast<Key>(i)).name;
    EXPECT_LE(strlen(name), 15u) << name;
    Key found = Key::Count;
    ASSERT_TRUE(safecracker::Settings::find(name, found));
    EXPECT_EQ(static_cast<size_t>(found), i) << name;
  }
}

TEST(Settings, RangeIsChecked) {
  safecracker::Settings s;
  EXPECT_EQ(s.set(Key::Chopper, 2), safecracker::Status::Invalid);
  EXPECT_EQ(s.set(Key::StepSign, 0), safecracker::Status::Invalid);
  EXPECT_EQ(s.set(Key::StepSign, -1), safecracker::Status::Ok);
  EXPECT_EQ(s.set(Key::TorqueLimitUnm, 0), safecracker::Status::Invalid);
  EXPECT_FALSE(s.isSet(Key::TorqueLimitUnm));
}

// The sensor latency settings end just under 1 s. The slowest settling time
// of either chip, the HX711's 400 ms at 10 samples a second, is inside the
// range, and with six digits each the `hello` line fits its 256 characters
// (Reporter.HelloLeavesTheStartCountOutWhereItWouldNotFit).
TEST(Settings, SensorLatenciesEndBelowOneSecond) {
  safecracker::Settings s;
  for (Key k : {Key::LcLatencyUs, Key::EncLatencyUs}) {
    EXPECT_EQ(s.set(k, 400000), safecracker::Status::Ok);
    EXPECT_EQ(s.set(k, 999999), safecracker::Status::Ok);
    EXPECT_EQ(s.set(k, 1000000), safecracker::Status::Invalid);
    EXPECT_EQ(s.set(k, -1), safecracker::Status::Invalid);
    EXPECT_EQ(s.get(k), 999999);
  }
}

// A value that goes into a TMC2209 register field is refused when it is
// set if the field cannot hold it (docs/firmware/motor-driver.md).
TEST(Settings, DriverRegisterFieldsHaveTheChipsRanges) {
  using safecracker::Status;
  safecracker::Settings s;
  const struct {
    Key key;
    int32_t top;
  } fields[] = {
      {Key::ScToff, 15}, {Key::ScTbl, 3}, {Key::ScHstrt, 7}, {Key::ScHend, 15}};
  for (const auto& f : fields) {
    EXPECT_EQ(s.set(f.key, f.top + 1), Status::Invalid);
    EXPECT_EQ(s.set(f.key, -2), Status::Invalid);
    EXPECT_EQ(s.set(f.key, f.top), Status::Ok);
    EXPECT_EQ(s.set(f.key, -1), Status::Ok);  // keep the chip's own value
  }
  EXPECT_EQ(s.set(Key::ScToff, 0), Status::Invalid);  // driver off
  EXPECT_EQ(s.set(Key::ScTbl, 0), Status::Ok);
  EXPECT_EQ(s.get(Key::ScToff), -1);
}

TEST(Settings, PersistAcrossRestartAndUnsetRemoves) {
  sim::MemStore store;
  safecracker::Settings a;
  ASSERT_EQ(a.set(Key::TorqueLimitUnm, 30000), safecracker::Status::Ok);
  ASSERT_EQ(a.save(Key::TorqueLimitUnm, store), safecracker::Status::Ok);
  safecracker::Settings b;
  b.load(store);
  EXPECT_TRUE(b.isSet(Key::TorqueLimitUnm));
  EXPECT_EQ(b.get(Key::TorqueLimitUnm), 30000);
  b.unset(Key::TorqueLimitUnm);
  ASSERT_EQ(b.save(Key::TorqueLimitUnm, store), safecracker::Status::Ok);
  safecracker::Settings c;
  c.load(store);
  EXPECT_FALSE(c.isSet(Key::TorqueLimitUnm));
  // Run settings are not robot settings and are not stored.
  EXPECT_EQ(a.save(Key::Graduations, store), safecracker::Status::Invalid);
}

TEST(Settings, RequireNamesTheFirstMissingKey) {
  safecracker::Settings s;
  ASSERT_EQ(s.set(Key::FeedMnps, 1000), safecracker::Status::Ok);
  const Key keys[] = {Key::FeedMnps, Key::AccelMrps2, Key::Chopper};
  Key missing = Key::Count;
  EXPECT_FALSE(s.require(keys, 3, missing));
  EXPECT_EQ(missing, Key::AccelMrps2);
}

// A reading with a known contact point: flat, then a rise, with noise.
std::vector<safecracker::FitPoint> makeReading(int32_t contactMdeg,
                                               double slopePerMdeg,
                                               double noise, uint32_t seed,
                                               int dir = 1) {
  std::mt19937 rng(seed);
  std::normal_distribution<double> n(0.0, noise);
  std::vector<safecracker::FitPoint> pts;
  for (int i = 0; i < 400; ++i) {
    const int32_t x =
        dir * i * 45;  // 0.045 degree per sample (F3 at 1 number/s)
    const double past = dir * (x - contactMdeg);
    const double y = 340000.0 + (past > 0 ? slopePerMdeg * past : 0.0) + n(rng);
    pts.push_back({x, static_cast<int32_t>(lround(y))});
  }
  return pts;
}

TEST(Fit, FindsAKnownContactPoint) {
  // 0.55 mN.m per degree at 17000 counts per mN.m = 9.35 counts per 0.001 deg.
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    const auto pts = makeReading(12000, 9.35, 340.0, seed);
    const safecracker::FitResult r =
        safecracker::fitContactPoint(pts.data(), pts.size());
    ASSERT_EQ(r.status, safecracker::FitStatus::Ok);
    // The design asks for a fit standard deviation of at most 0.15 degree.
    EXPECT_NEAR(r.breakpointMdeg, 12000, 150) << "seed " << seed;
    EXPECT_NEAR(r.slopeRise, 9.35, 0.5);
    EXPECT_NEAR(r.slopeFree, 0.0, 0.2);
  }
}

TEST(Fit, WorksInTheFallingDirection) {
  const auto pts = makeReading(-9000, 9.35, 340.0, 3, -1);
  const safecracker::FitResult r =
      safecracker::fitContactPoint(pts.data(), pts.size());
  ASSERT_EQ(r.status, safecracker::FitStatus::Ok);
  EXPECT_NEAR(r.breakpointMdeg, -9000, 150);
}

TEST(Fit, OffsetAndGainDoNotMoveTheContactPoint) {
  auto pts = makeReading(12000, 9.35, 0.0, 1);
  const safecracker::FitResult a =
      safecracker::fitContactPoint(pts.data(), pts.size());
  for (auto& p : pts) {
    p.y = p.y * 2 + 500000;
  }
  const safecracker::FitResult b =
      safecracker::fitContactPoint(pts.data(), pts.size());
  ASSERT_EQ(a.status, safecracker::FitStatus::Ok);
  ASSERT_EQ(b.status, safecracker::FitStatus::Ok);
  EXPECT_NEAR(a.breakpointMdeg, b.breakpointMdeg, 2);
}

TEST(Fit, RejectsWhatItCannotFit) {
  std::vector<safecracker::FitPoint> few = {
      {0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}};
  EXPECT_EQ(safecracker::fitContactPoint(few.data(), few.size()).status,
            safecracker::FitStatus::TooFewPoints);
  EXPECT_EQ(safecracker::fitContactPoint(nullptr, 10).status,
            safecracker::FitStatus::TooFewPoints);
  std::vector<safecracker::FitPoint> tooMany(safecracker::kFitMaxPoints + 1,
                                             safecracker::FitPoint{0, 0});
  EXPECT_EQ(safecracker::fitContactPoint(tooMany.data(), tooMany.size()).status,
            safecracker::FitStatus::TooFewPoints);
}

}  // namespace
