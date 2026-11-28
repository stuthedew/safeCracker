// What follows a failed assertion, and the rule that nothing the host sends
// can make one fail (docs/firmware-architecture.md, "Assertions").
#include <string.h>

#include "helpers.h"

namespace {

using safecracker::AssertRecord;
using safecracker::State;
using test::Rig;

TEST(AssertRecord, KeepsTheFileNameAndTheLine) {
  AssertRecord record{};
  char place[safecracker::kAssertPlaceMax];
  safecracker::recordAssert(record, "/home/x/src/safecracker/machine.cpp", 123);
  ASSERT_TRUE(safecracker::assertPlace(record, place, sizeof(place)));
  EXPECT_STREQ(place, "machine.cpp:123");
}

TEST(AssertRecord, MemoryThatWasNeverWrittenIsNotARecord) {
  AssertRecord record;
  char place[safecracker::kAssertPlaceMax] = "x";
  for (const int fill : {0x00, 0xFF, 0xA5}) {
    memset(&record, fill, sizeof(record));
    EXPECT_FALSE(safecracker::assertPlace(record, place, sizeof(place)));
    EXPECT_STREQ(place, "");
  }
}

TEST(AssertRecord, AChangedRecordIsRefused) {
  AssertRecord record{};
  char place[safecracker::kAssertPlaceMax];
  safecracker::recordAssert(record, "fit.cpp", 57);
  record.line = 58;
  EXPECT_FALSE(safecracker::assertPlace(record, place, sizeof(place)));
}

TEST(AssertRecord, IsReportedOnce) {
  AssertRecord record{};
  char place[safecracker::kAssertPlaceMax];
  safecracker::recordAssert(record, "links.cpp", 40);
  EXPECT_TRUE(safecracker::assertPlace(record, place, sizeof(place)));
  safecracker::clearAssert(record);
  EXPECT_FALSE(safecracker::assertPlace(record, place, sizeof(place)));
}

TEST(AssertRecord, ALongFileNameIsCutAndStillFits) {
  AssertRecord record{};
  char place[safecracker::kAssertPlaceMax];
  const std::string name(200, 'n');
  safecracker::recordAssert(record, name.c_str(), 2147483647);
  ASSERT_TRUE(safecracker::assertPlace(record, place, sizeof(place)));
  EXPECT_EQ(std::string(place),
            std::string(safecracker::kAssertFileMax, 'n') + ":2147483647");
  safecracker::recordAssert(record, nullptr, -5);
  ASSERT_TRUE(safecracker::assertPlace(record, place, sizeof(place)));
  EXPECT_STREQ(place, "?:-5");
  char small[8];
  EXPECT_FALSE(safecracker::assertPlace(record, small, sizeof(small)));
}

TEST(AssertRecord, AnEventNamesThePlaceAfterAPanic) {
  Rig r;
  r.m().begin(safecracker::ResetReason::Panic, "machine.cpp:123");
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  JsonDocument d;
  ASSERT_TRUE(r.last("hello", nullptr, d));
  EXPECT_EQ(d["reset"], "panic");
  ASSERT_TRUE(r.last("evt", "assert", d));
  EXPECT_EQ(d["at"], "machine.cpp:123");
  EXPECT_EQ(r.m().state(), State::Aborted);
}

TEST(AssertRecord, NoEventAfterAnOrdinaryStart) {
  Rig r;
  r.toIdle();
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  JsonDocument d;
  ASSERT_TRUE(r.last("hello", nullptr, d));
  EXPECT_FALSE(r.last("evt", "assert", d));
}

// A stop rise smaller than one load cell count can never be reached. It is
// refused as a bad value. It must not reach the reading, whose code assumes
// a stop of at least one count.
TEST(HostInput, AStopRiseBelowOneCountIsRefusedInManual) {
  Rig r;
  r.toIdle();
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_cnt_per_mnm\",\"v\":100"));
  ASSERT_TRUE(
      r.cmd("\"op\":\"set\",\"k\":\"torque_lim_unm\",\"v\":2000000000"));
  // The simulated load cell gives 17,000 counts per mN.m, so with this
  // calibration factor its noise reads 170 times too large.
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_noise_lim\",\"v\":10000"));
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"dial\",\"n\":0"));
  EXPECT_FALSE(r.cmd("\"op\":\"read\",\"to\":22,\"dir\":1,\"stop_mNm\":0.001"));
  EXPECT_EQ(r.lastWhy, "stop_too_small");
  r.keepAlive(500);
  EXPECT_EQ(r.m().state(), State::Execute);
}

TEST(HostInput, AStopRiseBelowOneCountRefusesStartOfARun) {
  Rig r;
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"lc_cnt_per_mnm\",\"v\":100"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"rd_stop_unm\",\"v\":9"));
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "stop_too_small");
  EXPECT_EQ(r.m().state(), State::Idle);
}

}  // namespace
