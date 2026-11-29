// Reads a run file as the laptop will: chunk by chunk, each with its CRC
// (docs/firmware/run-storage.md, "The run file"). Shared by the tests of
// the run store and of the state machine's saves.
#pragma once
#include <gtest/gtest.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "safecracker/crc32.h"
#include "safecracker/run_store.h"

namespace test {

// One record as the test expects to find it in the file.
struct Want {
  bool sample;
  uint32_t seq;
  std::string text;
};

// Reads every chunk of a run file, checks each CRC, and collects the
// records by ring record number. `dupes` counts records stored twice.
struct ParsedRun {
  bool formatSeen = false;
  std::string info;
  std::map<uint32_t, Want> records;
  // Record numbers seen under the ring id of the chunk being read. A ring
  // that was formatted numbers its records from 1 again under a new id, so
  // a number counts as stored twice only within one ring id.
  std::set<uint32_t> inRing;
  uint32_t ringId = 0;
  int rings = 0;  // ring ids the file's record chunks carry, one after another
  int dupes = 0;
  int gaps = 0;
  int badChunks = 0;
  int sampleChunks = 0;
  uint32_t lastRecord = 0;
  std::map<uint32_t, safecracker::Sample> samples;  // from Samples chunks
  // From Window chunks, by sequence number: the fault window's samples.
  std::map<uint32_t, safecracker::Sample> window;
  int windowChunks = 0;
};

inline uint32_t le32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

inline void parseRecords(const uint8_t* p, size_t len, ParsedRun& out) {
  size_t at = 0;
  while (at < len) {
    const uint8_t tag = p[at];
    const uint32_t number = le32(p + at + 1);
    Want w{};
    if (tag == 1) {
      w.sample = true;
      w.seq = le32(p + at + 5);
      at += 31;
    } else {
      ASSERT_EQ(tag, 2);
      const size_t n = p[at + 15] | (p[at + 16] << 8);
      w.text.assign(reinterpret_cast<const char*>(p + at + 17), n);
      at += 17 + n;
    }
    if (!out.inRing.insert(number).second) ++out.dupes;
    out.records[number] = w;
  }
}

inline ParsedRun parseRun(const std::vector<uint8_t>& f) {
  ParsedRun out;
  size_t at = 0;
  while (at + 28 <= f.size()) {
    const uint8_t* c = f.data() + at;
    EXPECT_EQ(le32(c), safecracker::kChunkMagic) << "at " << at;
    const size_t len = c[6] | (c[7] << 8);
    if (at + 28 + len > f.size() ||
        le32(c + 24 + len) != safecracker::crc32(c + 4, 20 + len)) {
      ++out.badChunks;
      break;
    }
    const uint8_t* payload = c + 24;
    if ((c[4] == 3 || c[4] == 5) &&
        (out.rings == 0 || le32(c + 8) != out.ringId)) {
      out.ringId = le32(c + 8);
      ++out.rings;
      out.inRing.clear();
    }
    switch (c[4]) {
      case 1:
        out.formatSeen = true;
        break;
      case 2:
        out.info.append(reinterpret_cast<const char*>(payload), len);
        break;
      case 3:
        parseRecords(payload, len, out);
        break;
      case 4:
        ++out.gaps;
        break;
      case 5: {
        uint32_t first = 0;
        size_t count = 0;
        std::vector<safecracker::Sample> block(safecracker::kSampleBlockMax);
        static safecracker::SampleCodecWork codecWork;
        if (!safecracker::decodeSampleBlock(payload, len, first, block.data(),
                                            block.size(), count, codecWork)) {
          ++out.badChunks;
          break;
        }
        ++out.sampleChunks;
        for (size_t i = 0; i < count; ++i) {
          const uint32_t number = first + static_cast<uint32_t>(i);
          if (!out.inRing.insert(number).second) ++out.dupes;
          out.records[number] = Want{true, block[i].seq, ""};
          out.samples[number] = block[i];
        }
        break;
      }
      case 6: {
        uint32_t first = 0;
        size_t count = 0;
        std::vector<safecracker::Sample> block(safecracker::kSampleBlockMax);
        static safecracker::SampleCodecWork windowWork;
        if (!safecracker::decodeSampleBlock(payload, len, first, block.data(),
                                            block.size(), count, windowWork)) {
          ++out.badChunks;
          break;
        }
        ++out.windowChunks;
        for (size_t i = 0; i < count; ++i) {
          if (!out.window.emplace(block[i].seq, block[i]).second) ++out.dupes;
        }
        break;
      }
    }
    out.lastRecord = le32(c + 12);
    at += 28 + len;
  }
  return out;
}

}  // namespace test
