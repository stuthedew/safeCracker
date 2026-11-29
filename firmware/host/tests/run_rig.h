// Helpers shared by the tests of the state machine's run storage: a rig
// brought to the start of a run, and readers of what flash then holds.
#pragma once
#include <memory>
#include <string>

#include "helpers.h"
#include "run_file.h"
#include "safecracker/checkpoint.h"

namespace test {

using safecracker::Checkpoint;
using safecracker::CheckpointFound;
using safecracker::State;

inline constexpr char kRun1[] = "/run_00000001.scr";
inline constexpr char kRun2[] = "/run_00000002.scr";

inline sim::LockParams wheelPack() {
  sim::LockParams p;
  p.wheelPack = sim::LockModelParams();
  return p;
}

// Idle in Production mode with the dial position set, the run settings of
// the wheel-pack model and two trial combinations, neither of which opens
// the lock. The dial position is set in a Manual session, which is run 1.
inline void toRunIdle(Rig& r) {
  r.toProductionIdle();
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":9000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":6000"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":1"));
  ASSERT_TRUE(r.cmd("\"op\":\"set\",\"k\":\"fin_past_mnum\",\"v\":8000"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[10,20,30]"));
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[40,50,60]"));
}

// These tests run for minutes of robot time, 80 samples a second. Their
// sample lines stay out of the wire log that the schema test reads line by
// line; every other line is still logged and checked (sim.h, CaptureLink).
inline void quietSamples(Rig& r) { r.w().capture.wireSamples = false; }

// Idle in Manual mode, where Start does not need the dial position.
inline void toManualIdle(Rig& r) {
  r.toIdle();
  r.runSettings();
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  ASSERT_TRUE(r.cmd("\"op\":\"mode\",\"mode\":\"manual\""));
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
}

inline ParsedRun fileOf(Rig& r, const char* path) {
  const auto it = r.w().fs.files.find(path);
  if (it == r.w().fs.files.end()) {
    ADD_FAILURE() << "no file " << path;
    return ParsedRun{};
  }
  return parseRun(it->second);
}

// The file holds every ring record from its first to its last, each once.
inline void expectWhole(const ParsedRun& f) {
  EXPECT_TRUE(f.formatSeen);
  EXPECT_EQ(f.badChunks, 0);
  EXPECT_EQ(f.dupes, 0);
  EXPECT_EQ(f.gaps, 0);
  ASSERT_FALSE(f.records.empty());
  uint32_t expect = f.records.begin()->first;
  for (const auto& [number, rec] : f.records) {
    if (number != expect) {
      ADD_FAILURE() << "record " << expect << " is missing";
      return;
    }
    // A line takes one slot for its first 14 bytes and one more for each
    // 23 bytes after them (design, "Where the events go").
    expect = number + (rec.sample ? 1 : 1 + (rec.text.size() + 8) / 23);
  }
  EXPECT_EQ(f.lastRecord, expect - 1);
}

inline bool holdsLine(const ParsedRun& f, const char* part) {
  for (const auto& [number, rec] : f.records) {
    if (!rec.sample && rec.text.find(part) != std::string::npos) return true;
  }
  return false;
}

// The newest valid checkpoint in flash, read as the robot reads it. The
// reader has a lock of its own: the state machine holds the robot's flash
// lock for the whole of every move.
inline Checkpoint stored(Rig& r) {
  auto cp = std::make_unique<Checkpoint>();
  safecracker::CheckpointReport rep{};
  sim::NoLock lock;
  safecracker::Checkpoints reader(r.w().checkpointStore, lock, r.w().stepper);
  reader.load(*cp, rep);
  EXPECT_EQ(rep.found, CheckpointFound::Valid);
  return *cp;
}

}  // namespace test
