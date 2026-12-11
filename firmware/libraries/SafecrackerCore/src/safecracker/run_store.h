// Run storage: the run's file in flash and the save that copies the sample
// ring into it (design, "Data logging"; docs/firmware/run-storage.md).
//
// A save has four steps, in this order, the order of a write-ahead log:
//   1. append the ring's unsaved records to the run's file,
//   2. sync the file, which commits it,
//   3. save the checkpoint,
//   4. move the ring's saved mark.
// SQLite drops log frames only after its checkpoint has copied them into
// the database, in the same way ("Write-Ahead Logging",
// https://www.sqlite.org/wal.html). A power cut before step 4 leaves the
// records in the ring, and the next save copies them again; the file's own
// last record number keeps them from being stored twice.
//
// Reading the ring (stage()) may run while the motor turns, because the FRAM
// chip is not on the flash bus. Every flash access (commit(), openRun(),
// reopenRun()) happens at standstill under the flash mutex.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "safecracker/checkpoint.h"
#include "safecracker/hal.h"

namespace safecracker {

// The flash file system: LittleFS on the robot (target_run_store.h), memory
// in the host tests. One file is open at a time. littlefs commits a file's
// new bytes only at sync() or close(): "file updates are not actually
// committed to the filesystem until sync or close is called on the file"
// (littlefs README). A power cut loses what was appended since then.
class FileSystem {
 public:
  virtual ~FileSystem() = default;
  // Opens `path` for writing at its end, and creates it if it does not
  // exist. `truncate` empties it first.
  virtual Status open(const char* path, bool truncate) = 0;
  virtual Status append(const uint8_t* data, size_t len) = 0;
  virtual Status sync() = 0;
  virtual Status close() = 0;
  // Status::NotReady: no such file.
  virtual Status size(const char* path, uint32_t& bytes) = 0;
  virtual Status read(const char* path, uint32_t offset, uint8_t* out,
                      size_t len, size_t& got) = 0;
  virtual Status remove(const char* path) = 0;
  // Atomic: "All POSIX operations, such as remove and rename, are atomic,
  // even in event of power-loss" (littlefs README).
  virtual Status rename(const char* from, const char* to) = 0;
  virtual uint32_t freeBytes() = 0;
  // The files in the root directory: their names (without the leading /)
  // and sizes. At most `max`; Status::Full when there were more.
  struct Entry {
    char name[24];
    uint32_t bytes;
  };
  virtual Status list(Entry* out, size_t max, size_t& count) = 0;
  // Makes a new, empty file system on the partition: every file is lost.
  // Status::Ok: the new file system is mounted. No file may be open.
  virtual Status format() = 0;
};

// The two checkpoint copies as two files, written whole at each save.
class FileCheckpointStore : public CheckpointStore {
 public:
  explicit FileCheckpointStore(FileSystem& fs) : fs_(fs) {}
  Status read(uint8_t copy, uint8_t* out, size_t size, size_t& got) override;
  Status write(uint8_t copy, const uint8_t* data, size_t len) override;

 private:
  FileSystem& fs_;
};

// ---- The run file ----------------------------------------------------------
//
// A run file is a sequence of chunks. Every chunk has a 24-byte header and
// ends with a CRC-32 of everything after its magic. Layout: run-storage.md,
// "Run file".
constexpr uint32_t kChunkMagic = 0x4B484353u;  // "SCHK" in file order
constexpr uint16_t kRunFileVersion = 1;
constexpr size_t kChunkHeaderBytes = 24;
constexpr size_t kChunkPayloadMax = 2048;
constexpr size_t kChunkMax = kChunkHeaderBytes + kChunkPayloadMax + 4;

enum class ChunkType : uint8_t {
  Format = 1,   // text: what the file holds and how each record is laid out
  Info = 2,     // text: the run header (versions, settings, host clock)
  Records = 3,  // ring records: samples and protocol lines
  Gap = 4,      // ring records that could not be copied
  Samples = 5,  // consecutive samples, compressed (encodeSampleBlock)
  // Samples from the fault window (hal.h, FaultWindow), coded as a Samples
  // chunk with 0 as its first record number: they were never ring records.
  // Each carries flag 32 (kFlagNotStored), and their sequence numbers lie
  // between those of the ring records around them.
  Window = 6,
};

// Why records are missing, in a Gap chunk.
enum class GapWhy : uint8_t {
  Unreadable = 1,   // the ring could not read the record twice in a row
  Overwritten = 2,  // the ring no longer held them when the copy began
};

// ---- Compressed samples
// ------------------------------------------------------
//
// A Samples chunk holds up to kSampleBlockMax consecutive samples, one per
// ring record number, with each field coded as FLAC codes an audio channel
// (RFC 9639): a fixed predictor of order 0 to 4 (section 9.2.5), its
// warm-up values stored whole, and the residual as a partitioned Rice code
// with 5-bit parameters, one partition, and the escape for unencoded
// residuals (section 9.2.7). The encoder picks the order and parameter that
// give the fewest bits, field by field and block by block. Lossless: every
// field comes back exactly. Phase 1 (store everything): the design's
// estimate is 1.75 bytes a sample for time, angle and load (firmware
// architecture, "Storage phases"; CCSDS 121.0-B-3).
constexpr size_t kSampleBlockMax = 256;

// Working memory of the codec, 3 KB: kept by the caller so that it is not
// on the storage task's stack.
struct SampleCodecWork {
  int64_t x[kSampleBlockMax];
  int32_t res[kSampleBlockMax];
};

// Encodes samples[0..count) with record numbers first, first + 1, ... into
// out[0..cap). `angleCpr` is the encoder's counts per turn (0: unknown);
// with it the angle is coded in counts. Returns the bytes used, or 0 when
// they do not fit in `cap` or a field cannot be coded (the caller then
// stores them uncoded).
size_t encodeSampleBlock(uint32_t first, const Sample* samples, size_t count,
                         uint16_t angleCpr, SampleCodecWork& work, uint8_t* out,
                         size_t cap);
// Decodes a Samples chunk's payload. False when it is malformed. `count`
// is at most `max`.
bool decodeSampleBlock(const uint8_t* in, size_t len, uint32_t& first,
                       Sample* out, size_t max, size_t& count,
                       SampleCodecWork& work);

// "/run_0000002A.scr" for run 42, or "/run_0000002A.cpy" once the laptop
// has confirmed its copy.
constexpr size_t kRunPathBytes = 20;
void runPath(uint32_t runId, char* out, size_t size);
void copiedRunPath(uint32_t runId, char* out, size_t size);

// ---- Full flash
// ----------------------------------------------------------------
//
// Stuart, 28 Nov: "Delete copied runs". Only runs the laptop has copied
// are deleted, oldest first, until the room needed is free; with none left
// Start is refused, and a save during a run holds, both with kWhyFlashFull.
// "Copied" means the laptop has confirmed the whole file with a matching
// CRC-32 (markCopied).
inline constexpr char kWhyFlashFull[] = "flash_full";
// markCopied's refusal when the laptop's CRC or size differs from the file.
inline constexpr char kWhyCopyMismatch[] = "copy_mismatch";
// Free bytes kept beyond what a save writes, for the blocks littlefs takes
// itself during that save (run-storage.md, "Margin"): the copy of the
// file's incomplete last block (lfs_ctz_extend: "just copy out the last
// block if it is incomplete"), the checkpoint copy's block, and a new
// metadata pair (lfs_dir_alloc: "allocate pair of dir blocks") for each of
// the two commits. Six blocks of 4,096 bytes, the ESP32's only block size
// in esp_littlefs.
constexpr uint32_t kLfsBlockBytes = 4096;
constexpr uint32_t kFlashMarginBytes = 6 * kLfsBlockBytes;
// The most run files listed or considered at once.
constexpr size_t kMaxRuns = 128;
// The bytes of a run's file that one protocol line carries (`run_data`):
// the most that fits a line of kMaxLine characters as base 64, in whole
// groups of three. MAVLink's log download carries 90 bytes a message
// (common.xml, LOG_DATA, "uint8_t[90]").
constexpr size_t kRunDataBytes = 144;
// The bytes readRun() reads at once: 448 lines' worth, 64,512 bytes. In a
// run one part is read at each stop for a save, so a part must be larger
// than what a run adds to its file between two saves, or a copy that has
// fallen behind never catches up: 7.5 to 11.4 kB a position on the
// simulator (7 Dec). At the 75 kB/s that esp_littlefs reports for reading
// on an ESP32 ("Reading 5 88KB files", 5,874,931 us with the default
// cache) a part adds about 0.86 s to that stop (design, "Copying during a
// run as built"). In PSRAM on the robot, with the rest of the run store.
constexpr size_t kRunReadBytes = 448 * kRunDataBytes;

struct RunEntry {
  uint32_t runId;
  uint32_t bytes;
  bool copied;
};

class RunStore {
 public:
  struct Deps {
    FileSystem& fs;
    SampleLog& log;
    Checkpoints& checkpoints;
    Lockable& flashMutex;
    const StepperDriver& stepper;
  };
  // `stage` holds records between stage() and commit(): PSRAM on the
  // robot. At least kChunkMax bytes; allocated once (Power of Ten, rule 3).
  RunStore(const Deps& d, uint8_t* stage, size_t stageBytes);

  // In Starting, before the driver is enabled: creates the run's file with
  // its Format chunk and the run header `info` (key=value lines), and
  // starts copying at the ring's oldest unsaved record. Refused while the
  // motor turns.
  Status openRun(uint32_t runId, const char* info, size_t infoLen);
  // After a restart: opens the run's file again and finds the last record
  // it holds, so that no record is stored twice. Status::NotReady: the file
  // does not exist.
  Status reopenRun(uint32_t runId);
  // Copies unsaved ring records into the stage buffer. Allowed while the
  // motor turns. Status::Full: the buffer is full; commit() makes room.
  Status stage();
  // While the motor turns, for a move that lasts longer than the ring:
  // stage(), then the ring is told that the staged records are saved, so
  // that it takes new ones in their place. Until the next commit() those
  // records are in the stage buffer only, which a power cut empties: the
  // file then has a Gap chunk in their place. Status::Full: the stage
  // buffer is full, and the ring was released as far as the buffer holds.
  Status stageAhead();
  // At standstill: stage(), then the four steps of a save. Fills the
  // storage fields of `cp` (ring id, last record, last sample) before it
  // saves it. Status::Refused while the motor turns, with nothing written.
  Status commit(Checkpoint& cp);

  // After the run's last commit (Complete, or End run): the file is
  // finished, and the laptop may copy it and confirm the copy.
  void closeRun() { open_ = false; }

  // The run files in flash, in no order. Files of other names are left
  // out. Status::Full: more than `max`.
  Status listRuns(RunEntry* out, size_t max, size_t& count);
  // A run id no file in flash uses: one above the highest, and above
  // `atLeast` (the checkpoint's run). The robot has no clock, so runs are
  // numbered, as PX4 numbers its log sessions without one (sess001).
  uint32_t nextRunId(uint32_t atLeast);
  // A part of a run's file, for the laptop's copy: up to kRunReadBytes
  // from byte `at`, into readData(). `got` is 0 at or past the end of the
  // file, and `fileBytes` is the file's size. A copied run is read as an
  // uncopied one is, and the open run as far as its last save.
  // Status::Refused while the motor turns; Status::NotReady when flash
  // holds no file of that run.
  Status readRun(uint32_t runId, uint32_t at, size_t& got, uint32_t& fileBytes);
  const uint8_t* readData() const { return readBuf_; }
  // The size of the open run's file. Status::NotReady when no run is open.
  Status openFileBytes(uint32_t& bytes);
  // The size and CRC-32 of a run's file, read at standstill.
  Status fileCrc(uint32_t runId, uint32_t& bytes, uint32_t& crc);
  // The laptop has copied the run whole: renames the file to its copied
  // name when `bytes` and `crc` match the file. Status::Invalid on a
  // mismatch, Status::Refused for the open run or while the motor turns,
  // Status::NotReady when no such uncopied run exists.
  Status markCopied(uint32_t runId, uint32_t bytes, uint32_t crc);
  // Deletes copied runs, oldest first, never `keepRunId`, until
  // `needBytes` plus kFlashMarginBytes are free. Status::Full when no
  // copied run is left and the room is still short.
  Status makeRoom(uint32_t needBytes, uint32_t keepRunId, uint32_t& deleted);
  // The bytes of the runs makeRoom() may delete: every copied run but
  // `keepRunId`. Status::Full: flash holds more run files than kMaxRuns,
  // and the sum leaves the rest out.
  Status copiedBytes(uint32_t keepRunId, uint64_t& bytes);

  // The fault window. When it is frozen, the next commit() puts its
  // samples into the file and then releases it.
  void setFaultWindow(FaultWindow* window) { window_ = window; }

  // The encoder's counts per turn, which lets the angle be coded in counts
  // (encodeSampleBlock). 0, the default, codes it in 0.001 degrees.
  void setAngleCountsPerRev(uint16_t cpr) { angleCpr_ = cpr; }

  bool isOpen() const { return open_; }
  uint32_t runId() const { return runId_; }
  uint32_t ringId() const { return ringId_; }
  // Last ring record number the file holds, 0 = none.
  uint32_t fileLastRecord() const { return fileLast_; }
  // What reopenRun() found at the end of the file: the ring id and the last
  // record number of its newest whole chunk.
  uint32_t foundRingId() const { return foundRing_; }
  uint32_t foundLastRecord() const { return foundLast_; }
  size_t stagedBytes() const { return used_ + (chunkOpen_ ? chunkLen() : 0); }

 private:
  struct Mark {
    uint32_t lastRecord = 0;
    bool hasSample = false;
    uint32_t lastSeq = 0;
  };

  size_t chunkLen() const { return kChunkHeaderBytes + payload_ + 4; }
  bool room(size_t bytes) const;
  void startChunk(ChunkType t);
  void sealChunk();
  void put(const uint8_t* p, size_t n);
  bool stageRecord(const Record& r);
  bool stagePlain(const Record& r);
  bool flushBlock();
  bool stageGap(uint32_t from, uint32_t to, GapWhy why);
  Status stageOne();
  Status writeText(ChunkType t, const char* text, size_t len);
  Status findFileEnd(const char* path, uint32_t size);
  Status writeStaged();
  Status stageWindow();

  Deps d_;
  uint8_t* stage_;
  size_t stageBytes_;
  bool open_ = false;
  uint32_t runId_ = 0;
  uint32_t ringId_ = 0;  // the sample ring's id while the file is open
  char path_[kRunPathBytes] = {};
  uint32_t next_ = 1;      // next ring record to stage
  uint32_t fileLast_ = 0;  // last record committed to the file
  uint32_t foundRing_ = 0;
  uint32_t foundLast_ = 0;
  Mark file_;        // what the file holds
  Mark staged_;      // what the file will hold after commit()
  size_t used_ = 0;  // sealed chunk bytes in the stage buffer
  bool chunkOpen_ = false;
  size_t chunkAt_ = 0;  // offset of the open chunk
  size_t payload_ = 0;  // payload bytes of the open chunk
  Record rec_{};        // a record being staged
  // Samples read from the ring and not yet coded into a chunk.
  Sample block_[kSampleBlockMax] = {};
  uint32_t blockFirst_ = 0;
  size_t blockCount_ = 0;
  uint16_t angleCpr_ = 0;
  FaultWindow* window_ = nullptr;
  uint32_t windowNext_ = 0;    // next window sample to stage
  bool windowStaged_ = false;  // every window sample is staged
  uint8_t coded_[kChunkPayloadMax] = {};
  SampleCodecWork work_ = {};
  uint8_t scratch_[2 * kChunkMax] = {};  // text chunks, the file's tail
  // The directory listing, off the stack (5 KB).
  FileSystem::Entry entries_[kMaxRuns] = {};
  RunEntry runs_[kMaxRuns] = {};
  uint8_t readBuf_[kRunReadBytes] = {};  // readRun()
};

// ---- The save rule
// -----------------------------------------------------------
//
// "If unsaved samples pass 75% of the ring, the firmware holds at the end of
// the current reading, saves, and carries on" (design, "Data logging",
// item 5). The state machine asks saveDue() whenever the motor stands
// between two moves and, when it is true, saves before the next move
// (Machine::saveService). It stays in Execute for this: see the design,
// "Saving a run as built".
// The threshold works as a write-ahead log's size trigger: "SQLite does a
// checkpoint automatically when the WAL file reaches a threshold size"
// (https://www.sqlite.org/wal.html).
constexpr uint32_t kSaveDuePercent = 75;
// The reason a firmware update is not accepted while the ring holds records
// that are not in flash: a new firmware may read another ring layout and
// refuse the old records (sample-log.md, "another layout is refused").
inline constexpr char kUpdateWhyLogUnsaved[] = "log_unsaved";

// True when the ring's unsaved slots reach kSaveDuePercent of its slots.
bool saveDue(const SampleLog& log);
// True when every record the ring holds is saved: an update may go ahead.
inline bool logSaved(const SampleLog& log) { return log.unsavedCount() == 0; }

// ---- Resume ----------------------------------------------------------------
//
// After a restart, the checks before a run continues from its checkpoint
// (design, "Checkpoints and resume", U16). Each failure has a name, which
// goes to the host. The checks that change nothing come first; the run
// settings are restored last, so a refused resume leaves them unchanged.
enum class ResumeWhy : uint8_t {
  Ok,
  NoCheckpoint,       // no checkpoint copy is stored
  CheckpointDamaged,  // both copies fail their check
  CheckpointVersion,  // the newest copy is of another format version
  RunEnded,           // the newest checkpoint says the run ended
  ZeroLost,           // the checkpoint has no dial position, and none is set
                      // since the restart: a stall or hard stop cleared it
  SelfTest,           // the self-test failed
  EncoderChanged,     // counts per revolution differ from the checkpoint's
  DialMoved,          // the dial angle differs by more than resume_tol_mdeg
  MotorRunning,       // the motor turns, so flash may not be read
  RunFileMissing,     // the run's file does not exist
  RunFileDamaged,     // the run's file holds no whole chunk
  RunFileUnreadable,  // the file system reported an error
  RunFileShort,       // the file lacks records the checkpoint says it holds
  ProcedureRejected,  // the procedure cannot continue from its block
  SettingsInvalid,    // a stored run setting is unknown or out of range
};
const char* resumeWhyName(ResumeWhy w);

// The procedure's check of its own block (version, contents). It must not
// change anything; the state machine restores the procedure after Ok.
class ProcedureCheck {
 public:
  virtual ~ProcedureCheck() = default;
  virtual bool accepts(const ProcedureBlock& b) const = 0;
};

// The robot now, read in Resetting with the driver disabled.
struct ResumeNow {
  bool selfTestOk;
  int32_t angleMdeg;   // the Sampler's cumulative angle
  uint16_t encCounts;  // the encoder's own reading
  uint16_t encCpr;
  int32_t tolMdeg;  // resume_tol_mdeg
  // Set zero since the restart: the dial position you entered replaces the
  // checkpoint's, and the dial angle is not compared. Power-loss recovery
  // in the analogs homes again what it can before it resumes (Duet
  // resurrect-prologue.g; run-storage.md, "Resume").
  bool zeroSet;
  int32_t zeroMdeg;
};

struct ResumePlan {
  ResumeWhy why = ResumeWhy::NoCheckpoint;
  // The dial moved this far while the robot was off, within the tolerance.
  int32_t movedMdeg = 0;
  // The dial position offset in this start-up's angle frame: the
  // checkpoint's offset moved by the whole turns between the two frames.
  int32_t zeroMdeg = 0;
  // The ring was formatted since the save: records after the file's last
  // one are lost. The run resumes at the first unfinished position anyway.
  bool ringChanged = false;
  bool autoResume = false;  // the run's auto_resume setting, after restore
  bool rezeroed = false;    // the zero comes from Set zero after the restart
};

// Checks 1 to 3, which need only the checkpoint and whether Set zero was
// sent since the restart: a valid record of a run in progress, and a dial
// position, the checkpoint's or one set since (`zeroSetNow`). The state
// machine asks this before it accepts the `resume` command; planResume()
// asks it again.
ResumeWhy checkResumeRecord(const Checkpoint& cp,
                            const CheckpointReport& report, bool zeroSetNow);

// Runs the checks in order and stops at the first failure. On Ok the run's
// file is open again in `store` and the run settings are in `settings`.
ResumePlan planResume(const Checkpoint& cp, const CheckpointReport& report,
                      const ResumeNow& now, const ProcedureCheck& procedure,
                      RunStore& store, Settings& settings);

}  // namespace safecracker
