// The lines the robot keeps in its own log beside the samples: the boot
// record, what it was told and what it did (design, "What is saved besides
// samples" and "Where the events go").
#include <string>
#include <vector>

#include "helpers.h"

using safecracker::Record;
using safecracker::RecordKind;
using safecracker::State;
using safecracker::Status;
using test::Rig;

namespace {

struct Stored {
  uint32_t number;
  uint8_t source;
  int64_t tUs;
  std::string text;
};

// Every line in the ring, oldest first, and the number of samples.
std::vector<Stored> storedLines(sim::World& w, size_t* samples = nullptr) {
  std::vector<Stored> out;
  auto rec = std::make_unique<Record>();
  size_t n = 0;
  for (uint32_t at = w.log.oldestNumber(); at < w.log.headNumber();) {
    if (w.log.readRecord(at, *rec) != Status::Ok) {
      ADD_FAILURE() << "record " << at << " cannot be read";
      break;
    }
    if (rec->kind == RecordKind::LineStart) {
      out.push_back({rec->number, rec->line.source, rec->line.tUs,
                     std::string(rec->line.text, rec->line.len)});
    } else {
      ++n;
    }
    at += rec->slots;
  }
  if (samples != nullptr) *samples = n;
  return out;
}

bool has(const std::string& text, const char* part) {
  return text.find(part) != std::string::npos;
}

// The first stored line holding `part`, or -1.
int find(const std::vector<Stored>& lines, const char* part, size_t from = 0) {
  for (size_t i = from; i < lines.size(); ++i) {
    if (has(lines[i].text, part)) return static_cast<int>(i);
  }
  return -1;
}

TEST(StoredLines, TheBootRecordIsTheFirstLineAfterEveryStart) {
  Rig r;
  r.toIdle();
  std::vector<Stored> lines = storedLines(r.w());
  ASSERT_GE(lines.size(), 3u);
  JsonDocument doc;
  ASSERT_EQ(deserializeJson(doc, lines[0].text), DeserializationError::Ok);
  EXPECT_EQ(doc["t"], "evt");
  EXPECT_EQ(doc["code"], "boot");
  EXPECT_EQ(doc["n"], 1);
  EXPECT_EQ(doc["reset"], "power_on");
  EXPECT_TRUE(doc["at"].isNull());
  EXPECT_EQ(doc["log"], "ram");
  EXPECT_EQ(doc["unsaved"], 0);
  EXPECT_EQ(lines[0].source, safecracker::kLineSent);
  // Then what the ring's opening found, run storage as this start found
  // it, and the first state.
  ASSERT_GE(lines.size(), 4u);
  EXPECT_TRUE(has(lines[1].text, "\"code\":\"ring\""));
  EXPECT_TRUE(has(lines[2].text, "\"code\":\"storage\""));
  EXPECT_TRUE(has(lines[3].text, "\"code\":\"state\""));
  EXPECT_EQ(r.m().bootCount(), 1u);

  int32_t kept = 0;
  ASSERT_TRUE(r.w().store.get("boot_n", kept));
  EXPECT_EQ(kept, 1);

  // A later start counts on, and names a failed assertion's place.
  Rig later;
  ASSERT_EQ(later.w().store.put("boot_n", 41), Status::Ok);
  later.m().begin(safecracker::ResetReason::Panic, "machine.cpp:123");
  lines = storedLines(later.w());
  ASSERT_GE(lines.size(), 1u);
  ASSERT_EQ(deserializeJson(doc, lines[0].text), DeserializationError::Ok);
  EXPECT_EQ(doc["code"], "boot");
  EXPECT_EQ(doc["n"], 42);
  EXPECT_EQ(doc["reset"], "panic");
  EXPECT_EQ(doc["at"], "machine.cpp:123");
}

// The line after the boot record says what the ring's opening found
// (docs/firmware/sample-log.md, "Initialization").
TEST(StoredLines, TheRingLineSaysWhatTheOpeningFound) {
  Rig a;
  a.toIdle();
  std::vector<Stored> lines = storedLines(a.w());
  ASSERT_GE(lines.size(), 2u);
  JsonDocument doc;
  ASSERT_EQ(deserializeJson(doc, lines[1].text), DeserializationError::Ok);
  EXPECT_EQ(doc["code"], "ring");
  EXPECT_EQ(doc["log"], "ram");
  EXPECT_EQ(doc["slots"], a.w().log.capacity());
  // A blank store: the ring was formatted and holds nothing.
  EXPECT_TRUE(doc["formatted"].as<bool>());
  EXPECT_EQ(doc["records"], 0);
  EXPECT_FALSE(doc["torn"].as<bool>());
  EXPECT_FALSE(doc["mark_ahead"].as<bool>());
  EXPECT_EQ(doc["cleared"], 0);
  const size_t before = lines.size();

  // The same ring after a restart that kept it (FRAM): not formatted, and
  // the lines of the first start are still in it.
  Rig b(a, true);
  b.m().begin(safecracker::ResetReason::PowerOn);
  lines = storedLines(b.w());
  ASSERT_GE(lines.size(), before + 2);
  EXPECT_TRUE(has(lines[before].text, "\"code\":\"boot\""));
  ASSERT_EQ(deserializeJson(doc, lines[before + 1].text),
            DeserializationError::Ok);
  EXPECT_EQ(doc["code"], "ring");
  EXPECT_FALSE(doc["formatted"].as<bool>());
  EXPECT_FALSE(doc["mark_lost"].as<bool>());
  EXPECT_GT(doc["records"].as<uint32_t>(), 0u);
}

TEST(StoredLines, ACountThatCannotBeReadStartsAgainAtOne) {
  Rig r;
  ASSERT_EQ(r.w().store.put("boot_n", -5), Status::Ok);
  r.toIdle();
  EXPECT_EQ(r.m().bootCount(), 1u);
  int32_t stored = 0;
  ASSERT_TRUE(r.w().store.get("boot_n", stored));
  EXPECT_EQ(stored, 1);
}

TEST(StoredLines, ACommandIsStoredWithItsLinkAndItsAnswer) {
  Rig r;
  r.toIdle();
  const size_t before = storedLines(r.w()).size();
  EXPECT_FALSE(r.cmd("\"op\":\"goto\",\"to\":10,\"dir\":1"));  // not in Idle
  const std::vector<Stored> lines = storedLines(r.w());
  ASSERT_EQ(lines.size(), before + 2);
  EXPECT_TRUE(has(lines[before].text, "\"op\":\"goto\""));
  EXPECT_EQ(lines[before].source, 1);  // the first link, plus 1
  EXPECT_TRUE(has(lines[before + 1].text, "\"t\":\"ack\""));
  EXPECT_TRUE(has(lines[before + 1].text, "\"ok\":false"));
  EXPECT_EQ(lines[before + 1].source, safecracker::kLineSent);
  EXPECT_LT(lines[before].number, lines[before + 1].number);
  EXPECT_EQ(r.m().linesNotStored(), 0u);
}

TEST(StoredLines, ACommandThatCannotBeUnderstoodIsStoredWithItsRefusal) {
  Rig r;
  r.toIdle();
  const size_t before = storedLines(r.w()).size();
  EXPECT_FALSE(r.cmd("\"op\":\"goto\",\"to\":\"north\""));
  EXPECT_EQ(r.lastWhy, "bad_command");
  std::vector<Stored> lines = storedLines(r.w());
  ASSERT_EQ(lines.size(), before + 2);
  EXPECT_TRUE(has(lines[before].text, "north"));
  EXPECT_TRUE(has(lines[before + 1].text, "bad_command"));
  // A line that is no command at all is counted, not stored.
  r.w().send("not json");
  EXPECT_EQ(storedLines(r.w()).size(), before + 2);
}

TEST(StoredLines, AHelloIsStoredAndTheStatusItIsAnsweredWithIsNot) {
  Rig r;
  r.toIdle();
  const size_t before = storedLines(r.w()).size();
  const size_t sent = r.w().capture.lines.size();
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  EXPECT_GT(r.w().capture.lines.size(), sent + 3);  // hello, state, ...
  const std::vector<Stored> lines = storedLines(r.w());
  ASSERT_EQ(lines.size(), before + 1);
  EXPECT_TRUE(has(lines[before].text, "\"t\":\"hello\""));
  EXPECT_EQ(lines[before].source, 1);
}

TEST(StoredLines, HeartbeatsAndTheListOfRunsAreNotStored) {
  Rig r;
  char path[safecracker::kRunPathBytes];
  safecracker::runPath(3, path, sizeof(path));
  r.w().fs.files[path] = std::vector<uint8_t>(10, 0);
  r.toIdle();
  const size_t before = storedLines(r.w()).size();
  r.w().send("{\"t\":\"ping\",\"n\":7}");
  EXPECT_EQ(storedLines(r.w()).size(), before);
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 50));
  const std::vector<Stored> lines = storedLines(r.w());
  ASSERT_EQ(lines.size(), before + 2);  // the command and its ack
  EXPECT_TRUE(has(lines[before].text, "\"op\":\"runs\""));
  EXPECT_TRUE(has(lines[before + 1].text, "\"t\":\"ack\""));
}

TEST(StoredLines, EventsLieBetweenTheSamplesInTheOrderTheyHappened) {
  Rig r;
  r.toManualExecute();
  ASSERT_TRUE(r.cmd("\"op\":\"goto\",\"to\":5,\"dir\":1")) << r.lastWhy;
  r.keepAlive(3000);
  size_t samples = 0;
  const std::vector<Stored> lines = storedLines(r.w(), &samples);
  EXPECT_GT(samples, 100u);
  const int told = find(lines, "\"op\":\"goto\"");
  ASSERT_GE(told, 0);
  const int done = find(lines, "\"t\":\"done\"", static_cast<size_t>(told));
  ASSERT_GE(done, 0) << "the move's result is stored after its command";
  // Samples were stored between the command and its result.
  EXPECT_GT(lines[done].number - lines[told].number,
            static_cast<uint32_t>(done - told) * 12u);
  // No sample line is stored as text, and the lines carry the robot's time.
  EXPECT_EQ(find(lines, "\"t\":\"d\""), -1);
  for (size_t i = 1; i < lines.size(); ++i) {
    EXPECT_LE(lines[i - 1].tUs, lines[i].tUs);
    EXPECT_LT(lines[i - 1].number, lines[i].number);
  }
  EXPECT_EQ(r.m().linesNotStored(), 0u);
}

}  // namespace
