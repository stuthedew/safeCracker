// Target layer of run storage: the run files and the checkpoint copies on
// LittleFS in the data partition labelled `ffat` (firmware-architecture.md,
// "Partition table"). The save sequence itself is plain C++ in the Core
// (safecracker/run_store.h). This has NOT run on a board yet; the checks to
// run on the first board are in docs/firmware/run-storage.md.
//
// The sketch mounts it in setup(), before the tasks start, and hands it to
// the run store and to the Storage task's logic (safecracker/storage.h).
// Once the tasks run, only the Storage task calls it.
// Every call below touches flash: call it only at standstill, under the
// flash mutex, with the Sampler's flash-busy flag set (design, "Flash
// rule"). RunStore takes the mutex itself.
#pragma once
#include <FS.h>
#include <SafecrackerCore.h>
#include <safecracker/run_store.h>

namespace target {

// The run store's stage buffer, in PSRAM: as large as the 256 KB FRAM
// chip, more than the sample ring on it, so that stage() can copy ahead of
// a save for as long as the ring can hold unsaved records. The size is
// judgment. A smaller buffer loses nothing: a full one only leaves the rest of
// the copy to the save (run_store.h, stage()).
constexpr size_t kStageBytes = 256 * 1024;

// The run store and the checkpoint copies, about 28 KB together. build()
// makes them once, in setup(), in a block from PSRAM with the stage buffer
// behind it, because the memory for the firmware's fixed variables is
// nearly full (firmware-architecture.md, "Storage task as built"). Flash
// can be written from PSRAM: esp_flash_write() copies such data through
// internal memory first ("when the cache is disabled, only the DRAM can be
// read, check whether we need to copy the data first", esp_flash_api.c).
struct RunStorage {
  RunStorage(safecracker::FileSystem& fs, safecracker::SampleLog& log,
             safecracker::Lockable& flashMutex,
             const safecracker::StepperDriver& stepper, uint8_t* stage,
             size_t stageBytes)
      : checkpointStore(fs),
        checkpoints(checkpointStore, flashMutex, stepper),
        runs(safecracker::RunStore::Deps{fs, log, checkpoints, flashMutex,
                                         stepper},
             stage, stageBytes) {}
  // nullptr when no PSRAM block of the size was to be had. Run storage is
  // then off.
  static RunStorage* build(safecracker::FileSystem& fs,
                           safecracker::SampleLog& log,
                           safecracker::Lockable& flashMutex,
                           const safecracker::StepperDriver& stepper);

  safecracker::FileCheckpointStore checkpointStore;
  safecracker::Checkpoints checkpoints;
  safecracker::RunStore runs;
};

class LittleFsFileSystem : public safecracker::FileSystem {
 public:
  // Mounts LittleFS by the partition label `ffat` at /littlefs. It does not
  // format: start() decides that.
  safecracker::Status mount();
  // Mounts the file system when the robot starts, and formats the partition
  // first when it holds no littlefs at all, as on a new board. A littlefs
  // that is there and does not mount is left as it is and reported as
  // Damaged: formatting deletes every stored run, so only the host's
  // command does that (firmware-architecture.md, "Storage task as built").
  safecracker::FileSystemState start();
  // Whether one of the partition's first two blocks carries littlefs's
  // magic string: "the magic string "littlefs" will always reside at
  // offset=8 in a valid littlefs superblock", and the superblock is "rooted
  // on the blocks 0 and 1" (littlefs SPEC.md).
  enum class Found : uint8_t { Nothing, FileSystem, Unreadable };
  Found probe() const;
  // Formats the data partition and mounts it. Every run file and
  // checkpoint is lost.
  safecracker::Status format() override;

  safecracker::Status open(const char* path, bool truncate) override;
  safecracker::Status append(const uint8_t* data, size_t len) override;
  // fflush() and then fsync(): VFSFileImpl::flush() in the Arduino core.
  // littlefs commits the file's new bytes at the fsync (littlefs README).
  safecracker::Status sync() override;
  safecracker::Status close() override;
  safecracker::Status size(const char* path, uint32_t& bytes) override;
  safecracker::Status read(const char* path, uint32_t offset, uint8_t* out,
                           size_t len, size_t& got) override;
  safecracker::Status remove(const char* path) override;
  safecracker::Status rename(const char* from, const char* to) override;
  uint32_t freeBytes() override;
  // The root directory. File::name() gives the name without its path in
  // Arduino core 2 and later.
  safecracker::Status list(Entry* out, size_t max, size_t& count) override;

 private:
  fs::File file_;
  bool mounted_ = false;
};

}  // namespace target
