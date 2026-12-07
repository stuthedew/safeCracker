// A run file for the laptop's reader (dashboard/safecracker_dashboard/
// runfile.py), written by the firmware itself: a run held, unheld and
// ended by a fault, so the file holds every chunk type a run makes,
// the fault window's included. With SAFECRACKER_RUN_FIXTURE_DIR set the
// test writes the file and what this reader (run_file.h) found in it; the
// dashboard's test_runfile.py runs it so and compares the two readers.
#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "helpers.h"
#include "run_file.h"
#include "run_rig.h"

using safecracker::Fault;
using safecracker::State;
using test::expectWhole;
using test::kRun2;
using test::ParsedRun;
using test::quietSamples;
using test::Rig;
using test::toRunIdle;
using test::wheelPack;

namespace {

std::string jsonText(const std::string& s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char buf[8];
      (void)snprintf(buf, sizeof buf, "\\u%04x", c);
      out += buf;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string sampleJson(const safecracker::Sample& s) {
  return std::to_string(s.seq) + "," + std::to_string(s.tUs) + "," +
         std::to_string(s.steps) + "," + std::to_string(s.angleMdeg) + "," +
         std::to_string(s.raw) + "," + std::to_string(s.flags);
}

// What run_file.h read: the Info text, every sample of the Samples
// chunks by record number, the fault window's samples by sequence number,
// and every protocol line by record number.
std::string parsedJson(const ParsedRun& f) {
  std::string out = "{\"info\":" + jsonText(f.info) + ",\"samples\":[";
  bool first = true;
  for (const auto& [number, s] : f.samples) {
    out += (first ? "[" : ",[") + std::to_string(number) + "," + sampleJson(s) +
           "]";
    first = false;
  }
  out += "],\"window\":[";
  first = true;
  for (const auto& [seq, s] : f.window) {
    out += (first ? "[" : ",[") + sampleJson(s) + "]";
    first = false;
  }
  out += "],\"lines\":[";
  first = true;
  for (const auto& [number, rec] : f.records) {
    if (rec.sample) {
      continue;
    }
    out += (first ? "[" : ",[") + std::to_string(number) + "," +
           jsonText(rec.text) + "]";
    first = false;
  }
  out += "],\"window_chunks\":" + std::to_string(f.windowChunks) +
         ",\"sample_chunks\":" + std::to_string(f.sampleChunks) + "}\n";
  return out;
}

void writeFile(const std::string& path, const void* data, size_t len) {
  FILE* fh = fopen(path.c_str(), "wb");
  ASSERT_NE(fh, nullptr) << path;
  EXPECT_EQ(fwrite(data, 1, len, fh), len);
  EXPECT_EQ(fclose(fh), 0);
}

}  // namespace

TEST(LaptopDecoder, ARunEndedByAFaultAfterAHold) {
  Rig r(wheelPack());
  quietSamples(r);
  toRunIdle(r);
  ASSERT_TRUE(r.cmd("\"op\":\"start\"")) << r.lastWhy;
  ASSERT_TRUE(r.w().runUntil(State::Execute, 3000));
  r.w().runMs(4000);
  ASSERT_TRUE(r.cmd("\"op\":\"hold\""));
  ASSERT_TRUE(r.w().runUntil(State::Held, 1000));
  r.keepAlive(5000);  // samples not stored, which the fault window keeps
  ASSERT_TRUE(r.cmd("\"op\":\"unhold\""));
  ASSERT_TRUE(r.w().runUntil(State::Execute, 2000));
  r.w().runMs(4000);
  r.m().faultRaised(Fault::Encoder);
  ASSERT_TRUE(r.w().runUntil(State::Aborted, 200));
  r.w().runMs(2000);  // the save after the fault

  const auto it = r.w().fs.files.find(kRun2);
  ASSERT_NE(it, r.w().fs.files.end());
  const ParsedRun f = test::parseRun(it->second);
  expectWhole(f);
  EXPECT_GT(f.windowChunks, 0);
  EXPECT_GT(f.sampleChunks, 0);

  const char* dir = getenv("SAFECRACKER_RUN_FIXTURE_DIR");
  if (dir == nullptr || *dir == '\0') {
    return;  // only the dashboard's test asks for the files
  }
  const std::string base = std::string(dir) + "/fault_window_run";
  writeFile(base + ".scr", it->second.data(), it->second.size());
  const std::string json = parsedJson(f);
  writeFile(base + ".json", json.data(), json.size());
}
