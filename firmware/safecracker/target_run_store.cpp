#include "target_run_store.h"

#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <stdio.h>
#include <string.h>

#include <new>

namespace target {

using safecracker::Status;

namespace {
// The label of the data partition in app3M_fat9M_fact512k_16MB.csv.
// LittleFS.begin() looks for "spiffs" unless given another label
// (firmware-architecture.md, "File system on the data partition").
constexpr const char* kPartition = "ffat";
constexpr const char* kBasePath = "/littlefs";
// LittleFSFS::begin() ignores its maxOpenFiles argument; 10 is its default.
constexpr uint8_t kMaxOpenFiles = 10;
// littlefs's block on this chip: one flash sector ("ESP32 can only operate
// at 4kb", esp_littlefs.c, CONFIG_LITTLEFS_BLOCK_SIZE).
constexpr size_t kBlockBytes = 4096;
constexpr size_t kMagicOffset = 8;
constexpr char kMagic[] = "littlefs";
constexpr size_t kMagicBytes = sizeof(kMagic) - 1;
}  // namespace

RunStorage* RunStorage::build(safecracker::FileSystem& fs,
                              safecracker::SampleLog& log,
                              safecracker::Lockable& flashMutex,
                              const safecracker::StepperDriver& stepper) {
  // One block: the objects, then the stage buffer.
  auto* block = static_cast<uint8_t*>(heap_caps_aligned_alloc(
      alignof(RunStorage), sizeof(RunStorage) + kStageBytes,
      MALLOC_CAP_SPIRAM));
  if (block == nullptr) {
    return nullptr;
  }
  return new (block) RunStorage(fs, log, flashMutex, stepper,
                                block + sizeof(RunStorage), kStageBytes);
}

Status LittleFsFileSystem::mount() {
  mounted_ = LittleFS.begin(false, kBasePath, kMaxOpenFiles, kPartition);
  return mounted_ ? Status::Ok : Status::NotReady;
}

LittleFsFileSystem::Found LittleFsFileSystem::probe() const {
  // The partition esp_littlefs mounts: found by type and label
  // (esp_littlefs.c, esp_littlefs_init).
  const esp_partition_t* part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartition);
  if (part == nullptr) {
    return Found::Unreadable;
  }
  for (size_t block = 0; block < 2; ++block) {
    char magic[kMagicBytes] = {};
    if (esp_partition_read(part, block * kBlockBytes + kMagicOffset, magic,
                           sizeof magic) != ESP_OK) {
      return Found::Unreadable;
    }
    if (memcmp(magic, kMagic, kMagicBytes) == 0) {
      return Found::FileSystem;
    }
  }
  return Found::Nothing;
}

// littlefs's own example formats whenever the mount fails: "reformat if we
// can't mount the filesystem / this should only happen on the first boot"
// (README). Zephyr, PX4 and ArduPilot do the same and say so in their log.
// NuttX formats only when littlefs reports no valid file system
// (LFS_ERR_CORRUPT), not when it reports one it cannot use (lfs_vfs.c,
// "autoformat"). The Arduino library reports only that the mount failed, so
// the magic string makes that distinction here, and makes it stricter: a
// partition is formatted without being asked only when no littlefs was
// ever written to it.
safecracker::FileSystemState LittleFsFileSystem::start() {
  if (mount() == Status::Ok) {
    return safecracker::FileSystemState::Ready;
  }
  switch (probe()) {
    case Found::FileSystem:
      return safecracker::FileSystemState::Damaged;
    case Found::Unreadable:
      return safecracker::FileSystemState::Failed;
    case Found::Nothing:
      break;
  }
  return format() == Status::Ok ? safecracker::FileSystemState::Formatted
                                : safecracker::FileSystemState::Failed;
}

Status LittleFsFileSystem::format() {
  if (file_) {
    file_.close();
  }
  LittleFS.end();
  mounted_ = false;
  if (!LittleFS.format()) {
    return Status::IoError;
  }
  return mount();
}

Status LittleFsFileSystem::open(const char* path, bool truncate) {
  if (!mounted_ || file_) {
    return Status::NotReady;
  }
  file_ = LittleFS.open(path, truncate ? FILE_WRITE : FILE_APPEND, true);
  return file_ ? Status::Ok : Status::IoError;
}

Status LittleFsFileSystem::append(const uint8_t* data, size_t len) {
  if (!file_) {
    return Status::Invalid;
  }
  return file_.write(data, len) == len ? Status::Ok : Status::IoError;
}

Status LittleFsFileSystem::sync() {
  if (!file_) {
    return Status::Invalid;
  }
  // The Arduino File API returns nothing from flush(). A write that the
  // fsync could not commit shows up as a short file at the next size().
  file_.flush();
  return Status::Ok;
}

Status LittleFsFileSystem::close() {
  if (!file_) {
    return Status::Invalid;
  }
  file_.close();  // fclose() commits the file as fsync() does
  return Status::Ok;
}

Status LittleFsFileSystem::size(const char* path, uint32_t& bytes) {
  if (!mounted_) {
    return Status::NotReady;
  }
  if (!LittleFS.exists(path)) {
    return Status::NotReady;
  }
  fs::File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    return Status::IoError;
  }
  bytes = static_cast<uint32_t>(f.size());
  f.close();
  return Status::Ok;
}

Status LittleFsFileSystem::read(const char* path, uint32_t offset, uint8_t* out,
                                size_t len, size_t& got) {
  got = 0;
  if (!mounted_) {
    return Status::NotReady;
  }
  if (!LittleFS.exists(path)) {
    return Status::NotReady;
  }
  fs::File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    return Status::IoError;
  }
  Status s = Status::Ok;
  if (offset > 0 && !f.seek(offset)) {
    s = Status::IoError;
  } else {
    got = f.read(out, len);
  }
  f.close();
  return s;
}

Status LittleFsFileSystem::remove(const char* path) {
  if (!mounted_) {
    return Status::NotReady;
  }
  return LittleFS.remove(path) ? Status::Ok : Status::IoError;
}

Status LittleFsFileSystem::rename(const char* from, const char* to) {
  if (!mounted_) {
    return Status::NotReady;
  }
  return LittleFS.rename(from, to) ? Status::Ok : Status::IoError;
}

Status LittleFsFileSystem::list(Entry* out, size_t max, size_t& count) {
  count = 0;
  if (!mounted_) {
    return Status::NotReady;
  }
  fs::File root = LittleFS.open("/");
  if (!root || !root.isDirectory()) {
    return Status::IoError;
  }
  Status s = Status::Ok;
  for (fs::File f = root.openNextFile(); f; f = root.openNextFile()) {
    if (f.isDirectory()) {
      continue;
    }
    if (count == max) {
      s = Status::Full;
      break;
    }
    (void)snprintf(out[count].name, sizeof out[count].name, "%s", f.name());
    out[count].bytes = static_cast<uint32_t>(f.size());
    ++count;
  }
  root.close();
  return s;
}

uint32_t LittleFsFileSystem::freeBytes() {
  if (!mounted_) {
    return 0;
  }
  const size_t total = LittleFS.totalBytes();
  const size_t used = LittleFS.usedBytes();
  return used >= total ? 0 : static_cast<uint32_t>(total - used);
}

}  // namespace target
