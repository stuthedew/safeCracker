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
    "types=1 format,2 info,3 records,4 gap,5 samples,6 window\n"
    "record.1=uint32 number;uint32 seq;int64 t_us;int32 steps;"
    "int32 angle_mdeg;int32 raw;uint16 flags\n"
    "record.2=uint32 number;uint8 slots;uint8 source;int64 t_us;uint16 len;"
    "char[len] text\n"
    "gap=uint32 from;uint32 to;uint8 why(1 unreadable,2 overwritten)\n"
    "samples=uint32 first_record;uint16 count;uint16 angle_cpr;bits: for "
    "each field of "
    "record.1 after number, in order (t_us 64,seq 32,steps 32,angle_mdeg 32,"
    "raw 32,flags 16): uint3 order;order warm-up values at the field's "
    "width;FLAC coded residual (RFC 9639 9.2.7) with method 0b01, partition "
    "order 0;fixed predictors of RFC 9639 table 20;msb first;"
    "record numbers first_record+i;angle_cpr>0: the angle field is coded "
    "in encoder counts c and angle_mdeg=trunc(c*360000/angle_cpr)\n"
    "window=as samples, with first_record 0: samples not stored (flag 32) "
    "from before a fault or a restart; keep one sample per seq\n"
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

void copiedRunPath(uint32_t runId, char* out, size_t size) {
  SAFECRACKER_ASSERT(size >= kRunPathBytes);
  (void)snprintf(out, size, "/run_%08lX.cpy",
                 static_cast<unsigned long>(runId));
}

namespace {

// "run_0000002A.scr" or "run_0000002A.cpy", with or without the leading /.
bool parseRunName(const char* name, uint32_t& runId, bool& copied) {
  if (name[0] == '/') {
    ++name;
  }
  if (strlen(name) != 16 || strncmp(name, "run_", 4) != 0 || name[12] != '.') {
    return false;
  }
  uint32_t id = 0;
  for (size_t i = 4; i < 12; ++i) {
    const char c = name[i];
    uint32_t d = 0;
    if (c >= '0' && c <= '9') {
      d = static_cast<uint32_t>(c - '0');
    } else if (c >= 'A' && c <= 'F') {
      d = static_cast<uint32_t>(c - 'A' + 10);
    } else {
      return false;
    }
    id = (id << 4) | d;
  }
  if (strcmp(name + 12, ".scr") == 0) {
    copied = false;
  } else if (strcmp(name + 12, ".cpy") == 0) {
    copied = true;
  } else {
    return false;
  }
  runId = id;
  return true;
}

}  // namespace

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

// ---- Compressed samples
// ------------------------------------------------------

namespace {

// Bits are written most significant first, as in a FLAC bitstream
// (RFC 9639, section 5).
class BitWriter {
 public:
  BitWriter(uint8_t* out, size_t cap) : out_(out), cap_(cap) {
    memset(out_, 0, cap_);
  }
  void bits(uint64_t v, unsigned n) {
    SAFECRACKER_ASSERT(n <= 64);
    for (unsigned i = n; i > 0 && ok_; --i) {
      bit(((v >> (i - 1)) & 1u) != 0);
    }
  }
  // "zero bits terminated with a one bit" (RFC 9639, section 5).
  void unary(uint64_t q) {
    for (uint64_t i = 0; i < q && ok_; ++i) {
      bit(false);
    }
    bit(true);
  }
  bool ok() const { return ok_; }
  size_t bytes() const { return (pos_ + 7) / 8; }

 private:
  void bit(bool one) {
    if (pos_ >= cap_ * 8) {
      ok_ = false;
      return;
    }
    if (one) {
      out_[pos_ / 8] |= static_cast<uint8_t>(0x80u >> (pos_ % 8));
    }
    ++pos_;
  }
  uint8_t* out_;
  size_t cap_;
  size_t pos_ = 0;
  bool ok_ = true;
};

class BitReader {
 public:
  BitReader(const uint8_t* in, size_t len) : in_(in), len_(len) {}
  uint64_t bits(unsigned n) {
    SAFECRACKER_ASSERT(n <= 64);
    uint64_t v = 0;
    for (unsigned i = 0; i < n; ++i) {
      v = (v << 1) | (bit() ? 1u : 0u);
    }
    return v;
  }
  // Zero bits up to the terminating one, at most `limit`.
  uint64_t unary(uint64_t limit) {
    uint64_t q = 0;
    while (ok_ && !bit()) {
      if (++q > limit) {
        ok_ = false;
      }
    }
    return q;
  }
  bool ok() const { return ok_; }

 private:
  bool bit() {
    if (pos_ >= len_ * 8) {
      ok_ = false;
      return false;
    }
    const bool one = (in_[pos_ / 8] & (0x80u >> (pos_ % 8))) != 0;
    ++pos_;
    return one;
  }
  const uint8_t* in_;
  size_t len_;
  size_t pos_ = 0;
  bool ok_ = true;
};

// The fields of a sample, coded one after another, with the width of a
// warm-up value.
constexpr size_t kFields = 6;
constexpr unsigned kFieldBits[kFields] = {64, 32, 32, 32, 32, 16};
// seq and flags are unsigned.
constexpr bool kFieldSigned[kFields] = {true, false, true, true, true, false};
constexpr unsigned kOrderBits = 3;
constexpr unsigned kMethodBits = 2;
constexpr uint64_t kMethodRice5 = 1;  // 0b01: 5-bit parameters (Table 23)
constexpr unsigned kPartitionBits = 4;
constexpr unsigned kParamBits = 5;
constexpr uint32_t kEscape = 31;  // 0b11111
constexpr unsigned kWidthBits = 5;
constexpr unsigned kMaxOrder = 4;
// Larger values could overflow the order-4 prediction in 64 bits.
constexpr int64_t kPredictLimit = int64_t{1} << 58;
constexpr int64_t kResidualLimit = int64_t{1} << 31;
// First record number, count, and the encoder's counts per turn (0: the
// angle field is coded in 0.001 degrees).
constexpr size_t kBlockHeadBytes = 8;
constexpr size_t kAngleField = 3;

// The Sampler's angle from encoder counts (Sampler::unwrap).
int64_t mdegOfCounts(int64_t counts, uint16_t cpr) {
  return counts * 360000 / cpr;
}

// The encoder counts that give `mdeg`, when there are any. The map from
// counts to 0.001 degrees is one to one while cpr < 360000.
bool countsOfMdeg(int64_t mdeg, uint16_t cpr, int64_t& counts) {
  const int64_t k0 = mdeg * cpr / 360000;
  for (int64_t k = k0 - 1; k <= k0 + 1; ++k) {
    if (mdegOfCounts(k, cpr) == mdeg) {
      counts = k;
      return true;
    }
  }
  return false;
}

int64_t field(const Sample& s, size_t f) {
  switch (f) {
    case 0:
      return s.tUs;
    case 1:
      return s.seq;
    case 2:
      return s.steps;
    case 3:
      return s.angleMdeg;
    case 4:
      return s.raw;
    default:
      return s.flags;
  }
}

void setField(Sample& s, size_t f, int64_t v) {
  switch (f) {
    case 0:
      s.tUs = v;
      break;
    case 1:
      s.seq = static_cast<uint32_t>(v);
      break;
    case 2:
      s.steps = static_cast<int32_t>(v);
      break;
    case 3:
      s.angleMdeg = static_cast<int32_t>(v);
      break;
    case 4:
      s.raw = static_cast<int32_t>(v);
      break;
    default:
      s.flags = static_cast<uint16_t>(v);
      break;
  }
}

// The fixed predictors of RFC 9639, Table 20.
int64_t predict(const int64_t* x, size_t i, unsigned order) {
  SAFECRACKER_ASSERT(order <= kMaxOrder && i >= order);
  switch (order) {
    case 0:
      return 0;
    case 1:
      return x[i - 1];
    case 2:
      return 2 * x[i - 1] - x[i - 2];
    case 3:
      return 3 * x[i - 1] - 3 * x[i - 2] + x[i - 3];
    default:
      return 4 * x[i - 1] - 6 * x[i - 2] + 4 * x[i - 3] - x[i - 4];
  }
}

// Zigzag folding (RFC 9639, section 9.2.7.2).
uint32_t fold(int32_t r) {
  return r >= 0 ? static_cast<uint32_t>(r) << 1
                : (static_cast<uint32_t>(-(r + 1)) << 1) | 1u;
}
int32_t unfold(uint32_t u) {
  return (u & 1u) == 0 ? static_cast<int32_t>(u >> 1)
                       : -static_cast<int32_t>(u >> 1) - 1;
}

// Bits to hold `r` as a signed two's complement number.
unsigned signedWidth(int32_t r) {
  uint32_t m =
      r >= 0 ? static_cast<uint32_t>(r) : static_cast<uint32_t>(-(r + 1));
  unsigned w = 1;
  while (m != 0) {
    ++w;
    m >>= 1;
  }
  return w;
}

struct FieldCode {
  unsigned order = 0;
  uint32_t param = 0;  // Rice parameter, or kEscape
  unsigned width = 0;  // with kEscape: bits per residual
  uint64_t cost = UINT64_MAX;
};

// Residuals of one field for one order. False when one is out of range.
bool residuals(const int64_t* x, size_t n, unsigned order, int32_t* res) {
  for (size_t i = order; i < n; ++i) {
    const int64_t r = x[i] - predict(x, i, order);
    if (r <= -kResidualLimit || r >= kResidualLimit) {
      return false;
    }
    res[i - order] = static_cast<int32_t>(r);
  }
  return true;
}

// The cheapest Rice parameter or escape for `count` residuals.
void bestParam(const int32_t* res, size_t count, FieldCode& c) {
  uint64_t sum[kEscape] = {};
  unsigned width = 0;
  for (size_t i = 0; i < count; ++i) {
    const uint32_t u = fold(res[i]);
    for (uint32_t k = 0; k < kEscape; ++k) {
      sum[k] += u >> k;
    }
    const unsigned w = res[i] == 0 ? 0 : signedWidth(res[i]);
    width = w > width ? w : width;
  }
  c.param = kEscape;
  c.width = width;
  uint64_t best = kWidthBits + static_cast<uint64_t>(count) * width;
  for (uint32_t k = 0; k < kEscape; ++k) {
    const uint64_t bits = sum[k] + static_cast<uint64_t>(count) * (1 + k);
    if (bits < best) {
      best = bits;
      c.param = k;
    }
  }
  c.cost = best;
}

// Picks the order and parameter with the fewest bits. False when no order
// keeps every residual in range.
bool chooseCode(const int64_t* x, size_t n, unsigned warmBits, int32_t* res,
                FieldCode& out) {
  bool small = true;
  for (size_t i = 0; i < n; ++i) {
    small = small && x[i] > -kPredictLimit && x[i] < kPredictLimit;
  }
  bool found = false;
  for (unsigned order = 0; order <= kMaxOrder && order <= n; ++order) {
    if ((order > 0 && !small) || !residuals(x, n, order, res)) {
      continue;
    }
    FieldCode c;
    c.order = order;
    bestParam(res, n - order, c);
    c.cost += kOrderBits + static_cast<uint64_t>(order) * warmBits +
              kMethodBits + kPartitionBits + kParamBits;
    if (c.cost < out.cost) {
      out = c;
      found = true;
    }
  }
  return found;
}

}  // namespace

size_t encodeSampleBlock(uint32_t first, const Sample* samples, size_t count,
                         uint16_t angleCpr, SampleCodecWork& work, uint8_t* out,
                         size_t cap) {
  SAFECRACKER_ASSERT(count > 0 && count <= kSampleBlockMax);
  if (cap < kBlockHeadBytes) {
    return 0;
  }
  put32(out, first);
  put16(out + 4, static_cast<uint16_t>(count));
  // The angle is coded in encoder counts when every sample's angle is one
  // the Sampler makes from counts: about one bit a sample instead of
  // nine, since one count is 88 thousandths of a degree.
  uint16_t cpr = angleCpr;
  int64_t* x = work.x;
  int32_t* res = work.res;
  for (size_t i = 0; i < count && cpr != 0; ++i) {
    if (!countsOfMdeg(samples[i].angleMdeg, cpr, x[i])) {
      cpr = 0;
    }
  }
  put16(out + 6, cpr);
  BitWriter w(out + kBlockHeadBytes, cap - kBlockHeadBytes);
  for (size_t f = 0; f < kFields; ++f) {
    for (size_t i = 0; i < count; ++i) {
      if (f == kAngleField && cpr != 0) {
        (void)countsOfMdeg(samples[i].angleMdeg, cpr, x[i]);  // found above
      } else {
        x[i] = field(samples[i], f);
      }
    }
    FieldCode c;
    if (!chooseCode(x, count, kFieldBits[f], res, c)) {
      return 0;
    }
    (void)residuals(x, count, c.order, res);
    w.bits(c.order, kOrderBits);
    for (unsigned i = 0; i < c.order; ++i) {
      w.bits(static_cast<uint64_t>(x[i]), kFieldBits[f]);  // warm-up
    }
    w.bits(kMethodRice5, kMethodBits);
    w.bits(0, kPartitionBits);  // one partition
    w.bits(c.param, kParamBits);
    const size_t nres = count - c.order;
    if (c.param == kEscape) {
      w.bits(c.width, kWidthBits);
      for (size_t i = 0; i < nres && c.width > 0; ++i) {
        w.bits(static_cast<uint32_t>(res[i]), c.width);
      }
    } else {
      for (size_t i = 0; i < nres; ++i) {
        const uint32_t u = fold(res[i]);
        w.unary(u >> c.param);
        w.bits(u, c.param);
      }
    }
  }
  return w.ok() ? kBlockHeadBytes + w.bytes() : 0;
}

namespace {

int64_t signExtend(uint64_t v, unsigned bits) {
  if (bits >= 64) {
    return static_cast<int64_t>(v);
  }
  const uint64_t sign = uint64_t{1} << (bits - 1);
  return static_cast<int64_t>((v ^ sign) - sign);
}

// One field of a block. False when the bits are malformed.
bool decodeField(BitReader& r, size_t f, size_t count, int64_t* x) {
  const unsigned order = static_cast<unsigned>(r.bits(kOrderBits));
  if (order > kMaxOrder || order > count) {
    return false;
  }
  for (unsigned i = 0; i < order; ++i) {
    const uint64_t v = r.bits(kFieldBits[f]);
    x[i] = kFieldSigned[f] ? signExtend(v, kFieldBits[f])
                           : static_cast<int64_t>(v);
  }
  if (r.bits(kMethodBits) != kMethodRice5 || r.bits(kPartitionBits) != 0) {
    return false;
  }
  const uint32_t param = static_cast<uint32_t>(r.bits(kParamBits));
  const unsigned width =
      param == kEscape ? static_cast<unsigned>(r.bits(kWidthBits)) : 0;
  for (size_t i = order; i < count && r.ok(); ++i) {
    int64_t res = 0;
    if (param == kEscape) {
      res = width == 0 ? 0 : signExtend(r.bits(width), width);
    } else {
      const uint64_t q = r.unary(UINT32_MAX >> param);
      const uint64_t u = (q << param) | r.bits(param);
      if (u > UINT32_MAX) {
        return false;
      }
      res = unfold(static_cast<uint32_t>(u));
    }
    x[i] = predict(x, i, order) + res;
    if (order > 0 && (x[i] <= -kPredictLimit || x[i] >= kPredictLimit)) {
      return false;  // the encoder never predicts from such values
    }
  }
  return r.ok();
}

}  // namespace

bool decodeSampleBlock(const uint8_t* in, size_t len, uint32_t& first,
                       Sample* out, size_t max, size_t& count,
                       SampleCodecWork& work) {
  if (len < kBlockHeadBytes) {
    return false;
  }
  first = get32(in);
  count = get16(in + 4);
  const uint16_t cpr = get16(in + 6);
  if (count == 0 || count > max || count > kSampleBlockMax) {
    return false;
  }
  BitReader r(in + kBlockHeadBytes, len - kBlockHeadBytes);
  int64_t* x = work.x;
  for (size_t f = 0; f < kFields; ++f) {
    if (!decodeField(r, f, count, x)) {
      return false;
    }
    for (size_t i = 0; i < count; ++i) {
      int64_t v = x[i];
      if (f == kAngleField && cpr != 0) {
        if (v <= -kPredictLimit || v >= kPredictLimit) {
          return false;
        }
        v = mdegOfCounts(v, cpr);
      }
      setField(out[i], f, v);
    }
  }
  return true;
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

// Puts one record into the open Records chunk, or a new one, uncoded. False
// when the stage buffer has no room.
bool RunStore::stagePlain(const Record& r) {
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

// Samples gather in block_ and are coded a block at a time; a line, a gap,
// a break in the record numbers or a full block ends the block first, so
// the chunks stay in record order.
bool RunStore::stageRecord(const Record& r) {
  if (r.kind != RecordKind::Sample) {
    return flushBlock() && stagePlain(r);
  }
  if (blockCount_ == kSampleBlockMax ||
      (blockCount_ > 0 && r.number != blockFirst_ + blockCount_)) {
    if (!flushBlock()) {
      return false;
    }
  }
  if (blockCount_ == 0) {
    blockFirst_ = r.number;
  }
  block_[blockCount_++] = r.sample;
  return true;
}

// Codes the gathered samples into Samples chunks. A block that does not fit
// one chunk is split in halves; a sample that cannot be coded at all is
// stored uncoded. False when the stage buffer has no room: what is left
// stays in block_ for the next try.
bool RunStore::flushBlock() {
  sealChunk();
  for (size_t pass = 0; pass < kSampleBlockMax && blockCount_ > 0; ++pass) {
    size_t n = blockCount_;
    size_t len = 0;
    for (size_t tries = 0; tries < 10 && n > 0; ++tries) {
      len = encodeSampleBlock(blockFirst_, block_, n, angleCpr_, work_, coded_,
                              sizeof coded_);
      if (len > 0 || n == 1) {
        break;
      }
      n /= 2;
    }
    if (len == 0) {
      Record plain{};
      plain.number = blockFirst_;
      plain.slots = 1;
      plain.kind = RecordKind::Sample;
      plain.sample = block_[0];
      if (!stagePlain(plain)) {
        return false;
      }
      sealChunk();
      n = 1;
    } else {
      if (!room(len)) {
        return false;
      }
      startChunk(ChunkType::Samples);
      put(coded_, len);
      staged_.lastRecord = blockFirst_ + static_cast<uint32_t>(n) - 1;
      staged_.hasSample = true;
      staged_.lastSeq = block_[n - 1].seq;
      sealChunk();
    }
    memmove(block_, block_ + n, (blockCount_ - n) * sizeof block_[0]);
    blockCount_ -= n;
    blockFirst_ += static_cast<uint32_t>(n);
  }
  return blockCount_ == 0;
}

bool RunStore::stageGap(uint32_t from, uint32_t to, GapWhy why) {
  if (!flushBlock()) {
    return false;
  }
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

// A log that cannot be written out is given more room, and loses records
// only when that is used up too. PX4's logger writes through a buffer in
// RAM: "It causes a dropout if the write buffer fills up during this time"
// and "Increasing the log buffer helps" (PX4, Logging, "Dropouts"). SQLite
// lets its write-ahead log grow while a checkpoint cannot complete: "the
// WAL file will grow without bound" (https://www.sqlite.org/wal.html).
Status RunStore::stageAhead() {
  const Status s = stage();
  if (s != Status::Ok && s != Status::Full) {
    return s;
  }
  // Every record below next_ is in a sealed chunk, in the open chunk or in
  // the sample block: all three are kept until commit() has written them.
  const uint32_t held = next_ - 1;
  if (held > d_.log.savedThrough()) {
    const Status m = d_.log.markSavedThrough(held);
    if (m != Status::Ok) {
      return m;
    }
  }
  return s;
}

Status RunStore::writeStaged() {
  sealChunk();
  if (used_ == 0) {
    return Status::Ok;
  }
  d_.flashMutex.lock();
  const uint32_t freeNow = d_.fs.freeBytes();
  d_.flashMutex.unlock();
  if (freeNow < used_ + kFlashMarginBytes) {
    uint32_t deleted = 0;
    const Status r = makeRoom(static_cast<uint32_t>(used_), runId_, deleted);
    if (r != Status::Ok) {
      return r;  // Full: the records stay in the ring; the machine holds
    }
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

// The frozen fault window's samples, oldest first, as Window chunks. They
// go into the file before the ring's records of this commit. Status::Full:
// the stage buffer is full; the rest follows after it is written.
Status RunStore::stageWindow() {
  if (window_ == nullptr || !window_->frozen() || windowStaged_) {
    return Status::Ok;
  }
  if (!flushBlock()) {
    return Status::Full;
  }
  const uint32_t n = window_->count();
  // Each pass stages at least one sample, so `n` bounds the loop.
  for (uint32_t pass = 0; pass <= n && windowNext_ < n; ++pass) {
    size_t k = n - windowNext_;
    k = k < kSampleBlockMax ? k : kSampleBlockMax;
    for (size_t i = 0; i < k; ++i) {
      const Status r =
          window_->read(windowNext_ + static_cast<uint32_t>(i), block_[i]);
      if (r != Status::Ok) {
        k = i;  // an unreadable sample ends the window here
        windowNext_ = n;
        break;
      }
    }
    size_t len = 0;
    for (size_t tries = 0; tries < 10 && k > 0; ++tries) {
      len = encodeSampleBlock(0, block_, k, angleCpr_, work_, coded_,
                              sizeof coded_);
      if (len > 0 || k == 1) {
        break;
      }
      k /= 2;
    }
    if (k > 0 && len > 0) {
      if (!room(len)) {
        return Status::Full;
      }
      startChunk(ChunkType::Window);
      put(coded_, len);
      sealChunk();
    }
    // A sample that cannot be coded at all is left out.
    windowNext_ += static_cast<uint32_t>(k > 0 ? k : 1);
  }
  windowStaged_ = true;
  return Status::Ok;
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
    Status st = stageWindow();
    if (st == Status::Ok) {
      st = stage();
    }
    if (st == Status::Ok && !flushBlock()) {
      st = Status::Full;  // written below, then the rest is coded
    }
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
  if (windowStaged_) {
    // The window's samples are in the file, which is closed and synced.
    windowStaged_ = false;
    windowNext_ = 0;
    const Status w = window_->release();
    if (w != Status::Ok) {
      return w;
    }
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
  blockCount_ = 0;
  windowNext_ = 0;
  windowStaged_ = false;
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
  blockCount_ = 0;
  windowNext_ = 0;
  windowStaged_ = false;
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

// ---- Run files and full flash
// -------------------------------------------------

Status RunStore::listRuns(RunEntry* out, size_t max, size_t& count) {
  count = 0;
  FileSystem::Entry* entries = entries_;
  size_t n = 0;
  d_.flashMutex.lock();
  const Status s = d_.fs.list(entries, kMaxRuns, n);
  d_.flashMutex.unlock();
  if (s != Status::Ok && s != Status::Full) {
    return s;
  }
  bool more = s == Status::Full;
  for (size_t i = 0; i < n; ++i) {
    RunEntry e{};
    if (!parseRunName(entries[i].name, e.runId, e.copied)) {
      continue;
    }
    if (count == max) {
      more = true;
      break;
    }
    e.bytes = entries[i].bytes;
    out[count++] = e;
  }
  return more ? Status::Full : Status::Ok;
}

uint32_t RunStore::nextRunId(uint32_t atLeast) {
  RunEntry* runs = runs_;
  size_t n = 0;
  (void)listRuns(runs, kMaxRuns, n);
  uint32_t top = atLeast;
  for (size_t i = 0; i < n; ++i) {
    top = runs[i].runId > top ? runs[i].runId : top;
  }
  SAFECRACKER_ASSERT(top < UINT32_MAX);  // four billion runs
  return top + 1;
}

Status RunStore::copiedBytes(uint32_t keepRunId, uint64_t& bytes) {
  bytes = 0;
  RunEntry* runs = runs_;
  size_t n = 0;
  const Status s = listRuns(runs, kMaxRuns, n);
  if (s != Status::Ok && s != Status::Full) {
    return s;
  }
  SAFECRACKER_ASSERT(n <= kMaxRuns);
  for (size_t i = 0; i < n; ++i) {
    if (runs[i].copied && runs[i].runId != keepRunId) {
      bytes += runs[i].bytes;
    }
  }
  return s;
}

// The run in progress is read too, up to its last save: each save appends
// whole chunks and closes the file (writeStaged), and this read is a job of
// the same Storage task, so it never meets a save half done.
Status RunStore::readRun(uint32_t runId, uint32_t at, size_t& got,
                         uint32_t& fileBytes) {
  got = 0;
  fileBytes = 0;
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  char path[kRunPathBytes];
  runPath(runId, path, sizeof path);
  d_.flashMutex.lock();
  Status s = d_.fs.size(path, fileBytes);
  if (s == Status::NotReady) {
    copiedRunPath(runId, path, sizeof path);
    s = d_.fs.size(path, fileBytes);
  }
  if (s == Status::Ok && at < fileBytes) {
    s = d_.fs.read(path, at, readBuf_, sizeof readBuf_, got);
    if (s == Status::Ok && got == 0) {
      s = Status::IoError;  // the size said there was more
    }
  }
  d_.flashMutex.unlock();
  return s;
}

Status RunStore::openFileBytes(uint32_t& bytes) {
  bytes = 0;
  if (!open_) {
    return Status::NotReady;
  }
  d_.flashMutex.lock();
  const Status s = d_.fs.size(path_, bytes);
  d_.flashMutex.unlock();
  return s;
}

Status RunStore::fileCrc(uint32_t runId, uint32_t& bytes, uint32_t& crc) {
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  char path[kRunPathBytes];
  runPath(runId, path, sizeof path);
  d_.flashMutex.lock();
  Status s = d_.fs.size(path, bytes);
  d_.flashMutex.unlock();
  if (s != Status::Ok) {
    return s;
  }
  uint32_t state = kCrc32Start;
  uint32_t at = 0;
  // One read of scratch_ at a time; the file's size bounds the loop.
  const uint32_t reads = bytes / sizeof scratch_ + 1;
  for (uint32_t i = 0; i < reads && at < bytes; ++i) {
    size_t got = 0;
    d_.flashMutex.lock();
    s = d_.fs.read(path, at, scratch_, sizeof scratch_, got);
    d_.flashMutex.unlock();
    if (s != Status::Ok || got == 0) {
      return s != Status::Ok ? s : Status::IoError;
    }
    state = crc32Update(state, scratch_, got);
    at += static_cast<uint32_t>(got);
  }
  crc = crc32Final(state);
  return at == bytes ? Status::Ok : Status::IoError;
}

Status RunStore::markCopied(uint32_t runId, uint32_t bytes, uint32_t crc) {
  if (d_.stepper.isRunning() || (open_ && runId == runId_)) {
    return Status::Refused;
  }
  uint32_t have = 0;
  uint32_t sum = 0;
  const Status s = fileCrc(runId, have, sum);
  if (s != Status::Ok) {
    return s;  // NotReady: no uncopied file of that run
  }
  if (have != bytes || sum != crc) {
    return Status::Invalid;
  }
  char from[kRunPathBytes];
  char to[kRunPathBytes];
  runPath(runId, from, sizeof from);
  copiedRunPath(runId, to, sizeof to);
  d_.flashMutex.lock();
  const Status r = d_.fs.rename(from, to);
  d_.flashMutex.unlock();
  return r;
}

Status RunStore::makeRoom(uint32_t needBytes, uint32_t keepRunId,
                          uint32_t& deleted) {
  deleted = 0;
  if (d_.stepper.isRunning()) {
    return Status::Refused;
  }
  const uint64_t want = static_cast<uint64_t>(needBytes) + kFlashMarginBytes;
  RunEntry* runs = runs_;
  size_t n = 0;
  (void)listRuns(runs, kMaxRuns, n);
  // Each pass deletes one file or stops; the list as first read bounds the
  // loop, with one more pass to look at the room after the last file went.
  const size_t listed = n;
  for (size_t pass = 0; pass <= listed; ++pass) {
    d_.flashMutex.lock();
    const uint32_t freeNow = d_.fs.freeBytes();
    d_.flashMutex.unlock();
    if (freeNow >= want) {
      return Status::Ok;
    }
    size_t oldest = n;
    for (size_t i = 0; i < n; ++i) {
      if (runs[i].copied && runs[i].runId != keepRunId &&
          (oldest == n || runs[i].runId < runs[oldest].runId)) {
        oldest = i;
      }
    }
    if (oldest == n) {
      return Status::Full;
    }
    char path[kRunPathBytes];
    copiedRunPath(runs[oldest].runId, path, sizeof path);
    d_.flashMutex.lock();
    const Status s = d_.fs.remove(path);
    d_.flashMutex.unlock();
    if (s != Status::Ok) {
      return s;
    }
    ++deleted;
    runs[oldest] = runs[n - 1];
    --n;
  }
  return Status::Full;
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
    case ResumeWhy::ZeroLost:
      return "dial_position_lost";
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

// The checks of the record itself.
ResumeWhy checkResumeRecord(const Checkpoint& cp,
                            const CheckpointReport& report, bool zeroSetNow) {
  const ResumeWhy why = fromFound(report.found);
  if (why != ResumeWhy::Ok) {
    return why;
  }
  if (cp.status != RunStatus::InProgress) {
    return ResumeWhy::RunEnded;
  }
  // Start needs a dial position, so a run has one until a stall or a hard
  // stop clears it (Machine::loseDialPosition). The save after that fault
  // stores the cleared one; Set zero since the restart replaces it.
  if (!cp.zeroSet && !zeroSetNow) {
    return ResumeWhy::ZeroLost;
  }
  return ResumeWhy::Ok;
}

namespace {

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
  plan.why = checkResumeRecord(cp, report, now.zeroSet);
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
