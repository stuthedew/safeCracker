// The laptop's copy of a run, through the state machine on the simulator
// (docs/firmware/run-storage.md, "Full flash"; design, "Copying a run as
// built"): `run_read` sends a run file's bytes, `run_copied` marks the run
// once the laptop's size and CRC-32 match, and a run held by a full flash
// goes on by itself after that.
#include <gtest/gtest.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "run_rig.h"
#include "safecracker/crc32.h"
#include "safecracker/run_store.h"

using safecracker::State;
using test::kRun1;
using test::kRun2;
using test::quietSamples;
using test::Rig;
using test::stored;
using test::toRunIdle;
using test::wheelPack;

namespace {

// Base 64 text back into bytes (RFC 4648, section 4). False for text that
// is not base 64 with padding.
bool decoded(const std::string& text, std::vector<uint8_t>& out) {
  static const std::string alphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (text.size() % 4 != 0) return false;
  for (size_t i = 0; i < text.size(); i += 4) {
    uint32_t group = 0;
    int pad = 0;
    for (size_t k = 0; k < 4; ++k) {
      const char c = text[i + k];
      const size_t v = alphabet.find(c);
      if (c == '=' && i + 4 == text.size() && k >= 2) {
        ++pad;
        group <<= 6;
      } else if (v == std::string::npos || pad > 0) {
        return false;
      } else {
        group = (group << 6) | static_cast<uint32_t>(v);
      }
    }
    out.push_back(static_cast<uint8_t>(group >> 16));
    if (pad < 2) out.push_back(static_cast<uint8_t>(group >> 8));
    if (pad < 1) out.push_back(static_cast<uint8_t>(group));
  }
  return true;
}

// What one `run_read` brought: the bytes of its `run_data` lines, checked
// to follow one another from `at`, and its closing line.
struct Read {
  bool accepted = false;
  std::vector<uint8_t> bytes;
  bool closed = false;
  bool ok = false;
  std::string why;
  uint32_t n = 0;
  uint32_t fileBytes = 0;
};

// With `stopAtMs` 0 or more, `run_read_stop` is sent that many ms into the
// read.
Read readRun(Rig& r, uint32_t run, uint32_t at, uint32_t len, int maxMs = 20000,
             int stopAtMs = -1) {
  Read out;
  const size_t first = r.w().capture.lines.size();
  out.accepted = r.cmd("\"op\":\"run_read\",\"run\":" + std::to_string(run) +
                       ",\"at\":" + std::to_string(at) +
                       ",\"len\":" + std::to_string(len));
  if (!out.accepted) return out;
  size_t seen = first;
  uint32_t next = at;
  JsonDocument d;
  for (int ms = 0; ms < maxMs && !out.closed; ++ms) {
    if (ms % 125 == 0) r.w().send("{\"t\":\"ping\",\"n\":1}");
    if (ms == stopAtMs) {
      EXPECT_TRUE(r.cmd("\"op\":\"run_read_stop\"")) << r.lastWhy;
    }
    r.w().step();
    for (; seen < r.w().capture.lines.size(); ++seen) {
      const std::string& line = r.w().capture.lines[seen];
      EXPECT_LE(line.size(), safecracker::kMaxLine);
      if (deserializeJson(d, line) != DeserializationError::Ok) continue;
      if (d["t"] == "run_data") {
        EXPECT_EQ(d["run"].as<uint32_t>(), run);
        EXPECT_EQ(d["at"].as<uint32_t>(), next);
        const size_t before = out.bytes.size();
        EXPECT_TRUE(decoded(d["b64"].as<std::string>(), out.bytes));
        EXPECT_LE(out.bytes.size() - before, safecracker::kRunDataBytes);
        next = at + static_cast<uint32_t>(out.bytes.size());
      } else if (d["t"] == "evt" && d["code"] == "run_read") {
        out.closed = true;
        out.ok = d["ok"].as<bool>();
        out.why = d["why"] | "";
        out.n = d["n"].as<uint32_t>();
        out.fileBytes = d["bytes"].as<uint32_t>();
        EXPECT_EQ(d["run"].as<uint32_t>(), run);
        EXPECT_EQ(d["at"].as<uint32_t>(), at);
      }
    }
  }
  return out;
}

// Sends `run_copied` and returns the `run_copied` event's `why`, "" for
// `ok` true, or "?" when no event came.
std::string markCopied(Rig& r, uint32_t run, uint32_t bytes, uint32_t crc) {
  if (!r.cmd("\"op\":\"run_copied\",\"run\":" + std::to_string(run) +
             ",\"bytes\":" + std::to_string(bytes) +
             ",\"crc\":" + std::to_string(crc))) {
    return "refused:" + r.lastWhy;
  }
  if (!r.runUntilEvent("run_copied", 5000)) return "?";
  JsonDocument d;
  if (!r.last("evt", "run_copied", d)) return "?";
  EXPECT_EQ(d["run"].as<uint32_t>(), run);
  return d["ok"].as<bool>() ? "" : (d["why"] | "?");
}

// A Manual session, a minute long unless `ms` says otherwise, stopped:
// run 1, whose file is finished. At a stand the first minute gives about
// 16 kB and five give 51 kB, so a file of more than one part
// (kRunReadBytes) takes ten.
void manualSession(Rig& r, int ms = 60000) {
  quietSamples(r);
  r.toManualExecute();
  r.keepAlive(ms);
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 1000));
  r.w().runMs(200);
}

const std::vector<uint8_t>& file(Rig& r, const char* path) {
  static const std::vector<uint8_t> none;
  const auto it = r.w().fs.files.find(path);
  if (it == r.w().fs.files.end()) {
    ADD_FAILURE() << "no file " << path;
    return none;
  }
  return it->second;
}

}  // namespace

TEST(RunCopy, AWholeRunComesBackByteForByte) {
  Rig r;
  manualSession(r, 600000);
  const std::vector<uint8_t> want = file(r, kRun1);
  ASSERT_GT(want.size(), safecracker::kRunReadBytes + 1000);  // two parts
  const Read got = readRun(r, 1, 0, UINT32_MAX);
  ASSERT_TRUE(got.accepted) << r.lastWhy;
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok) << got.why;
  EXPECT_EQ(got.bytes, want);
  EXPECT_EQ(got.n, want.size());
  EXPECT_EQ(got.fileBytes, want.size());
  // The file's bytes are not stored in the ring as lines.
  EXPECT_EQ(r.m().state(), State::Stopped);
}

TEST(RunCopy, APartIsReadFromAnyByte) {
  Rig r;
  manualSession(r);
  const std::vector<uint8_t> want = file(r, kRun1);
  const uint32_t size = static_cast<uint32_t>(want.size());
  ASSERT_GT(size, 9000u);
  // A part that starts and ends inside lines and crosses two reads.
  Read got = readRun(r, 1, 8000, 500);
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok);
  EXPECT_EQ(got.bytes,
            std::vector<uint8_t>(want.begin() + 8000, want.begin() + 8500));
  EXPECT_EQ(got.fileBytes, size);
  // The last bytes, with more asked for than the file has.
  got = readRun(r, 1, size - 10, 1000);
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok);
  EXPECT_EQ(got.bytes, std::vector<uint8_t>(want.end() - 10, want.end()));
  // At the end and past it: no byte, and the size.
  got = readRun(r, 1, size, 100);
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok);
  EXPECT_EQ(got.n, 0u);
  EXPECT_EQ(got.fileBytes, size);
  got = readRun(r, 1, 100, 0);  // no byte asked for
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok);
  EXPECT_EQ(got.n, 0u);
}

TEST(RunCopy, ARunIsMarkedOnlyWhenSizeAndCrcMatch) {
  Rig r;
  manualSession(r);
  const std::vector<uint8_t> want = file(r, kRun1);
  const uint32_t size = static_cast<uint32_t>(want.size());
  const uint32_t crc = safecracker::crc32(want.data(), want.size());
  EXPECT_EQ(markCopied(r, 1, size, crc ^ 1U), "copy_mismatch");
  EXPECT_EQ(markCopied(r, 1, size - 1, crc), "copy_mismatch");
  EXPECT_EQ(markCopied(r, 7, size, crc), "not_found");
  EXPECT_EQ(r.w().fs.files.count(kRun1), 1u);
  EXPECT_EQ(markCopied(r, 1, size, crc), "");
  EXPECT_EQ(r.w().fs.files.count(kRun1), 0u);
  EXPECT_EQ(r.w().fs.files.count("/run_00000001.cpy"), 1u);
  // The list says so, and the copied run can still be read.
  ASSERT_TRUE(r.cmd("\"op\":\"runs\""));
  ASSERT_TRUE(r.runUntilEvent("runs", 1000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run", d));
  EXPECT_EQ(d["run"], 1);
  EXPECT_EQ(d["copied"], true);
  const Read again = readRun(r, 1, 0, UINT32_MAX);
  ASSERT_TRUE(again.closed);
  EXPECT_EQ(again.bytes, want);
  // Marked once: the uncopied name is gone.
  EXPECT_EQ(markCopied(r, 1, size, crc), "not_found");
}

TEST(RunCopy, IsRefusedWhereFlashMayNotBeRead) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  // Fields missing or out of range.
  EXPECT_FALSE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0"));
  EXPECT_EQ(r.lastWhy, "bad_command");
  EXPECT_FALSE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":-1,\"len\":5"));
  EXPECT_FALSE(r.cmd("\"op\":\"run_copied\",\"run\":1,\"bytes\":5"));
  // A run that does not exist is answered by the closing line.
  Read got = readRun(r, 9, 0, 100);
  ASSERT_TRUE(got.closed);
  EXPECT_FALSE(got.ok);
  EXPECT_EQ(got.why, "not_found");
  // While a read is in course: a second one, the list and Start wait.
  ASSERT_TRUE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":100000"));
  EXPECT_FALSE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":10"));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"start\""));
  EXPECT_EQ(r.lastWhy, "busy");
  ASSERT_TRUE(r.runUntilEvent("run_read", 20000));
  // In Execute the motor may turn: the list and the mark are refused. A
  // read is taken and waits for a stop (CopyingDuringARun below).
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  EXPECT_FALSE(r.cmd("\"op\":\"run_copied\",\"run\":1,\"bytes\":1,\"crc\":1"));
  EXPECT_EQ(r.lastWhy, "wrong_state");
  // Stopped with the run in progress: its file is still open for a resume.
  // It is read as far as its last save, and is not marked.
  ASSERT_TRUE(r.cmd("\"op\":\"stop\""));
  ASSERT_TRUE(r.w().runUntil(State::Stopped, 3000));
  r.w().runMs(200);
  got = readRun(r, 2, 0, UINT32_MAX);
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok) << got.why;
  EXPECT_EQ(got.bytes, file(r, kRun2));
  EXPECT_EQ(markCopied(r, 2, 1, 1), "run_open");
  // Without a file system nothing is read.
  Rig bare;
  bare.w().storage.setFileSystemState(safecracker::FileSystemState::Failed);
  bare.toIdle();
  EXPECT_FALSE(bare.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":10"));
  EXPECT_EQ(bare.lastWhy, "no_storage");
}

TEST(RunCopy, AHelloEndsARead) {
  Rig r;
  manualSession(r);
  ASSERT_TRUE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":100000"));
  r.w().runMs(3);
  const int closings = r.count("evt", "run_read");
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  r.w().runMs(2000);
  EXPECT_EQ(r.count("evt", "run_read"), closings);  // nobody waits for it
  const Read got = readRun(r, 1, 0, 10);  // and the next read is taken
  ASSERT_TRUE(got.accepted) << r.lastWhy;
  ASSERT_TRUE(got.closed);
  EXPECT_EQ(got.n, 10u);
}

// The list of runs waits for room on the link. `roomBytes` here leaves room
// for answers only, so the list stays in course: read, but not yet sent.
void holdTheList(Rig& r) {
  const size_t answers = safecracker::kAnswerReserveBytes +
                         safecracker::kMaxLine +
                         safecracker::kQueuedLineOverhead - 1;
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  for (int ms = 0; ms < 50; ++ms) {
    r.w().capture.roomBytes = answers;
    r.w().step();
  }
  r.w().capture.roomBytes = answers;
  ASSERT_EQ(r.count("evt", "runs"), 0);
}

// While the list of runs is sent, a copy, a read and a second list wait:
// one at a time, as in runCopyRefusal().
TEST(RunCopy, WhileTheListIsSentACopyOrAReadWaits) {
  Rig r;
  manualSession(r);
  holdTheList(r);
  EXPECT_FALSE(r.cmd("\"op\":\"run_copied\",\"run\":1,\"bytes\":1,\"crc\":1"));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":10"));
  EXPECT_EQ(r.lastWhy, "busy");
  EXPECT_FALSE(r.cmd("\"op\":\"runs\""));
  EXPECT_EQ(r.lastWhy, "busy");
  r.w().capture.roomBytes = SIZE_MAX;
  ASSERT_TRUE(r.runUntilEvent("runs", 100));
  EXPECT_EQ(r.count("evt", "run"), 1);
  const Read got = readRun(r, 1, 0, 10);  // and then the read is taken
  ASSERT_TRUE(got.accepted) << r.lastWhy;
  EXPECT_TRUE(got.ok) << got.why;
}

// A list belongs to the host that asked: a `hello` ends it unsent, as it
// ends a read (AHelloEndsARead).
TEST(RunCopy, AHelloEndsAListOfRuns) {
  Rig r;
  manualSession(r);
  holdTheList(r);
  r.w().send("{\"t\":\"hello\",\"proto\":1}");
  r.w().runMs(5);
  r.w().capture.roomBytes = SIZE_MAX;
  r.w().runMs(500);
  EXPECT_EQ(r.count("evt", "runs"), 0);  // nobody waits for it
  EXPECT_EQ(r.count("evt", "run"), 0);
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;  // the next is taken
  ASSERT_TRUE(r.runUntilEvent("runs", 100));
  EXPECT_EQ(r.count("evt", "run"), 1);
}

// `run_read_stop` ends a read in course: its closing line says how far it
// went, the bytes sent before it are good, and the next read goes on from
// there. MAVLink: LOG_REQUEST_END, "Stop log transfer and resume normal
// logging" (common.xml, message 122).
TEST(RunCopy, AStopEndsAReadAndTheNextGoesOnFromThere) {
  // At 0 and 1 ms the Storage task reads the first part, at 2 ms the second.
  for (const int stopAtMs : {0, 1, 2}) {
    SCOPED_TRACE(stopAtMs);
    Rig r;
    manualSession(r, 600000);
    const std::vector<uint8_t> want = file(r, kRun1);
    ASSERT_GT(want.size(), safecracker::kRunReadBytes);  // two parts
    const Read first = readRun(r, 1, 0, UINT32_MAX, 20000, stopAtMs);
    ASSERT_TRUE(first.accepted) << r.lastWhy;
    ASSERT_TRUE(first.closed);
    EXPECT_FALSE(first.ok);
    EXPECT_EQ(first.why, "stopped");
    EXPECT_EQ(first.n, first.bytes.size());
    ASSERT_LT(first.bytes.size(), want.size());
    // Nothing more of the stopped read arrives.
    const int lines = r.count("run_data", nullptr);
    r.w().runMs(500);
    EXPECT_EQ(r.count("run_data", nullptr), lines);
    Read rest = readRun(r, 1, first.n, UINT32_MAX);
    ASSERT_TRUE(rest.accepted) << r.lastWhy;
    EXPECT_TRUE(rest.ok) << rest.why;
    std::vector<uint8_t> whole = first.bytes;
    whole.insert(whole.end(), rest.bytes.begin(), rest.bytes.end());
    EXPECT_EQ(whole, want);
  }
}

// A stop while the lines of a part go out: the link takes a few lines a
// pass, so the stop comes between two lines of the first part.
TEST(RunCopy, AStopBetweenTheLinesOfAPartEndsTheReadThere) {
  Rig r;
  manualSession(r);
  const std::vector<uint8_t> want = file(r, kRun1);
  const size_t line = safecracker::kMaxLine + safecracker::kQueuedLineOverhead;
  const size_t first = r.w().capture.lines.size();
  ASSERT_TRUE(r.cmd("\"op\":\"run_read\",\"run\":1,\"at\":0,\"len\":100000"));
  for (int ms = 0; ms < 5; ++ms) {
    r.w().capture.roomBytes = safecracker::kAnswerReserveBytes + 4 * line;
    r.w().step();
  }
  r.w().capture.roomBytes = SIZE_MAX;
  ASSERT_TRUE(r.cmd("\"op\":\"run_read_stop\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_read", 100));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_read", d));
  EXPECT_FALSE(d["ok"].as<bool>());
  EXPECT_EQ(d["why"], "stopped");
  const uint32_t n = d["n"].as<uint32_t>();
  EXPECT_GT(n, 0u);
  EXPECT_LT(n, safecracker::kRunReadBytes);  // within the first part
  EXPECT_EQ(d["bytes"].as<uint32_t>(), want.size());
  // The lines sent hold exactly those n bytes of the file.
  std::vector<uint8_t> got;
  for (size_t i = first; i < r.w().capture.lines.size(); ++i) {
    if (deserializeJson(d, r.w().capture.lines[i]) ==
            DeserializationError::Ok &&
        d["t"] == "run_data") {
      EXPECT_TRUE(decoded(d["b64"].as<std::string>(), got));
    }
  }
  ASSERT_EQ(got.size(), n);
  EXPECT_TRUE(std::equal(got.begin(), got.end(), want.begin()));
}

// With no read in course the command is accepted and changes nothing, in
// every state, as ArduPilot's and PX4's handlers of LOG_REQUEST_END are.
TEST(RunCopy, AStopWithNoReadInCourseIsAccepted) {
  Rig r;
  manualSession(r);
  const int closings = r.count("evt", "run_read");
  ASSERT_TRUE(r.cmd("\"op\":\"run_read_stop\"")) << r.lastWhy;
  r.w().runMs(500);
  EXPECT_EQ(r.count("evt", "run_read"), closings);
  // And with the driver enabled, where a read would be refused.
  ASSERT_TRUE(r.cmd("\"op\":\"reset\""));
  ASSERT_TRUE(r.w().runUntil(State::Idle, 2000));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.cmd("\"op\":\"run_read_stop\"")) << r.lastWhy;
}

// A hold after a save that failed waits for the laptop, or for a person, as
// long as that takes. Held is a state that waits for a command, so no
// sample is stored in it and the ring does not fill; before, it filled
// within 100 s and the hold ended in the fault `sample_log`. The readings
// from before the hold stay in the ring.
TEST(RunCopy, AFullFlashHoldWaitsWithoutStoringSamples) {
  Rig r(wheelPack());
  quietSamples(r);
  std::vector<uint8_t> old(100000, 0x5A);
  r.w().fs.files[kRun1] = old;
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.runUntilEvent("trial", 200000));
  ASSERT_TRUE(r.runUntilEvent("save", 100));
  size_t used = 0;
  for (const auto& [name, bytes] : r.w().fs.files) used += bytes.size();
  r.w().fs.capacity = used;  // flash is full from here on
  ASSERT_TRUE(r.runUntilEvent("save", 200000));
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  r.w().runMs(500);

  // Ten minutes: six times the length of the ring.
  const uint32_t next = r.w().log.nextSeq();
  const uint32_t taken = r.w().sampler.nextSeq();
  const uint32_t left = r.w().sampler.notStored();
  r.keepAlive(600000);
  EXPECT_EQ(r.m().state(), State::Held);
  EXPECT_EQ(r.m().fault(), safecracker::Fault::None);
  EXPECT_EQ(r.w().log.nextSeq(), next);
  EXPECT_GT(r.w().sampler.notStored() - left, 600u * 80u * 9u / 10u);
  EXPECT_EQ(r.w().sampler.notStored() - left, r.w().sampler.nextSeq() - taken);

  // The laptop copies the old run; the save goes through and the run goes
  // on to its end.
  const Read got = readRun(r, 1, 0, UINT32_MAX);
  ASSERT_TRUE(got.ok) << got.why;
  EXPECT_EQ(markCopied(r, 1, static_cast<uint32_t>(got.bytes.size()),
                       safecracker::crc32(got.bytes.data(), got.bytes.size())),
            "");
  ASSERT_TRUE(r.w().runUntil(State::Execute, 5000));
  r.w().runMs(100);
  // The stored numbers jump over the samples of the hold.
  EXPECT_GT(r.w().log.nextSeq(), next + 600u * 80u * 9u / 10u);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
}

// A run outgrows its room, and flash holds one older run that the laptop
// has not copied. The robot holds with `flash_full`; the laptop copies the
// old run in Held; the save then deletes it, goes through, and the robot
// unholds by itself.
TEST(RunCopy, AFullFlashHoldEndsOnceARunIsCopied) {
  Rig r(wheelPack());
  quietSamples(r);
  // An old run of 100 kB, there before this start: run 1.
  std::vector<uint8_t> old(100000);
  for (size_t i = 0; i < old.size(); ++i) {
    old[i] = static_cast<uint8_t>(i * 7 + i / 251);
  }
  r.w().fs.files[kRun1] = old;
  toRunIdle(r);  // its Manual session is run 2
  ASSERT_TRUE(r.cmd("\"op\":\"trial\",\"n\":[35,80,53]"));
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  ASSERT_TRUE(r.runUntilEvent("trial", 200000));
  ASSERT_TRUE(r.runUntilEvent("save", 100));
  // Flash is full from here on.
  size_t used = 0;
  for (const auto& [name, bytes] : r.w().fs.files) used += bytes.size();
  r.w().fs.capacity = used;
  ASSERT_TRUE(r.runUntilEvent("save", 200000));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["why"], "flash_full");
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  // A dashboard that connects now asks for the list first, to know which
  // run to copy: it is taken in Held, and names the old run as not copied.
  r.w().capture.lines.clear();
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("runs", 100));
  ASSERT_TRUE(r.last("evt", "runs", d));
  EXPECT_TRUE(d["ok"].as<bool>());
  EXPECT_EQ(d["n"], 3);  // the old run, the Manual session, this run
  bool oldListed = false;
  for (const std::string& line : r.w().capture.lines) {
    if (deserializeJson(d, line) == DeserializationError::Ok &&
        d["t"] == "evt" && d["code"] == "run" && d["run"] == 1) {
      oldListed = true;
      EXPECT_FALSE(d["copied"].as<bool>());
      EXPECT_EQ(d["bytes"].as<size_t>(), old.size());
    }
  }
  EXPECT_TRUE(oldListed);
  EXPECT_EQ(r.m().state(), State::Held);
  // The laptop copies the old run while the robot is held.
  const Read got = readRun(r, 1, 0, UINT32_MAX);
  ASSERT_TRUE(got.accepted) << r.lastWhy;
  ASSERT_TRUE(got.closed);
  EXPECT_TRUE(got.ok) << got.why;
  ASSERT_EQ(got.bytes, old);
  EXPECT_EQ(r.m().state(), State::Held);
  EXPECT_EQ(r.count("evt", "fault"), 0);
  EXPECT_EQ(markCopied(r, 1, static_cast<uint32_t>(got.bytes.size()),
                       safecracker::crc32(got.bytes.data(), got.bytes.size())),
            "");
  // The save is tried again by itself, deletes the copied run, and the run
  // goes on with no Unhold from the host.
  ASSERT_TRUE(r.runUntilEvent("save", 2000));
  ASSERT_TRUE(r.last("evt", "save", d));
  EXPECT_EQ(d["ok"], true);
  EXPECT_EQ(r.w().fs.files.count("/run_00000001.cpy"), 0u);
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  EXPECT_EQ(r.count("evt", "fault"), 0);
  ASSERT_TRUE(r.w().runUntil(State::Complete, 400000));
}

// Copying during a run (design, "Copying during a run as built"). A read
// of the run in progress waits while the dial turns, takes one part of the
// file at each stop for a save, and sends that part's lines during the
// moves that follow. It ends at the file's last save.
namespace {

// The run in progress, Production mode, after `saves` saves.
void runWithSaves(Rig& r, int saves) {
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  for (int i = 0; i < saves; ++i) {
    ASSERT_TRUE(r.runUntilEvent("save", 400000)) << i;
  }
}

// What a read during a run brought, and when: the number of `save` events
// before each `run_data` line.
struct RunRead {
  Read read;
  std::vector<int> savesBefore;
};

RunRead readDuringRun(Rig& r, uint32_t at, int maxMs) {
  RunRead out;
  const size_t first = r.w().capture.lines.size();
  out.read.accepted =
      r.cmd("\"op\":\"run_read\",\"run\":2,\"at\":" + std::to_string(at) +
            ",\"len\":4294967295");
  if (!out.read.accepted) return out;
  size_t seen = first;
  int saves = 0;
  uint32_t next = at;
  JsonDocument d;
  for (int ms = 0; ms < maxMs && !out.read.closed; ++ms) {
    r.w().step();
    for (; seen < r.w().capture.lines.size(); ++seen) {
      if (deserializeJson(d, r.w().capture.lines[seen]) !=
          DeserializationError::Ok) {
        continue;
      }
      if (d["t"] == "evt" && d["code"] == "save") {
        ++saves;
      } else if (d["t"] == "run_data") {
        EXPECT_EQ(d["at"].as<uint32_t>(), next);
        const size_t before = out.read.bytes.size();
        EXPECT_TRUE(decoded(d["b64"].as<std::string>(), out.read.bytes));
        next += static_cast<uint32_t>(out.read.bytes.size() - before);
        out.savesBefore.push_back(saves);
      } else if (d["t"] == "evt" && d["code"] == "run_read") {
        out.read.closed = true;
        out.read.ok = d["ok"].as<bool>();
        out.read.why = d["why"] | "";
        out.read.n = d["n"].as<uint32_t>();
        out.read.fileBytes = d["bytes"].as<uint32_t>();
      }
    }
  }
  return out;
}

}  // namespace

// No move starts while flash is read, so Unhold waits for a list of runs
// that was asked for in Held.
TEST(RunCopy, UnholdWaitsForTheListAskedForInHeld) {
  Rig r(wheelPack());
  runWithSaves(r, 1);
  ASSERT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 5000));
  r.w().storageRuns = false;
  ASSERT_TRUE(r.cmd("\"op\":\"runs\"")) << r.lastWhy;
  ASSERT_TRUE(r.cmd("\"op\":\"unhold\"")) << r.lastWhy;
  r.w().runMs(500);
  EXPECT_EQ(r.m().state(), State::Unholding);
  EXPECT_FALSE(r.w().stepper.isRunning());
  r.w().storageRuns = true;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 1000));
  EXPECT_EQ(r.count("evt", "fault"), 0);
}

TEST(RunCopy, ARunInProgressIsReadAtTheNextStopForASave) {
  Rig r(wheelPack());
  ASSERT_NO_FATAL_FAILURE(runWithSaves(r, 3));
  r.w().runMs(2000);  // into the next position's moves
  const RunRead got = readDuringRun(r, 0, 400000);
  ASSERT_TRUE(got.read.accepted) << r.lastWhy;
  ASSERT_TRUE(got.read.closed);
  // A part read while the motor turned would close the read with `ok`
  // false (RunStore::readRun refuses it).
  EXPECT_TRUE(got.read.ok) << got.read.why;
  ASSERT_FALSE(got.savesBefore.empty());
  EXPECT_EQ(got.savesBefore.front(), 1);  // nothing before the next stop
  EXPECT_EQ(got.read.n, got.read.bytes.size());
  EXPECT_EQ(got.read.n, got.read.fileBytes);  // up to that save
  // The file has grown since only by appended saves.
  const std::vector<uint8_t>& now = file(r, kRun2);
  ASSERT_GE(now.size(), got.read.bytes.size());
  EXPECT_TRUE(
      std::equal(got.read.bytes.begin(), got.read.bytes.end(), now.begin()));
  EXPECT_EQ(r.m().state(), State::Execute);
  EXPECT_EQ(r.m().fault(), safecracker::Fault::None);
  // The next read goes on from there and brings what the next save added.
  const RunRead more = readDuringRun(r, got.read.n, 400000);
  ASSERT_TRUE(more.read.closed);
  EXPECT_TRUE(more.read.ok) << more.read.why;
  EXPECT_GT(more.read.n, 0u);
  const std::vector<uint8_t>& later = file(r, kRun2);
  EXPECT_TRUE(std::equal(more.read.bytes.begin(), more.read.bytes.end(),
                         later.begin() + got.read.n));
}

// A copy that has fallen behind catches up a part a stop: a part is larger
// than what a position adds to the file.
TEST(RunCopy, ACopyBehindTheRunCatchesUpAPartAStop) {
  Rig r(wheelPack());
  // Past one part of file: about 8 to 11 kB a save on the simulator.
  ASSERT_NO_FATAL_FAILURE(runWithSaves(r, 9));
  ASSERT_GT(file(r, kRun2).size(), safecracker::kRunReadBytes);
  r.w().runMs(2000);
  const RunRead got = readDuringRun(r, 0, 600000);
  ASSERT_TRUE(got.read.closed);
  EXPECT_TRUE(got.read.ok) << got.read.why;
  ASSERT_GT(got.read.n, safecracker::kRunReadBytes);
  // The first part at the next stop, the rest at the one after it.
  EXPECT_EQ(got.savesBefore.front(), 1);
  EXPECT_EQ(
      got.savesBefore[safecracker::kRunReadBytes / safecracker::kRunDataBytes],
      2);
  EXPECT_EQ(got.read.n, got.read.fileBytes);
  const std::vector<uint8_t>& now = file(r, kRun2);
  EXPECT_TRUE(
      std::equal(got.read.bytes.begin(), got.read.bytes.end(), now.begin()));
  EXPECT_EQ(r.m().fault(), safecracker::Fault::None);
}

// While a read waits for a stop, Start, the list and a second read are
// refused `busy`, and `run_read_stop` ends it with nothing sent.
TEST(RunCopy, AReadThatWaitsForAStopCanBeStopped) {
  Rig r(wheelPack());
  ASSERT_NO_FATAL_FAILURE(runWithSaves(r, 2));
  r.w().runMs(2000);
  ASSERT_TRUE(r.cmd("\"op\":\"run_read\",\"run\":2,\"at\":0,\"len\":100"));
  EXPECT_FALSE(r.cmd("\"op\":\"run_read\",\"run\":2,\"at\":0,\"len\":10"));
  EXPECT_EQ(r.lastWhy, "busy");
  r.w().runMs(500);
  EXPECT_EQ(r.count("run_data", nullptr), 0);
  ASSERT_TRUE(r.cmd("\"op\":\"run_read_stop\"")) << r.lastWhy;
  ASSERT_TRUE(r.runUntilEvent("run_read", 100));
  JsonDocument d;
  ASSERT_TRUE(r.last("evt", "run_read", d));
  EXPECT_FALSE(d["ok"].as<bool>());
  EXPECT_EQ(d["why"], "stopped");
  EXPECT_EQ(d["n"], 0);
  // The next stop reads nothing, and the run goes on.
  ASSERT_TRUE(r.runUntilEvent("save", 400000));
  r.w().runMs(500);
  EXPECT_EQ(r.count("run_data", nullptr), 0);
  EXPECT_EQ(r.m().state(), State::Execute);
}
