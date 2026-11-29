// The health record: how the robot itself ran, written at the end of each
// position or trial combination, once a minute in Execute, and where a run
// stops, completes or faults (design, "The health record as built").
#include <string>
#include <vector>

#include "helpers.h"
#include "run_file.h"
#include "run_rig.h"

using safecracker::Fault;
using safecracker::State;
using test::ParsedRun;
using test::Rig;

using test::fileOf;
using test::holdsLine;
using test::kRun2;
using test::quietSamples;
using test::toManualIdle;
using test::toRunIdle;
using test::wheelPack;

namespace {

// The lines with the event code `code`, in the order they were sent.
std::vector<std::string> events(Rig& r, const char* code) {
  const std::string key = std::string("\"code\":\"") + code + "\"";
  std::vector<std::string> out;
  for (const std::string& line : r.w().capture.lines) {
    if (line.find(key) != std::string::npos) {
      out.push_back(line);
    }
  }
  return out;
}

// A Manual session in Execute, with the lines before it cleared.
void manualSession(Rig& r) {
  quietSamples(r);
  toManualIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().capture.lines.clear();
}

}  // namespace

TEST(Health, ARunWritesARecordForEachPositionAndOneAtItsEnd) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  r.w().capture.lines.clear();
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  // The two trial combinations do not open the lock, so the run goes on
  // to its first positions.
  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(r.runUntilEvent("position", 400000));
  }
  r.w().runMs(200);
  const int before = r.count("evt", "health");
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 5000));
  r.w().runMs(500);  // the save of Stopping, if it has not ended yet
  EXPECT_EQ(r.count("evt", "health"), before + 1);  // the record at Stop

  // Each `trial` and `position` line is followed by a health record,
  // before the save of that save point.
  int ended = 0;
  int records = 0;
  bool owed = false;
  JsonDocument d;
  for (const std::string& line : r.w().capture.lines) {
    ASSERT_EQ(deserializeJson(d, line), DeserializationError::Ok);
    if (d["code"] == "trial" || d["code"] == "position") {
      ++ended;
      owed = true;
    } else if (d["code"] == "health") {
      ++records;
      owed = false;
      EXPECT_LE(d["ms"].as<uint32_t>(), 60010u) << line;
      EXPECT_EQ(d["missed"], 0) << line;
      // The simulated load cell gives a sample every 12.5 ms.
      EXPECT_EQ(d["gap_us"], 12500) << line;
      EXPECT_EQ(d["bad"], 0);
      EXPECT_EQ(d["lines_ns"], 0);
      EXPECT_GT(d["ring"].as<uint32_t>(), 0u);
      EXPECT_EQ(d["mem"], 180000);
      EXPECT_EQ(d["load"][0], 12);
      EXPECT_EQ(d["load"][1], 30);
    } else if (d["code"] == "save") {
      EXPECT_FALSE(owed) << "a save came before the health record";
    }
  }
  EXPECT_EQ(ended, 5);  // two combinations and three positions
  EXPECT_GE(records, 6);
  // The records are in the run's file.
  const ParsedRun f = fileOf(r, kRun2);
  int stored = 0;
  for (const auto& [number, rec] : f.records) {
    stored += rec.text.find("\"code\":\"health\"") != std::string::npos ? 1 : 0;
  }
  EXPECT_EQ(stored, records);
}

TEST(Health, AManualSessionGetsARecordAMinuteAndOneAtStop) {
  Rig r;
  manualSession(r);
  r.keepAlive(125000);
  std::vector<std::string> h = events(r, "health");
  ASSERT_EQ(h.size(), 2u);
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, h[1]), DeserializationError::Ok);
  EXPECT_NEAR(d["ms"].as<int>(), 60000, 2);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  h = events(r, "health");
  ASSERT_EQ(h.size(), 3u);
  ASSERT_EQ(deserializeJson(d, h[2]), DeserializationError::Ok);
  EXPECT_NEAR(d["ms"].as<int>(), 5000, 1100);
  // Stopped is a wait state: no record however long it lasts.
  r.keepAlive(130000);
  EXPECT_EQ(events(r, "health").size(), 3u);
}

TEST(Health, NoRecordIsWrittenBeforeTheFirstStart) {
  Rig r;
  r.toIdle();
  r.keepAlive(130000);
  EXPECT_EQ(r.count("evt", "health"), 0);
}

TEST(Health, ARecordCountsOnlyWhatCameSinceTheRecordBefore) {
  Rig r;
  manualSession(r);
  r.keepAlive(1000);
  r.w().send("{\"t\":\"cmd\",\"id\":");  // a damaged line
  r.w().monitor.now.linesDropped += 3;
  r.w().monitor.now.linkDrops += 1;
  r.w().monitor.now.minFreeBytes = 150000;
  r.keepAlive(60000);
  std::vector<std::string> h = events(r, "health");
  ASSERT_EQ(h.size(), 1u);
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, h[0]), DeserializationError::Ok);
  EXPECT_EQ(d["bad"], 1);
  EXPECT_EQ(d["tx_drop"], 3);
  EXPECT_EQ(d["links"], 1);
  EXPECT_EQ(d["mem"], 150000);
  r.keepAlive(60000);
  h = events(r, "health");
  ASSERT_EQ(h.size(), 2u);
  ASSERT_EQ(deserializeJson(d, h[1]), DeserializationError::Ok);
  EXPECT_EQ(d["bad"], 0);
  EXPECT_EQ(d["tx_drop"], 0);
  EXPECT_EQ(d["links"], 0);
  EXPECT_EQ(d["mem"], 150000);  // the lowest ever, not of the minute
}

TEST(Health, ASampleThatNeverArrivedIsCountedAndWidensTheGap) {
  Rig r;
  manualSession(r);
  r.keepAlive(1000);
  r.w().samplesToLose = 2;
  r.keepAlive(60000);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "health", d));
  EXPECT_EQ(d["missed"], 2);
  EXPECT_EQ(d["gap_us"], 37500);  // three sample periods of 12.5 ms
  r.keepAlive(60000);
  ASSERT_TRUE(r.last("evt", "health", d));
  EXPECT_EQ(d["missed"], 0);
  EXPECT_EQ(d["gap_us"], 12500);
}

TEST(Health, AFaultWritesTheRecordIntoTheSaveAfterIt) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().capture.lines.clear();
  r.w().runMs(1500);
  r.m().faultRaised(Fault::Encoder);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  r.w().runMs(600);
  EXPECT_EQ(r.count("evt", "health"), 1);
  EXPECT_TRUE(holdsLine(fileOf(r, kRun2), "\"code\":\"health\""));
  // Aborted is a wait state.
  r.w().runMs(130000);
  EXPECT_EQ(r.count("evt", "health"), 1);
}

TEST(Health, WithoutAMonitorTheRecordLeavesTheBoardsFiguresOut) {
  Rig r;
  r.m().setSystemMonitor(nullptr);
  manualSession(r);
  r.keepAlive(60000);
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "health", d));
  EXPECT_TRUE(d["mem"].isNull());
  EXPECT_TRUE(d["load"].isNull());
  EXPECT_TRUE(d["tx_drop"].isNull());
  EXPECT_TRUE(d["links"].isNull());
  EXPECT_EQ(d["missed"], 0);
}
