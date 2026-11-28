#include "safecracker/run_store.h"

#include <stdio.h>
#include <string.h>

#include "safecracker/assert.h"
#include "safecracker/crc32.h"

namespace safecracker {

namespace {

// Chunk header, little-endian: magic (4), type (1), flags (1), payload
// length (2), ring id (4), last ring record in the file (4), last sample's
// sequence number (4), file format version (2), zero (2). The CRC covers
// bytes 4 to the end of the payload.
constexpr size_t kTypeAt = 4;
constexpr size_t kFlagsAt = 5;
constexpr size_t kLenAt = 6;
constexpr size_t kRingAt = 8;
constexpr size_t kLastAt = 12;
constexpr size_t kSeqAt = 16;
constexpr size_t kVersionAt = 20;
constexpr uint8_t kFlagHasSample = 1;

// Record tags inside a Records chunk.
constexpr uint8_t kTagSample = 1;
constexpr uint8_t kTagLine = 2;
constexpr size_t kSampleBytes = 31;    // tag, number, seq, time, steps,
                                       // angle, load, flags
constexpr size_t kLineHeadBytes = 17;  // tag, number, slots, source, time,
                                       // length

// What the file holds, in its own words (PX4 ULog's "definitions section"
// does the same job: the file says how its records are laid out).
constexpr char kFormatText[] =
    "format=safecracker-run\n"
    "version=1\n"
    "chunk=uint32 magic;uint8 type;uint8 flags;uint16 len;uint32 ring_id;"
    "uint32 last_record;uint32 last_seq;uint16 version;uint16 zero;"
    "uint8[len] payload;uint32 crc32\n"
    "types=1 format,2 info,3 records,4 gap\n"
    "record.1=uint32 number;uint32 seq;int64 t_us;int32 steps;"
    "int32 angle_mdeg;int32 raw;uint16 flags\n"
    "record.2=uint32 number;uint8 slots;uint8 source;int64 t_us;uint16 len;"
    "char[len] text\n"
    "gap=uint32 from;uint32 to;uint8 why(1 unreadable,2 overwritten)\n"
    "byte_order=little\n";

void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
  put16(p, static_cast<uint16_t>(v));
  put16(p + 2, static_cast<uint16_t>(v >> 16));
}
void put64(uint8_t* p, uint64_t v) {
  put32(p, static_cast<uint32_t>(v));
  put32(p + 4, static_cast<uint32_t>(v >> 32));
}
uint16_t get16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(get16(p)) |
         (static_cast<uint32_t>(get16(p + 2)) << 16);
}

// Writes a chunk header and its CRC around `len` payload bytes that
// already sit at buf + kChunkHeaderBytes. Returns the chunk's size.
size_t sealAt(uint8_t* buf, ChunkType t, size_t len, uint32_t ringId,
              uint32_t last, bool hasSample, uint32_t lastSeq) {
  SAFECRACKER_ASSERT(len <= kChunkPayloadMax);
  put32(buf, kChunkMagic);
  buf[kTypeAt] = static_cast<uint8_t>(t);
  buf[kFlagsAt] = hasSample ? kFlagHasSample : 0;
  put16(buf + kLenAt, static_cast<uint16_t>(len));
  put32(buf + kRingAt, ringId);
  put32(buf + kLastAt, last);
  put32(buf + kSeqAt, lastSeq);
  put16(buf + kVersionAt, kRunFileVersion);
  put16(buf + kVersionAt + 2, 0);
  const size_t end = kChunkHeaderBytes + len;
  put32(buf + end, crc32(buf + 4, end - 4));
  return end + 4;
}

// A whole, valid chunk at `p`, with at most `avail` bytes after it.
bool validChunk(const uint8_t* p, size_t avail) {
  if (avail < kChunkHeaderBytes + 4 || get32(p) != kChunkMagic) {
    return false;
  }
  const size_t len = get16(p + kLenAt);
  const size_t end = kChunkHeaderBytes + len;
  return len <= kChunkPayloadMax && end + 4 <= avail &&
         get32(p + end) == crc32(p + 4, end - 4);
}

}  // namespace

void runPath(uint32_t runId, char* out, size_t size) {
  SAFECRACKER_ASSERT(size >= kRunPathBytes);
  (void)snprintf(out, size, "/run_%08lX.scr",
                 static_cast<unsigned long>(runId));
}

// ---- checkpoint copies as files ---------------------------------------------

namespace {
const char* copyPath(uint8_t copy) {
  return copy == 0 ? "/ckpt0.bin" : "/ckpt1.bin";
}
}  // namespace

Status FileCheckpointStore::read(uint8_t copy, uint8_t* out, size_t size,
                                 size_t& got) {
  SAFECRACKER_ASSERT(copy < 2);
  uint32_t bytes = 0;
  const Status s = fs_.size(copyPath(copy), bytes);
  if (s != Status::Ok) {
    return s;  // NotReady: no such copy
  }
  const size_t want = bytes < size ? bytes : size;
  return fs_.read(copyPath(copy), 0, out, want, got);
}

Status FileCheckpointStore::write(uint8_t copy, const uint8_t* data,
                                  size_t len) {
  SAFECRACKER_ASSERT(copy < 2);
  Status s = fs_.open(copyPath(copy), true);
  if (s != Status::Ok) {
    return s;
  }
  s = fs_.append(data, len);
  // Close commits the new copy as a whole (littlefs README); after a
  // failed append it ends the file without committing anything new.
  const Status c = fs_.close();
  return s != Status::Ok ? s : c;
}

// ---- RunStore -------------------------------------------------------------

RunStore::RunStore(const Deps& d, uint8_t* stage, size_t stageBytes)
    : d_(d), stage_(stage), stageBytes_(stageBytes) {
  SAFECRACKER_ASSERT(stage != nullptr && stageBytes >= kChunkMax);
}

// Room for a new chunk with `bytes` of payload. Called with no chunk open.
bool RunStore::room(size_t bytes) const {
  SAFECRACKER_ASSERT(!chunkOpen_);
  return used_ + kChunkHeaderBytes + bytes + 4 <= stageBytes_;
}

void RunStore::startChunk(ChunkType t) {
  SAFECRACKER_ASSERT(!chunkOpen_);
  chunkOpen_ = true;
  chunkAt_ = used_;
  payload_ = 0;
  stage_[chunkAt_ + kTypeAt] = static_cast<uint8_t>(t);
}

void RunStore::sealChunk() {
  if (!chunkOpen_) {
    return;
  }
  const ChunkType t = static_cast<ChunkType>(stage_[chunkAt_ + kTypeAt]);
  used_ += sealAt(stage_ + chunkAt_, t, payload_, ringId_, staged_.lastRecord,
                  staged_.hasSample, staged_.lastSeq);
  chunkOpen_ = false;
}

void RunStore::put(const uint8_t* p, size_t n) {
  SAFECRACKER_ASSERT(chunkOpen_ && payload_ + n <= kChunkPayloadMax);
  memcpy(stage_ + chunkAt_ + kChunkHeaderBytes + payload_, p, n);
  payload_ += n;
}

// Puts one record into the open Records chunk, or a new one. False when the
// stage buffer has no room.
bool RunStore::stageRecord(const Record& r) {
  uint8_t b[kLineHeadBytes + kMaxLineBytes];
  size_t n = 0;
  if (r.kind == RecordKind::Sample) {
    b[0] = kTagSample;
    put32(b + 1, r.number);
    put32(b + 5, r.sample.seq);
    put64(b + 9, static_cast<uint64_t>(r.sample.tUs));
    put32(b + 17, static_cast<uint32_t>(r.sample.steps));
    put32(b + 21, static_cast<uint32_t>(r.sample.angleMdeg));
    put32(b + 25, static_cast<uint32_t>(r.sample.raw));
    put16(b + 29, r.sample.flags);
    n = kSampleBytes;
  } else {
    SAFECRACKER_ASSERT(r.kind == RecordKind::LineStart &&
                       r.line.len <= kMaxLineBytes && r.slots <= 255);
    b[0] = kTagLine;
    put32(b + 1, r.number);
    b[5] = static_cast<uint8_t>(r.slots);
    b[6] = r.line.source;
    put64(b + 7, static_cast<uint64_t>(r.line.tUs));
    put16(b + 15, r.line.len);
    memcpy(b + kLineHeadBytes, r.line.text, r.line.len);
    n = kLineHeadBytes + r.line.len;
  }
  const bool sameChunk = chunkOpen_ &&
                         static_cast<ChunkType>(stage_[chunkAt_ + kTypeAt]) ==
                             ChunkType::Records &&
                         payload_ + n <= kChunkPayloadMax;
  if (!sameChunk) {
    sealChunk();
    if (!room(n)) {
      return false;
    }
    startChunk(ChunkType::Records);
  }
  put(b, n);
  staged_.lastRecord = r.number + r.slots - 1;
  if (r.kind == RecordKind::Sample) {
    staged_.hasSample = true;
    staged_.lastSeq = r.sample.seq;
  }
  return true;
}

bool RunStore::stageGap(uint32_t from, uint32_t to, GapWhy why) {
  sealChunk();
  if (!room(9)) {
    return false;
  }
  startChunk(ChunkType::Gap);
  uint8_t b[9];
  put32(b, from);
  put32(b + 4, to);
  b[8] = static_cast<uint8_t>(why);
  put(b, sizeof b);
  staged_.lastRecord = to;
  sealChunk();
  return true;
}

// Stages the record at next_. Status::Full leaves next_ where it was.
Status RunStore::stageOne() {
  const uint32_t oldest = d_.log.oldestNumber();
  if (next_ < oldest) {
    if (!stageGap(next_, oldest - 1, GapWhy::Overwritten)) {
      return Status::Full;
    }
    next_ = oldest;
    return Status::Ok;
  }
  Status s = d_.log.readRecord(next_, rec_);
  if (s == Status::IoError) {
    s = d_.log.readRecord(next_, rec_);  // once more (sample-log.md)
  }
  if (s == Status::IoError) {
    if (!stageGap(next_, next_, GapWhy::Unreadable)) {
      return Status::Full;
    }
    ++next_;
    return Status::Ok;
  }
  if (s == Status::Invalid) {
    // The middle of a line whose start was overwritten: only at the old end.
    next_ += rec_.slots > 0 ? rec_.slots : 1;
    return Status::Ok;
  }
  if (s != Status::Ok) {
    return s;
  }
  if (!stageRecord(rec_)) {
    return Status::Full;
  }
  next_ += rec_.slots;
  return Status::Ok;
}

Status RunStore::stage() {
  if (!open_) {
    return Status::NotReady;
  }
  // Each pass moves next_ on by at least one slot, so the ring's capacity
  // bounds the loop (Power of Ten, rule 2).
  const uint32_t limit = d_.log.capacity() + 1;
  for (uint32_t i = 0; i < limit && next_ < d_.log.headNumber(); ++i) {
    const Status s = stageOne();
    if (s != Status::Ok) {
      return s;
    }
  }
  return Status::Ok;
}

Status RunStore::writeStaged() {
  sealChunk();
  if (used_ == 0) {
    return Status::Ok;
  }
  d_.flashMutex.lock();
  Status s = d_.fs.open(path_, false);
  if (s == Status::Ok) {
    s = d_.fs.append(stage_, used_);
    const Status c = d_.fs.close();  // commits the appended chunks
    s = s != Status::Ok ? s : c;
  }
  d_.flashMutex.unlock();
  if (s == Status::Ok) {
    used_ = 0;
    file_ = staged_;
    fileLast_ = file_.lastRecord;
  }
  return s;
}

Status RunStore::commit(Checkpoint& cp) {
  if (!open_) {
    return Status::NotReady;
  }
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  // A full stage buffer is written and staged again; the ring's capacity
  // over one chunk bounds the passes.
  const uint32_t passes = d_.log.capacity() / 8 + 2;
  for (uint32_t i = 0; i < passes; ++i) {
    const Status st = stage();
    if (st != Status::Ok && st != Status::Full) {
      return st;
    }
    const Status w = writeStaged();
    if (w != Status::Ok) {
      return w;
    }
    if (st == Status::Ok) {
      break;
    }
  }
  cp.ringId = ringId_;
  cp.lastRecord = file_.lastRecord;
  cp.hasSample = file_.hasSample;
  cp.lastSeq = file_.lastSeq;
  const Status c = d_.checkpoints.save(cp);
  if (c != Status::Ok) {
    return c;  // the ring keeps its records until a checkpoint is saved
  }
  if (file_.lastRecord > d_.log.savedThrough()) {
    return d_.log.markSavedThrough(file_.lastRecord);
  }
  return Status::Ok;
}

Status RunStore::writeText(ChunkType t, const char* text, size_t len) {
  size_t at = 0;
  do {
    const size_t n = len - at < kChunkPayloadMax ? len - at : kChunkPayloadMax;
    memcpy(scratch_ + kChunkHeaderBytes, text + at, n);
    const size_t bytes = sealAt(scratch_, t, n, ringId_, file_.lastRecord,
                                file_.hasSample, file_.lastSeq);
    const Status s = d_.fs.append(scratch_, bytes);
    if (s != Status::Ok) {
      return s;
    }
    at += n;
  } while (at < len);
  return Status::Ok;
}

Status RunStore::openRun(uint32_t runId, const char* info, size_t infoLen) {
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  open_ = false;
  runId_ = runId;
  ringId_ = d_.log.ringId();
  runPath(runId, path_, sizeof path_);
  const uint32_t saved = d_.log.savedThrough() + 1;
  next_ = saved > d_.log.oldestNumber() ? saved : d_.log.oldestNumber();
  file_ = Mark{next_ - 1, false, 0};
  staged_ = file_;
  fileLast_ = 0;
  used_ = 0;
  chunkOpen_ = false;
  d_.flashMutex.lock();
  Status s = d_.fs.open(path_, true);
  if (s == Status::Ok) {
    s = writeText(ChunkType::Format, kFormatText, sizeof kFormatText - 1);
    if (s == Status::Ok && infoLen > 0) {
      s = writeText(ChunkType::Info, info, infoLen);
    }
    const Status c = d_.fs.close();
    s = s != Status::Ok ? s : c;
  }
  d_.flashMutex.unlock();
  open_ = s == Status::Ok;
  return s;
}

// Finds the newest whole chunk in the file's tail. A chunk is at most
// kChunkMax bytes, so the last two chunk lengths hold the newest whole one
// even when the very end is torn.
Status RunStore::findFileEnd(const char* path, uint32_t size) {
  const uint32_t want = sizeof scratch_;
  const uint32_t from = size > want ? size - want : 0;
  size_t got = 0;
  d_.flashMutex.lock();
  const Status s = d_.fs.read(path, from, scratch_, size - from, got);
  d_.flashMutex.unlock();
  if (s != Status::Ok) {
    return s;
  }
  // From the end backwards: the first whole chunk found is the newest.
  for (size_t k = 0; k + kChunkHeaderBytes + 4 <= got; ++k) {
    const uint8_t* p = scratch_ + (got - kChunkHeaderBytes - 4 - k);
    if (validChunk(p, kChunkHeaderBytes + 4 + k)) {
      file_ = Mark{get32(p + kLastAt), (p[kFlagsAt] & kFlagHasSample) != 0,
                   get32(p + kSeqAt)};
      ringId_ = get32(p + kRingAt);
      return Status::Ok;
    }
  }
  return Status::Invalid;  // no whole chunk: the file is damaged
}

Status RunStore::reopenRun(uint32_t runId) {
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  open_ = false;
  runId_ = runId;
  runPath(runId, path_, sizeof path_);
  uint32_t size = 0;
  d_.flashMutex.lock();
  Status s = d_.fs.size(path_, size);
  d_.flashMutex.unlock();
  if (s != Status::Ok) {
    return s;
  }
  s = findFileEnd(path_, size);
  if (s != Status::Ok) {
    return s;
  }
  const uint32_t fileRing = ringId_;
  foundRing_ = fileRing;
  foundLast_ = file_.lastRecord;
  ringId_ = d_.log.ringId();
  if (fileRing == ringId_ && file_.lastRecord < d_.log.headNumber()) {
    next_ = file_.lastRecord + 1;
  } else {
    // The ring was formatted since (a new numbering), or holds less than
    // the file: copying starts at its oldest unsaved record.
    const uint32_t saved = d_.log.savedThrough() + 1;
    next_ = saved > d_.log.oldestNumber() ? saved : d_.log.oldestNumber();
    file_.lastRecord = next_ - 1;
  }
  fileLast_ = file_.lastRecord;
  staged_ = file_;
  used_ = 0;
  chunkOpen_ = false;
  open_ = true;
  return Status::Ok;
}

// ---- The save rule
// -----------------------------------------------------------

bool saveDue(const SampleLog& log) {
  const uint64_t cap = log.capacity();
  const uint64_t unsaved = log.unsavedCount();
  SAFECRACKER_ASSERT(unsaved <= cap);  // the ring's own invariant
  return cap > 0 && unsaved * 100 >= cap * kSaveDuePercent;
}

// ---- Resume ----------------------------------------------------------------

const char* resumeWhyName(ResumeWhy w) {
  SAFECRACKER_ASSERT(w <= ResumeWhy::SettingsInvalid);
  switch (w) {
    case ResumeWhy::Ok:
      return "ok";
    case ResumeWhy::NoCheckpoint:
      return "no_checkpoint";
    case ResumeWhy::CheckpointDamaged:
      return "checkpoint_damaged";
    case ResumeWhy::CheckpointVersion:
      return "checkpoint_version";
    case ResumeWhy::RunEnded:
      return "run_ended";
    case ResumeWhy::ZeroNotSet:
      return "zero_not_set";
    case ResumeWhy::SelfTest:
      return "self_test";
    case ResumeWhy::EncoderChanged:
      return "encoder_changed";
    case ResumeWhy::DialMoved:
      return "dial_moved";
    case ResumeWhy::MotorRunning:
      return "motor_running";
    case ResumeWhy::RunFileMissing:
      return "run_file_missing";
    case ResumeWhy::RunFileDamaged:
      return "run_file_damaged";
    case ResumeWhy::RunFileUnreadable:
      return "run_file_unreadable";
    case ResumeWhy::RunFileShort:
      return "run_file_short";
    case ResumeWhy::ProcedureRejected:
      return "procedure_rejected";
    case ResumeWhy::SettingsInvalid:
      return "settings_invalid";
  }
  return "no_checkpoint";
}

namespace {

ResumeWhy fromFound(CheckpointFound f) {
  switch (f) {
    case CheckpointFound::Valid:
      return ResumeWhy::Ok;
    case CheckpointFound::None:
      return ResumeWhy::NoCheckpoint;
    case CheckpointFound::Damaged:
      return ResumeWhy::CheckpointDamaged;
    case CheckpointFound::OtherVersion:
      return ResumeWhy::CheckpointVersion;
  }
  return ResumeWhy::CheckpointDamaged;
}

// The shortest way round from one encoder reading to another, in 0.001
// degrees: -180000 to 179999.
int32_t shortestMdeg(uint16_t from, uint16_t to, uint16_t cpr) {
  SAFECRACKER_ASSERT(cpr > 0);
  SAFECRACKER_ASSERT(from < cpr && to < cpr);
  int32_t d = static_cast<int32_t>(to) - static_cast<int32_t>(from);
  if (d >= cpr / 2) {
    d -= cpr;
  } else if (d < -(cpr / 2)) {
    d += cpr;
  }
  return static_cast<int32_t>(static_cast<int64_t>(d) * 360000 / cpr);
}

ResumeWhy fromReopen(Status s) {
  switch (s) {
    case Status::Ok:
      return ResumeWhy::Ok;
    case Status::Refused:
      return ResumeWhy::MotorRunning;
    case Status::NotReady:
      return ResumeWhy::RunFileMissing;
    case Status::Invalid:
      return ResumeWhy::RunFileDamaged;
    default:
      return ResumeWhy::RunFileUnreadable;
  }
}

}  // namespace

namespace {

// The checks of the record itself.
ResumeWhy checkRecord(const Checkpoint& cp, const CheckpointReport& report) {
  const ResumeWhy why = fromFound(report.found);
  if (why != ResumeWhy::Ok) {
    return why;
  }
  if (cp.status != RunStatus::InProgress) {
    return ResumeWhy::RunEnded;
  }
  if (!cp.zeroSet) {
    return ResumeWhy::ZeroNotSet;  // Start needs it, so a run has it
  }
  return ResumeWhy::Ok;
}

// The checkpoint's dial position holds only if the dial stood still while
// the robot was off. Fills plan.movedMdeg.
ResumeWhy checkDial(const Checkpoint& cp, const ResumeNow& now,
                    ResumePlan& plan) {
  if (now.encCpr == 0 || cp.encCpr != now.encCpr ||
      now.encCounts >= now.encCpr) {
    return ResumeWhy::EncoderChanged;
  }
  plan.movedMdeg = shortestMdeg(cp.encCounts, now.encCounts, now.encCpr);
  const int32_t moved = plan.movedMdeg < 0 ? -plan.movedMdeg : plan.movedMdeg;
  return moved > now.tolMdeg ? ResumeWhy::DialMoved : ResumeWhy::Ok;
}

// Opens the run's file again and checks that it holds what the checkpoint
// says it does. Fills plan.ringChanged.
ResumeWhy checkFile(const Checkpoint& cp, RunStore& store, ResumePlan& plan) {
  const ResumeWhy why = fromReopen(store.reopenRun(cp.runId));
  if (why != ResumeWhy::Ok) {
    return why;
  }
  plan.ringChanged = cp.ringId != store.ringId();
  if (store.foundRingId() == cp.ringId &&
      store.foundLastRecord() < cp.lastRecord) {
    return ResumeWhy::RunFileShort;
  }
  return ResumeWhy::Ok;
}

}  // namespace

ResumePlan planResume(const Checkpoint& cp, const CheckpointReport& report,
                      const ResumeNow& now, const ProcedureCheck& procedure,
                      RunStore& store, Settings& settings) {
  ResumePlan plan;
  plan.rezeroed = now.zeroSet;
  plan.why = checkRecord(cp, report);
  if (plan.why == ResumeWhy::Ok && !now.selfTestOk) {
    plan.why = ResumeWhy::SelfTest;
  }
  if (plan.why == ResumeWhy::Ok && !plan.rezeroed) {
    plan.why = checkDial(cp, now, plan);
  }
  if (plan.why == ResumeWhy::Ok) {
    plan.why = checkFile(cp, store, plan);
  }
  if (plan.why == ResumeWhy::Ok && !procedure.accepts(cp.procedure)) {
    plan.why = ResumeWhy::ProcedureRejected;
  }
  size_t bad = 0;
  if (plan.why == ResumeWhy::Ok &&
      restoreRunSettings(cp, settings, bad) != Status::Ok) {
    plan.why = ResumeWhy::SettingsInvalid;
  }
  if (plan.why != ResumeWhy::Ok) {
    return plan;
  }
  if (plan.rezeroed) {
    plan.zeroMdeg = now.zeroMdeg;
  } else {
    // The dial stood at cp.angleMdeg + movedMdeg in the old frame and stands
    // at now.angleMdeg in this one; the offset moves by the difference.
    const int64_t shift = static_cast<int64_t>(now.angleMdeg) -
                          (static_cast<int64_t>(cp.angleMdeg) + plan.movedMdeg);
    plan.zeroMdeg = static_cast<int32_t>(cp.zeroMdeg + shift);
  }
  plan.autoResume = settings.get(Key::AutoResume) == 1;
  return plan;
}

}  // namespace safecracker
