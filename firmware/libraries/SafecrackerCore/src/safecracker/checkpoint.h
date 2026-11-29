// Checkpoints: the robot's record of how far a run has got, saved to flash
// after each position so that a run survives a power cut (design,
// "Checkpoints and resume"). The record and the reasons for its layout are
// in docs/firmware/run-storage.md.
//
// Two copies are kept and written in turn, each with a generation count and
// a CRC-32. A power cut during a save can damage only the copy being
// written, so the other copy, the previous checkpoint, is still there. This
// is how the ESP32's own boot record of the running image is kept: "The OTA
// data partition is two flash sectors ... to prevent problems if there is a
// power failure while it is being written. Sectors are independently erased
// and written with matching data, and if they disagree a counter field is
// used to determine which sector was written more recently" (ESP-IDF, Over
// The Air Updates).
//
// Flash rule (design, "No flash access while the motor turns"): save()
// refuses while the motor turns, and takes the flash mutex for the write.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/hal.h"
#include "safecracker/settings.h"

namespace safecracker {

// The record's first four bytes, "SCCP" in file order, and its format
// version. A record of another version is reported, never read as this one.
constexpr uint32_t kCheckpointMagic = 0x50434353u;
constexpr uint16_t kCheckpointVersion = 1;

// The procedure's own part of the record. The thread that writes the
// dialing phases defines its layout and version; storage keeps it unchanged.
// 1,536 bytes holds that thread's list of about 1,040 bytes: phase state,
// wheel count, found numbers, the trial list (about 273) and the widths of
// the positions already read (204), so a resume carries on from the next
// position (docs/firmware/run-storage.md, "Procedure block"). A copy stays
// inside one 4 KB flash block, as the flash margin assumes.
constexpr size_t kProcedureBlockMax = 1536;

struct ProcedureBlock {
  uint16_t version;  // the procedure's layout version; 0 = empty block
  uint16_t len;      // bytes used, at most kProcedureBlockMax
  uint8_t bytes[kProcedureBlockMax];
};

// Run settings are kept by name, so that a firmware that adds or reorders
// settings still reads them. Names have at most 15 characters (NVS key
// limit, settings.h).
constexpr size_t kSavedSettingsMax = 32;
constexpr size_t kSettingNameBytes = 16;

struct SavedSetting {
  char name[kSettingNameBytes];  // ends with a zero byte
  int32_t value;
  bool set;
};

enum class RunStatus : uint8_t {
  InProgress = 1,  // a run is under way: resume is offered after a restart
  Ended = 2,       // the run ended (Complete, or End run): nothing to resume
};

struct Checkpoint {
  RunStatus status;
  uint32_t runId;
  // Counts every save of the record. save() sets it.
  uint32_t generation;

  // Where the copy from the sample ring to flash has got. The ring's record
  // numbers start again at 1 when it is formatted, so the ring's identity
  // goes with them.
  uint32_t ringId;
  uint32_t lastRecord;  // last ring record saved to flash, 0 = none
  bool hasSample;       // false until the first sample is saved
  uint32_t lastSeq;     // sequence number of the last sample saved
  // The ring was formatted since a save of this run, and no resume has
  // reported it yet. Storage sets it (Storage::saveDraft).
  bool ringLost;

  // Dial position (Set zero) and the dial angle at the save, which resume
  // compares with the angle after a restart (U16).
  bool zeroSet;
  int32_t zeroMdeg;
  int32_t angleMdeg;  // cumulative encoder angle, 0.001 degree
  // The encoder's own reading at the save, 0 to encCpr - 1. The cumulative
  // angle starts at 0 at each start-up (Sampler::unwrap), so only this
  // reading says where the dial stood across a restart.
  uint16_t encCounts;
  uint16_t encCpr;  // the encoder's counts per revolution
  int64_t savedUs;  // robot time at the save, µs since start-up

  uint16_t settingCount;
  SavedSetting settings[kSavedSettingsMax];

  ProcedureBlock procedure;
};

// Size of one stored copy, in bytes: a 16-byte header, the fields, and a
// CRC-32 at the end.
constexpr size_t kCheckpointBytes =
    16 + 42 + kSavedSettingsMax * 21 + 4 + kProcedureBlockMax + 4;

// Copies every setting of the run layer (Settings::def(k).layer) into the
// record, by name.
void captureRunSettings(const Settings& from, Checkpoint& cp);
// Puts the record's settings back. Status::Invalid, with `bad` the index of
// the entry, when a name is not a run setting of this firmware or a value is
// outside its range; the settings are then left as they were.
Status restoreRunSettings(const Checkpoint& cp, Settings& to, size_t& bad);

// Where the two copies live. On the robot: two files in the flash file
// system (target_run_store.h). In the host tests: memory that can lose
// power after any byte.
class CheckpointStore {
 public:
  virtual ~CheckpointStore() = default;
  // Reads copy 0 or 1, at most `size` bytes. `got` is the number read.
  // Status::NotReady: the copy does not exist.
  virtual Status read(uint8_t copy, uint8_t* out, size_t size, size_t& got) = 0;
  // Replaces copy 0 or 1 with `len` bytes.
  virtual Status write(uint8_t copy, const uint8_t* data, size_t len) = 0;
};

// What load() found.
enum class CheckpointFound : uint8_t {
  Valid,         // a valid copy of this version: `out` holds the newest
  None,          // neither copy exists: no run was ever saved
  Damaged,       // a copy exists, but no copy passes its check
  OtherVersion,  // a valid copy of another format version, none of this one
};
const char* checkpointFoundName(CheckpointFound f);

struct CheckpointReport {
  CheckpointFound found;
  uint8_t copy;           // the copy loaded, when found is Valid
  bool otherDamaged;      // the other copy exists and fails its check
  uint16_t otherVersion;  // the version seen, when found is OtherVersion
};

// Encodes `cp` into `out`, which holds kCheckpointBytes. Exposed for the
// tests.
void encodeCheckpoint(const Checkpoint& cp, uint8_t* out);
// Decodes a stored copy. CheckpointFound::Valid, Damaged or OtherVersion
// (with `version` set).
CheckpointFound decodeCheckpoint(const uint8_t* in, size_t len, Checkpoint& out,
                                 uint16_t& version);

class Checkpoints {
 public:
  Checkpoints(CheckpointStore& store, Lockable& flashMutex,
              const StepperDriver& stepper);

  // At start-up, before the first save: reads both copies and gives the
  // newest valid one in `out`. `report` says what was found. A copy that
  // cannot be read counts as damaged.
  void load(Checkpoint& out, CheckpointReport& report);
  // Writes `cp` over the older copy, with the next generation count, which
  // it also sets in `cp`. Status::Refused while the motor turns, with
  // nothing written. Another status is the store's, and the copy that was
  // the newest stays the newest.
  Status save(Checkpoint& cp);

 private:
  CheckpointStore& store_;
  Lockable& flash_;
  const StepperDriver& stepper_;
  bool loaded_ = false;
  uint32_t generation_ = 0;  // of the newest valid copy
  uint8_t newest_ = 1;       // copy holding it; the first save goes to 0
  uint8_t buf_[kCheckpointBytes] = {};
  Checkpoint scratch_{};  // a copy being decoded
};

}  // namespace safecracker
