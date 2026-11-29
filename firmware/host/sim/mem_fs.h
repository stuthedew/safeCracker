// The flash file system in memory, for the host tests and the simulator
// (safecracker::FileSystem, run_store.h). It keeps littlefs's commit rule,
// and a test can cut the power before any write.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "safecracker/run_store.h"

namespace sim {

using safecracker::Status;

// Counts every write that reaches flash or the FRAM chip. A power cut falls
// before operation number `budget`: that operation and every later one fail
// with nothing changed, until restart().
struct Power {
  size_t budget = SIZE_MAX;
  size_t ops = 0;
  bool dead = false;
  bool spend() {
    if (dead) return false;
    if (budget == 0) {
      dead = true;
      return false;
    }
    if (budget != SIZE_MAX) --budget;
    ++ops;
    return true;
  }
  void restart() {
    dead = false;
    budget = SIZE_MAX;
  }
};

// A file system with littlefs's commit rule: what is appended reaches the
// file only at sync() or close(); a cut loses it. Opening with `truncate`
// empties the file at the same moment.
class MemFs : public safecracker::FileSystem {
 public:
  explicit MemFs(Power& p) : power(p) {}
  Status open(const char* path, bool truncate) override {
    if (failOpens > 0) {
      --failOpens;
      return Status::IoError;
    }
    if (!power.spend()) return Status::IoError;
    if (!openPath.empty()) return Status::Invalid;  // one file at a time
    openPath = path;
    working = truncate ? std::vector<uint8_t>() : files[path];
    return Status::Ok;
  }
  Status append(const uint8_t* d, size_t n) override {
    if (openPath.empty()) return Status::Invalid;
    if (!power.spend()) return Status::IoError;
    working.insert(working.end(), d, d + n);
    return Status::Ok;
  }
  Status sync() override {
    if (openPath.empty()) return Status::Invalid;
    if (!power.spend()) return Status::IoError;
    files[openPath] = working;
    return Status::Ok;
  }
  Status close() override {
    if (openPath.empty()) return Status::Invalid;
    const Status s = sync();
    openPath.clear();
    return s;
  }
  Status size(const char* path, uint32_t& bytes) override {
    auto it = files.find(path);
    if (it == files.end()) return Status::NotReady;
    bytes = static_cast<uint32_t>(it->second.size());
    return Status::Ok;
  }
  Status read(const char* path, uint32_t off, uint8_t* out, size_t len,
              size_t& got) override {
    auto it = files.find(path);
    if (it == files.end()) return Status::NotReady;
    const std::vector<uint8_t>& f = it->second;
    got = off >= f.size() ? 0 : std::min(len, f.size() - off);
    if (got > 0) memcpy(out, f.data() + off, got);
    return Status::Ok;
  }
  Status remove(const char* path) override {
    if (!power.spend()) return Status::IoError;
    files.erase(path);
    return Status::Ok;
  }
  Status rename(const char* from, const char* to) override {
    if (!power.spend()) return Status::IoError;
    auto it = files.find(from);
    if (it == files.end()) return Status::NotReady;
    files[to] = it->second;  // one step, as littlefs's atomic rename
    files.erase(from);
    return Status::Ok;
  }
  size_t usedBytes() const {
    size_t used = working.size();
    for (const auto& [name, f] : files) used += f.size();
    return used;
  }
  uint32_t freeBytes() override {
    const size_t used = usedBytes();
    return used >= capacity ? 0 : static_cast<uint32_t>(capacity - used);
  }
  // Makes the flash as large as what it holds now plus `bytes`: 0 is a
  // flash that is full from here on.
  void setFreeBytes(size_t bytes) { capacity = usedBytes() + bytes; }
  Status list(Entry* out, size_t max, size_t& count) override {
    count = 0;
    if (failLists > 0) {
      --failLists;
      return Status::IoError;
    }
    for (const auto& [name, f] : files) {
      if (count == max) return Status::Full;
      const char* n = name.c_str() + (name[0] == '/' ? 1 : 0);
      const int len =
          snprintf(out[count].name, sizeof out[count].name, "%s", n);
      if (len < 0 || static_cast<size_t>(len) >= sizeof out[count].name) {
        return Status::Invalid;  // a name the entry cannot hold
      }
      out[count].bytes = static_cast<uint32_t>(f.size());
      ++count;
    }
    return Status::Ok;
  }
  Status format() override {
    if (failFormats > 0) {
      --failFormats;
      return Status::IoError;
    }
    files.clear();
    openPath.clear();
    working.clear();
    return Status::Ok;
  }
  void restart() {
    openPath.clear();
    working.clear();
  }

  Power& power;
  std::map<std::string, std::vector<uint8_t>> files;
  std::string openPath;
  std::vector<uint8_t> working;
  int failOpens = 0;    // the next opens fail, as a flash error would
  int failLists = 0;    // the next directory listings fail
  int failFormats = 0;  // the next formats fail
  // The size of the robot's partition for runs: 0x960000 bytes, 9.8 MB
  // (the Nano ESP32's partition table, row "ffat").
  size_t capacity = 0x960000;
};

}  // namespace sim
