// Target layer of run storage: the run files and the checkpoint copies on
// LittleFS in the data partition labelled `ffat` (firmware-architecture.md,
// "Partition table"). The save sequence itself is plain C++ in the Core
// (safecracker/run_store.h). This has NOT run on a board yet; the checks to
// run on the first board are in docs/firmware/run-storage.md.
//
// Use, at initialization and before the tasks start:
//   target::LittleFsFileSystem flashFs;
//   if (flashFs.mount() != Ok) { ...report it; runs are not stored... }
//   safecracker::FileCheckpointStore ckStore(flashFs);
//   safecracker::Checkpoints checkpoints(ckStore, flashMutex, stepper);
//   safecracker::RunStore runs({flashFs, sampleLog, checkpoints, flashMutex,
//                               stepper}, stageBuffer, stageBytes);
// Every call below touches flash: call it only at standstill, under the
// flash mutex, with the Sampler's flash-busy flag set (design, "Flash
// rule"). RunStore takes the mutex itself.
#pragma once
#include <FS.h>
#include <SafecrackerCore.h>
#include <safecracker/run_store.h>

namespace target {

class LittleFsFileSystem : public safecracker::FileSystem {
 public:
  // Mounts LittleFS by the partition label `ffat` at /littlefs. It does not
  // format: a partition that fails to mount is reported, and formatting it
  // (which deletes every stored run) is the caller's decision.
  safecracker::Status mount();
  // Formats the data partition. Every run file and checkpoint is lost.
  safecracker::Status format();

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
  uint32_t freeBytes() override;

 private:
  fs::File file_;
  bool mounted_ = false;
};

}  // namespace target
