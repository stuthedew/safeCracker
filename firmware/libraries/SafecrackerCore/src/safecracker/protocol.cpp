#include "safecracker/protocol.h"

#include <ArduinoJson.h>
#include <math.h>
#include <string.h>

#include "safecracker/assert.h"
#include "safecracker/base64.h"
#include "safecracker/moves.h"
#include "safecracker/run_store.h"

namespace safecracker {

namespace {

// Bump allocator over a fixed buffer, handed to ArduinoJson through its
// documented Allocator interface (arduinojson.org/v7/api/jsondocument).
// Each block is preceded by its size so that reallocate() can copy.
class Arena : public ArduinoJson::Allocator {
 public:
  Arena(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap) {
    SAFECRACKER_ASSERT(buf != nullptr && cap > 0);
  }

  void* allocate(size_t size) override {
    const size_t need = kHeader + ((size + kAlign - 1) & ~(kAlign - 1));
    if (used_ + need > cap_) {
      return nullptr;
    }
    uint8_t* block = buf_ + used_;
    used_ += need;
    memcpy(block, &size, sizeof(size));
    return block + kHeader;
  }
  void deallocate(void*) override {}
  void* reallocate(void* ptr, size_t newSize) override {
    if (ptr == nullptr) {
      return allocate(newSize);
    }
    // The size is read from the bytes in front of the block, so the block
    // must be one this arena gave out.
    const uintptr_t block = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t base = reinterpret_cast<uintptr_t>(buf_);
    SAFECRACKER_ASSERT(block >= base + kHeader && block <= base + used_);
    size_t oldSize = 0;
    memcpy(&oldSize, static_cast<uint8_t*>(ptr) - kHeader, sizeof(oldSize));
    if (newSize <= oldSize) {
      return ptr;
    }
    void* fresh = allocate(newSize);
    if (fresh != nullptr) {
      memcpy(fresh, ptr, oldSize);
    }
    return fresh;
  }

 private:
  static constexpr size_t kAlign = 8;
  static constexpr size_t kHeader = 8;
  uint8_t* buf_;
  size_t cap_;
  size_t used_ = 0;
};

int32_t toMilli(double v) { return static_cast<int32_t>(lround(v * 1000.0)); }

bool readMilli(JsonObjectConst o, const char* name, int32_t& out) {
  SAFECRACKER_ASSERT(name != nullptr);
  JsonVariantConst v = o[name];
  if (v.isNull()) {
    return true;  // optional: the caller's default stays
  }
  if (!v.is<double>()) {
    return false;
  }
  const double d = v.as<double>();
  if (!(d > -2.0e6 && d < 2.0e6)) {
    return false;
  }
  out = toMilli(d);
  return true;
}

bool readInt(JsonObjectConst o, const char* name, int32_t& out, bool required) {
  SAFECRACKER_ASSERT(name != nullptr);
  JsonVariantConst v = o[name];
  if (v.isNull()) {
    return !required;
  }
  if (!v.is<int32_t>()) {
    return false;
  }
  out = v.as<int32_t>();
  return true;
}

// A whole number from 0 to 4,294,967,295.
bool readU32(JsonObjectConst o, const char* name, uint32_t& out) {
  SAFECRACKER_ASSERT(name != nullptr);
  JsonVariantConst v = o[name];
  if (!v.is<uint32_t>()) {
    return false;
  }
  out = v.as<uint32_t>();
  return true;
}

// The numbers of a trial combination: two to kMaxCombination dial numbers.
bool readCombination(JsonObjectConst o, Message& m) {
  JsonArrayConst a = o["n"].as<JsonArrayConst>();
  if (a.isNull() || a.size() < 2 || a.size() > kMaxCombination) {
    return false;
  }
  m.numberCount = 0;
  for (JsonVariantConst v : a) {
    if (!v.is<double>()) {
      return false;
    }
    const double d = v.as<double>();
    if (!(d >= 0 && d < 2.0e6)) {  // the range of readMilli, and not negative
      return false;
    }
    m.numbers[m.numberCount++] = toMilli(d);
  }
  return true;
}

// The commands that change the run's list of trial combinations, and the
// Manual cycles that take numbers.
bool parseTrialCmd(const char* op, JsonObjectConst o, Message& m) {
  SAFECRACKER_ASSERT(op != nullptr);
  if (strcmp(op, "trial") == 0) {
    m.op = Op::Trial;
    return readCombination(o, m);
  }
  if (strcmp(op, "try") == 0) {
    m.op = Op::Try;
    return readCombination(o, m);
  }
  if (strcmp(op, "position") == 0) {
    m.op = Op::Position;
    return readCombination(o, m);
  }
  if (strcmp(op, "trials_clear") == 0) {
    m.op = Op::TrialsClear;
    return true;
  }
  return false;
}

// The register address has 7 bits (TMC2209 datasheet, UART datagrams).
bool parseDriverRegCmd(const char* op, JsonObjectConst o, Message& m) {
  if (strcmp(op, "driver_reg") != 0) {
    return false;
  }
  m.op = Op::DriverReg;
  return readInt(o, "reg", m.reg, true) && m.reg >= 0 && m.reg <= 127;
}

// The check of the motor driver's DIAG wire on a new board
// (docs/firmware/motor-driver.md, on-target check 10).
bool parseDiagCmd(const char* op, JsonObjectConst o, Message& m) {
  if (strcmp(op, "diag") == 0) {
    m.op = Op::Diag;
    return true;
  }
  if (strcmp(op, "diag_test") != 0 || !o["on"].is<bool>()) {
    return false;
  }
  m.op = Op::DiagTest;
  m.on = o["on"].as<bool>();
  return true;
}

// The skipped-step test turns the dial one way: toward rising (1) or
// falling (-1) numbers, as a jog does.
bool parseStallCmd(const char* op, JsonObjectConst o, Message& m) {
  if (strcmp(op, "stall_test") != 0) {
    return false;
  }
  m.op = Op::StallTest;
  return readInt(o, "dir", m.dir, true) && (m.dir == 1 || m.dir == -1);
}

// The laptop's copy of a run (docs/firmware/run-storage.md, item 9).
// `run_read` asks as MAVLink's LOG_REQUEST_DATA does, with the log's id,
// "Offset into the log" and "Number of bytes" (common.xml, message 119).
bool parseRunCopyCmd(const char* op, JsonObjectConst o, Message& m) {
  if (strcmp(op, "run_read") == 0) {
    m.op = Op::RunRead;
    return readU32(o, "run", m.run) && readU32(o, "at", m.at) &&
           readU32(o, "len", m.len);
  }
  if (strcmp(op, "run_copied") == 0) {
    m.op = Op::RunCopied;
    return readU32(o, "run", m.run) && readU32(o, "bytes", m.len) &&
           readU32(o, "crc", m.crc);
  }
  // MAVLink's LOG_REQUEST_END names no log either: "Stop log transfer and
  // resume normal logging" (common.xml, message 122).
  if (strcmp(op, "run_read_stop") == 0) {
    m.op = Op::RunReadStop;
    return true;
  }
  return false;
}

// The commands parseCmd does not read itself.
bool parseOtherCmd(const char* op, JsonObjectConst o, Message& m) {
  if (strcmp(op, "jog_stop") == 0) {
    m.op = Op::JogStop;
    return true;
  }
  if (strcmp(op, "restart") == 0) {
    m.op = Op::Restart;
    return true;
  }
  if (strcmp(op, "runs") == 0) {
    m.op = Op::Runs;
    return true;
  }
  if (strcmp(op, "storage_format") == 0) {
    m.op = Op::StorageFormat;
    return true;
  }
  if (strcmp(op, "run_resume") == 0) {
    m.op = Op::RunResume;
    return true;
  }
  if (strcmp(op, "wheel_count") == 0) {
    m.op = Op::WheelCount;
    m.numberCount = 0;
    return true;
  }
  return parseDriverRegCmd(op, o, m) || parseTrialCmd(op, o, m) ||
         parseRunCopyCmd(op, o, m) || parseDiagCmd(op, o, m) ||
         parseStallCmd(op, o, m);
}

// The host's clock in a Start command, as RFC 3339 writes a date and time:
// "1985-04-12T23:20:50.52Z" (RFC 3339, 5.8). It goes into the run header
// as text, so only the characters such a time is made of are let through.
// A Start without it is accepted: the header then has no host time.
bool readHostTime(JsonObjectConst o, Message& m) {
  m.hostTime[0] = '\0';
  if (o["time"].isNull()) {
    return true;
  }
  const char* t = o["time"] | "";
  const size_t len = strlen(t);
  if (len < 20 || len > kHostTimeMax || t[4] != '-' || t[7] != '-' ||
      (t[10] != 'T' && t[10] != 't') || t[13] != ':' || t[16] != ':') {
    return false;
  }
  for (size_t i = 0; i < len; ++i) {
    const char c = t[i];
    const bool digit = c >= '0' && c <= '9';
    if (!digit && c != '-' && c != ':' && c != '.' && c != '+' && c != 'T' &&
        c != 't' && c != 'Z' && c != 'z') {
      return false;
    }
  }
  memcpy(m.hostTime, t, len + 1);
  return true;
}

// What a state command may carry besides its name.
bool readPackmlFields(JsonObjectConst o, Message& m) {
  if (m.command == Command::Start) {
    return readHostTime(o, m);
  }
  // Unhold can name the wheel count the run goes on with (the hold with
  // the cause wheel_count).
  return m.command != Command::Unhold || o["wheels"].isNull() ||
         (readInt(o, "wheels", m.wheels, true) && m.wheels >= kMinWheels &&
          m.wheels <= kMaxWheels);
}

bool parseCmd(JsonObjectConst o, Message& m) {
  if (!o["id"].is<uint32_t>()) {
    return false;
  }
  m.id = o["id"].as<uint32_t>();
  m.hasId = true;
  const char* op = o["op"] | "";
  if (parseCommand(op, m.command)) {
    m.op = Op::Packml;
    return readPackmlFields(o, m);
  }
  if (strcmp(op, "mode") == 0) {
    m.op = Op::Mode;
    return parseMode(o["mode"] | "", m.mode);
  }
  if (strcmp(op, "jog") == 0) {
    m.op = Op::Jog;
    return readInt(o, "dir", m.dir, true) && (m.dir == 1 || m.dir == -1) &&
           readMilli(o, "nps", m.mnps) && m.mnps >= 0;
  }
  if (strcmp(op, "dial") == 0) {
    m.op = Op::Dial;
    return o["n"].is<double>() && readMilli(o, "n", m.toMnum) && m.toMnum >= 0;
  }
  if (strcmp(op, "goto") == 0) {
    m.op = Op::Goto;
    return o["to"].is<double>() && readMilli(o, "to", m.toMnum) &&
           m.toMnum >= 0 && readInt(o, "dir", m.dir, false) && m.dir >= -1 &&
           m.dir <= 1 && readInt(o, "turns", m.turns, false) && m.turns >= 0 &&
           m.turns <= 100;
  }
  if (strcmp(op, "read") == 0) {
    m.op = Op::Read;
    return o["to"].is<double>() && readMilli(o, "to", m.toMnum) &&
           m.toMnum >= 0 && readInt(o, "dir", m.dir, true) &&
           (m.dir == 1 || m.dir == -1) && readMilli(o, "nps", m.mnps) &&
           m.mnps >= 0 && readMilli(o, "stop_mNm", m.stopUnm) && m.stopUnm >= 0;
  }
  const bool isSet = strcmp(op, "set") == 0;
  if (isSet || strcmp(op, "unset") == 0) {
    m.op = isSet ? Op::Set : Op::Unset;
    const char* k = o["k"] | "";
    const size_t n = strlen(k);
    if (n == 0 || n >= sizeof(m.key)) {
      return false;
    }
    memcpy(m.key, k, n + 1);
    return !isSet || readInt(o, "v", m.value, true);
  }
  if (strcmp(op, "settings") == 0) {
    m.op = Op::Settings;
    return true;
  }
  return parseOtherCmd(op, o, m);
}

}  // namespace

ParseResult Parser::parse(const char* line, size_t len, Message& out) {
  if (line == nullptr || len == 0) {
    return ParseResult::BadJson;
  }
  if (len > kMaxLine) {
    return ParseResult::TooLong;
  }
  Arena arena(arena_, sizeof(arena_));
  JsonDocument doc(&arena);
  if (deserializeJson(doc, line, len) != DeserializationError::Ok) {
    return ParseResult::BadJson;
  }
  JsonObjectConst o = doc.as<JsonObjectConst>();
  if (o.isNull()) {
    return ParseResult::BadJson;
  }
  out = Message{};
  const char* t = o["t"] | "";
  if (strcmp(t, "hello") == 0) {
    out.type = MsgType::Hello;
    return readInt(o, "proto", out.proto, true) ? ParseResult::Ok
                                                : ParseResult::BadField;
  }
  if (strcmp(t, "ping") == 0) {
    out.type = MsgType::Ping;
    if (!o["n"].is<uint32_t>()) {
      return ParseResult::BadField;
    }
    out.n = o["n"].as<uint32_t>();
    return ParseResult::Ok;
  }
  if (strcmp(t, "resend") == 0) {
    out.type = MsgType::Resend;
    if (!o["from"].is<uint32_t>()) {
      return ParseResult::BadField;
    }
    out.from = o["from"].as<uint32_t>();
    return ParseResult::Ok;
  }
  if (strcmp(t, "cmd") == 0) {
    out.type = MsgType::Cmd;
    return parseCmd(o, out) ? ParseResult::Ok : ParseResult::BadField;
  }
  return ParseResult::UnknownType;
}

// Gives the helper below access to the Reporter's buffers.
struct ReporterAccess {
  static void send(Reporter& r, JsonDocument& doc) {
    const size_t need = measureJson(doc);
    if (doc.overflowed() || need == 0 || need > kMaxLine) {
      ++r.dropped_;
      return;
    }
    const size_t n = serializeJson(doc, r.line_, sizeof(r.line_));
    r.link_.writeLine(r.line_, n);
    if (r.store_ != nullptr && r.storing_ && r.storedType_) {
      r.store_->storeLine(r.line_, n);
    }
  }
  static void kind(Reporter& r, const char* t) {
    r.storedType_ = strcmp(t, "evt") == 0 || strcmp(t, "done") == 0 ||
                    strcmp(t, "ack") == 0;
  }
  static uint8_t* arena(Reporter& r) { return r.arena_; }
};

namespace {
// A value in 0.001 steps, sent as a decimal. ArduinoJson 7.4.2 keeps a
// double that a float holds exactly as a float (VariantImpl.hpp, setFloat)
// and writes a float with 6 decimal places less one per integral digit after
// the first (TextFormatter.hpp, FloatParts.hpp), so 12345.125 goes out as
// 12345.13. Values below 10,000 come out whole; this is for dial numbers and
// ratios only. Dial angles, which pass 10,000 degrees after 28 turns, go as
// whole 0.001 degrees (am, xm), as MAVLink sends a position as
// integers "since the resolution of float is not sufficient".
double milli(int32_t v) { return static_cast<double>(v) / 1000.0; }
}  // namespace

#define SAFECRACKER_DOC(type)                                 \
  Arena arena(ReporterAccess::arena(*this), kJsonArenaBytes); \
  JsonDocument doc(&arena);                                   \
  doc["t"] = type;                                            \
  ReporterAccess::kind(*this, type)

void Reporter::hello(const HelloInfo& h) {
  SAFECRACKER_ASSERT(h.fw != nullptr && h.resetReason != nullptr);
  SAFECRACKER_ASSERT(h.angleName != nullptr && h.loadName != nullptr);
  SAFECRACKER_ASSERT(h.logName != nullptr);
  SAFECRACKER_ASSERT(h.angleCountsPerRev > 0);  // divisor below
  SAFECRACKER_DOC("hello");
  doc["proto"] = kProtocolVersion;
  doc["fw"] = h.fw;
  if (h.simulated) {
    doc["sim"] = true;
  }
  JsonObject sensors = doc["sensors"].to<JsonObject>();
  JsonObject a = sensors["angle"].to<JsonObject>();
  a["name"] = h.angleName;
  a["res"] = 360.0 / static_cast<double>(h.angleCountsPerRev);
  a["lat_us"] = h.angleLatencyUs;
  JsonObject l = sensors["load"].to<JsonObject>();
  l["name"] = h.loadName;
  l["res"] = 1;
  l["lat_us"] = h.loadLatencyUs;
  doc["ferr_check"] = h.followingErrorCheck;
  doc["log"] = h.logName;
  doc["log_safe"] = h.logSurvivesPowerLoss;
  doc["reset"] = h.resetReason;
  doc["boot_n"] = h.bootCount;
  // A host cannot go on without this line, and it can without the count,
  // which the stored boot record also holds. So the count is left out
  // whole where the line would not fit, as a DNS server leaves out a set of
  // extra records: "the entire RRSet that will not fit in the response
  // should be omitted, and the reply sent as is" (RFC 2181, section 9,
  // https://www.rfc-editor.org/rfc/rfc2181#section-9). A build from this
  // repository (version text of 7 to 9 characters, 15 with "-dirty", no
  // tags: tools/build.sh) sends the count with any latency setting: those
  // end at 999,999 us (settings.cpp; protocol_test.cpp).
  if (measureJson(doc) > kMaxLine) {
    doc.remove("boot_n");
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::ack(uint32_t id, bool ok, const char* why) {
  SAFECRACKER_DOC("ack");
  doc["id"] = id;
  doc["ok"] = ok;
  if (why != nullptr) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::done(uint32_t id, const char* why, uint32_t s0, uint32_t s1) {
  SAFECRACKER_ASSERT(why != nullptr);
  SAFECRACKER_DOC("done");
  doc["id"] = id;
  doc["why"] = why;
  doc["s0"] = s0;
  doc["s1"] = s1;
  ReporterAccess::send(*this, doc);
}

void Reporter::doneReading(uint32_t id, const char* why, uint32_t s0,
                           uint32_t s1, const char* fit, bool hasCp,
                           int32_t cpMnum) {
  SAFECRACKER_ASSERT(why != nullptr && fit != nullptr);
  SAFECRACKER_DOC("done");
  doc["id"] = id;
  doc["why"] = why;
  doc["s0"] = s0;
  doc["s1"] = s1;
  doc["fit"] = fit;
  if (hasCp) {
    doc["cp"] = milli(cpMnum);
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::sample(const Sample& s) {
  SAFECRACKER_DOC("d");
  doc["s"] = s.seq;
  doc["us"] = s.tUs;
  doc["st"] = s.steps;
  doc["am"] = s.angleMdeg;
  doc["raw"] = s.raw;
  doc["f"] = s.flags;
  ReporterAccess::send(*this, doc);
}

void Reporter::state(State st, UnitMode mode, uint32_t seq, const char* why) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "state";
  doc["name"] = stateName(st);
  doc["sv"] = static_cast<uint8_t>(st);
  doc["mode"] = modeName(mode);
  doc["s"] = seq;
  if (why != nullptr) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::fault(Fault f, uint32_t bits, State st, uint32_t seq, int64_t us,
                     int32_t angleMdeg, int32_t raw, const char* why) {
  SAFECRACKER_ASSERT(f < Fault::Count);  // faultCode has a name for each
  SAFECRACKER_DOC("evt");
  doc["code"] = "fault";
  doc["fault"] = faultCode(f);
  doc["bits"] = bits;
  doc["state"] = stateName(st);
  doc["s"] = seq;
  doc["us"] = us;
  doc["am"] = angleMdeg;
  doc["raw"] = raw;
  if (why != nullptr) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::event(const char* code, uint32_t seq) {
  SAFECRACKER_ASSERT(code != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = code;
  doc["s"] = seq;
  ReporterAccess::send(*this, doc);
}

void Reporter::diag(uint32_t seq, bool test, bool high, bool seen) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "diag";
  doc["s"] = seq;
  doc["test"] = test;
  doc["high"] = high;
  doc["seen"] = seen;
  ReporterAccess::send(*this, doc);
}

namespace {
int32_t capped(int32_t v, int32_t top) { return v > top ? top : v; }
}  // namespace

void Reporter::stallStep(uint32_t seq, int32_t mrps, int32_t lostMdeg,
                         int32_t unm) {
  SAFECRACKER_ASSERT(mrps > 0 && lostMdeg >= 0 && unm >= 0);
  SAFECRACKER_DOC("evt");
  doc["code"] = "stall_step";
  doc["s"] = seq;
  doc["mrps"] = mrps;
  doc["lost_mdeg"] = lostMdeg;
  doc["unm"] = unm;
  ReporterAccess::send(*this, doc);
}

void Reporter::cycle(uint32_t seq, const char* op, const char* end) {
  SAFECRACKER_ASSERT(op != nullptr && end != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "cycle";
  doc["s"] = seq;
  doc["op"] = op;
  doc["end"] = end;
  ReporterAccess::send(*this, doc);
}

void Reporter::stallTest(uint32_t seq, const StallReport& r) {
  SAFECRACKER_ASSERT(r.end != nullptr && r.model != nullptr);
  SAFECRACKER_ASSERT(r.dir == 1 || r.dir == -1);
  SAFECRACKER_DOC("evt");
  doc["code"] = "stall_test";
  doc["s"] = seq;
  doc["dir"] = r.dir;
  doc["ma"] = capped(r.runCurrentMa, kStallReportTop);
  doc["end"] = r.end;
  doc["skip_mrps"] = capped(r.skipMrps, kStallReportTop);
  doc["clean_mrps"] = capped(r.cleanMrps, kStallReportTop);
  doc["top_mrps"] = capped(r.topMrps, kStallReportTop);
  doc["unm"] = capped(r.torqueUnm, kStallReportTopUnm);
  doc["vm_mv"] = capped(r.supplyMv, kStallReportTop);
  doc["pred_mrps"] = capped(r.predMrps, kStallReportTop);
  doc["pred_vm_mrps"] = capped(r.predVmMrps, kStallReportTop);
  doc["model"] = r.model;
  if (r.maxMrps > 0) {
    doc["max_mrps"] = capped(r.maxMrps, kStallReportTop);
  }
  if (r.kvPermille > 0) {
    doc["kv_pm"] = r.kvPermille;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::driverReg(uint32_t seq, uint8_t reg, uint32_t value) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "driver_reg";
  doc["s"] = seq;
  doc["reg"] = reg;
  doc["v"] = value;
  ReporterAccess::send(*this, doc);
}

// The angle sensor reading at which the dial shows 0, in the unit of the
// sample message's angle. Grbl reports its work coordinate offset the same
// way, so that a host "can easily compute the other position vector"
// (interface.md, WCO).
//
// `why`: the dial position was cleared by a fault that can have let the
// dial holder slip (Machine::loseDialPosition), named by that fault.
void Reporter::dialZero(uint32_t seq, bool set, int32_t zeroMdeg,
                        const char* why) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "dial_zero";
  doc["s"] = seq;
  if (set) {
    doc["am"] = zeroMdeg;
  } else {
    doc["am"] = nullptr;
  }
  if (!set && why != nullptr) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::storage(uint32_t seq, bool fileSystem, const char* fsState,
                       const char* checkpoint, bool otherCopyDamaged,
                       bool hasRun, uint32_t runId, bool runEnded) {
  SAFECRACKER_ASSERT(checkpoint != nullptr && fsState != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "storage";
  doc["s"] = seq;
  doc["fs"] = fileSystem;
  doc["fs_state"] = fsState;
  doc["ck"] = checkpoint;
  doc["ck_other_bad"] = otherCopyDamaged;
  if (hasRun) {
    doc["run"] = runId;
    doc["ended"] = runEnded;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::boot(uint32_t seq, uint32_t count, const char* reset,
                    const char* assertPlace, const char* fw,
                    const char* logName, uint32_t unsaved) {
  SAFECRACKER_ASSERT(reset != nullptr && fw != nullptr && logName != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "boot";
  doc["s"] = seq;
  doc["n"] = count;
  doc["reset"] = reset;
  if (assertPlace != nullptr && assertPlace[0] != '\0') {
    doc["at"] = assertPlace;
  }
  doc["fw"] = fw;
  doc["log"] = logName;
  doc["unsaved"] = unsaved;
  ReporterAccess::send(*this, doc);
}

void Reporter::health(uint32_t seq, const HealthRecord& h,
                      const SystemHealth* sys) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "health";
  doc["s"] = seq;
  doc["ms"] = h.ms;
  doc["gap_us"] = h.gapUs;
  doc["missed"] = h.missed;
  doc["ring"] = h.ringMax;
  doc["bad"] = h.badLines;
  doc["lines_ns"] = h.linesNotStored;
  if (sys != nullptr) {
    doc["mem"] = sys->minFreeBytes;
    JsonArray load = doc["load"].to<JsonArray>();
    load.add(sys->loadPercent[0]);
    load.add(sys->loadPercent[1]);
    doc["tx_drop"] = sys->linesDropped;
    doc["links"] = sys->linkDrops;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::ring(uint32_t seq, const char* logName, uint32_t slots,
                    const RecoveryReport& found, const char* framProblem) {
  SAFECRACKER_ASSERT(logName != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "ring";
  doc["s"] = seq;
  doc["log"] = logName;
  doc["slots"] = slots;
  doc["records"] = found.records;
  doc["formatted"] = found.formatted;
  doc["mark_lost"] = found.markLost;
  doc["torn"] = found.tornRecord;
  doc["mark_ahead"] = found.markAhead;
  doc["cleared"] = found.clearedSlots;
  if (framProblem != nullptr) {
    doc["fram"] = framProblem;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::framProblem(uint32_t seq, const char* why) {
  SAFECRACKER_ASSERT(why != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "fram";
  doc["s"] = seq;
  doc["why"] = why;
  ReporterAccess::send(*this, doc);
}

void Reporter::runFile(uint32_t seq, bool ok, const char* why, uint32_t runId,
                       uint32_t deleted, uint32_t ms) {
  SAFECRACKER_ASSERT(ok == (why == nullptr));
  SAFECRACKER_DOC("evt");
  doc["code"] = "run_file";
  doc["s"] = seq;
  doc["ok"] = ok;
  if (ok) {
    doc["run"] = runId;
    doc["deleted"] = deleted;
  } else {
    doc["why"] = why;
  }
  doc["ms"] = ms;
  ReporterAccess::send(*this, doc);
}

void Reporter::save(uint32_t seq, uint32_t runId, bool ok, const char* why,
                    bool end, uint32_t ms, uint32_t bytes) {
  SAFECRACKER_ASSERT(ok == (why == nullptr));
  SAFECRACKER_DOC("evt");
  doc["code"] = "save";
  doc["s"] = seq;
  doc["run"] = runId;
  doc["ok"] = ok;
  if (!ok) {
    doc["why"] = why;
  }
  doc["end"] = end;
  doc["ms"] = ms;
  if (ok) {
    doc["bytes"] = bytes;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::runResume(uint32_t seq, bool ok, const char* why, uint32_t runId,
                         bool zeroSet, int32_t movedMdeg, bool gap) {
  SAFECRACKER_ASSERT(ok == (why == nullptr));
  SAFECRACKER_DOC("evt");
  doc["code"] = "run_resume";
  doc["s"] = seq;
  doc["ok"] = ok;
  doc["run"] = runId;
  if (ok) {
    doc["zero_set"] = zeroSet;
    if (!zeroSet) {
      doc["moved_mdeg"] = movedMdeg;
    }
    doc["gap"] = gap;
  } else {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

// One line per run file, as MAVLink's log list is one LOG_ENTRY message per
// log (common.xml, message 118).
void Reporter::run(uint32_t seq, uint32_t runId, uint32_t bytes, bool copied) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "run";
  doc["s"] = seq;
  doc["run"] = runId;
  doc["bytes"] = bytes;
  doc["copied"] = copied;
  ReporterAccess::send(*this, doc);
}

void Reporter::runs(uint32_t seq, bool ok, uint32_t count, bool more,
                    uint32_t freeBytes) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "runs";
  doc["s"] = seq;
  doc["ok"] = ok;
  doc["n"] = count;
  doc["more"] = more;
  doc["free"] = freeBytes;
  ReporterAccess::send(*this, doc);
}

void Reporter::runData(uint32_t runId, uint32_t at, const uint8_t* data,
                       size_t n) {
  SAFECRACKER_ASSERT(data != nullptr && n >= 1 && n <= kRunDataBytes);
  char text[base64Length(kRunDataBytes) + 1];
  const size_t chars = base64Encode(data, n, text, sizeof text);
  SAFECRACKER_ASSERT(chars == base64Length(n));
  SAFECRACKER_DOC("run_data");
  doc["run"] = runId;
  doc["at"] = at;
  doc["b64"] = static_cast<const char*>(text);
  ReporterAccess::send(*this, doc);
}

void Reporter::runRead(uint32_t seq, uint32_t runId, bool ok, const char* why,
                       uint32_t at, uint32_t n, uint32_t bytes) {
  SAFECRACKER_ASSERT(ok || why != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "run_read";
  doc["s"] = seq;
  doc["run"] = runId;
  doc["ok"] = ok;
  if (!ok) {
    doc["why"] = why;
  }
  doc["at"] = at;
  doc["n"] = n;
  doc["bytes"] = bytes;
  ReporterAccess::send(*this, doc);
}

void Reporter::runCopied(uint32_t seq, uint32_t runId, bool ok,
                         const char* why) {
  SAFECRACKER_ASSERT(ok || why != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "run_copied";
  doc["s"] = seq;
  doc["run"] = runId;
  doc["ok"] = ok;
  if (!ok) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::network(bool online, const char* ip, const char* host,
                       uint16_t port, uint32_t seq) {
  SAFECRACKER_ASSERT(ip != nullptr && host != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "wifi";
  doc["s"] = seq;
  doc["online"] = online;
  if (online) {
    doc["ip"] = ip;
  }
  doc["host"] = host;
  doc["port"] = port;
  ReporterAccess::send(*this, doc);
}

void Reporter::eventValue(const char* code, uint32_t seq, const char* field,
                          int32_t v) {
  SAFECRACKER_ASSERT(code != nullptr && field != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = code;
  doc["s"] = seq;
  doc[field] = v;
  ReporterAccess::send(*this, doc);
}

void Reporter::lcNoise(uint32_t seq, int32_t unm, int32_t limUnm) {
  SAFECRACKER_ASSERT(unm >= 0 && limUnm > 0);
  SAFECRACKER_DOC("evt");
  doc["code"] = "lc_noise";
  doc["s"] = seq;
  doc["unm"] = unm;
  doc["lim_unm"] = limUnm;
  ReporterAccess::send(*this, doc);
}

void Reporter::eventText(const char* code, uint32_t seq, const char* field,
                         const char* text) {
  SAFECRACKER_ASSERT(code != nullptr && field != nullptr && text != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = code;
  doc["s"] = seq;
  doc[field] = text;
  ReporterAccess::send(*this, doc);
}

void Reporter::update(uint32_t seq, const char* phase, int32_t pct,
                      const char* why) {
  SAFECRACKER_ASSERT(phase != nullptr && pct <= 100);
  SAFECRACKER_DOC("evt");
  doc["code"] = "update";
  doc["s"] = seq;
  doc["phase"] = phase;
  if (pct >= 0) {
    doc["pct"] = pct;
  }
  if (why != nullptr) {
    doc["why"] = why;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::updateStatus(uint32_t seq, const char* last, const char* keyId) {
  SAFECRACKER_ASSERT(last != nullptr);
  SAFECRACKER_DOC("evt");
  doc["code"] = "update";
  doc["s"] = seq;
  doc["phase"] = "status";
  doc["last"] = last;
  doc["key"] = keyId != nullptr;
  if (keyId != nullptr) {
    doc["key_id"] = keyId;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::selfTest(bool driver, bool encoder, bool loadCell,
                        int32_t noiseCounts, uint32_t seq) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "self_test";
  doc["s"] = seq;
  doc["driver"] = driver;
  doc["encoder"] = encoder;
  doc["load_cell"] = loadCell;
  doc["noise"] = noiseCounts;
  ReporterAccess::send(*this, doc);
}

void Reporter::reading(int side, int index, const char* fit, bool hasCp,
                       int32_t cpMnum, int32_t backoffMdeg, bool locating,
                       uint32_t firstSeq, uint32_t seq) {
  SAFECRACKER_ASSERT(side == 0 || side == 1);
  SAFECRACKER_ASSERT(fit != nullptr);
  SAFECRACKER_ASSERT(backoffMdeg >= 0);
  SAFECRACKER_DOC("evt");
  doc["code"] = "reading";
  doc["s"] = seq;
  doc["s0"] = firstSeq;
  doc["side"] = side == 0 ? "left" : "right";
  doc["i"] = index;
  doc["fit"] = fit;
  if (hasCp) {
    doc["cp"] = milli(cpMnum);
  }
  if (backoffMdeg > 0) {
    doc["bo"] = milli(backoffMdeg);
    if (locating) {
      doc["loc"] = true;
    }
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::fitDetail(const FitReport& f, uint32_t seq) {
  SAFECRACKER_ASSERT(f.noiseCounts >= 0);
  SAFECRACKER_ASSERT(f.lineMilli >= 0 && f.lineMilli <= kFitRatioTopMilli);
  SAFECRACKER_ASSERT(f.slopeMilli >= -kFitRatioTopMilli &&
                     f.slopeMilli <= kFitRatioTopMilli);
  SAFECRACKER_DOC("evt");
  doc["code"] = "fit";
  doc["s"] = seq;
  doc["trig"] = f.triggerSeq;
  doc["base"] = f.baseCounts;
  if (f.fitted) {
    doc["xm"] = f.cpMdeg;
    doc["lf"] = f.levelCounts;
    doc["lr"] = f.riseCounts;
    doc["mf"] = f.slopeFree;
    doc["mr"] = f.slopeRise;
    doc["nf"] = f.nFree;
    doc["nr"] = f.nRise;
    doc["rs"] = f.residualCounts;
  }
  if (f.hasLine) {
    doc["lc"] = milli(f.lineMilli);
    doc["nz"] = f.noiseCounts;
  }
  if (f.hasSlope) {
    doc["sc"] = milli(f.slopeMilli);
    doc["ms"] = f.slopeRef;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::position(int phase, int32_t posMnum, const int32_t* mnum,
                        int count, int32_t leftMnum, int32_t rightMnum,
                        uint32_t seq) {
  SAFECRACKER_ASSERT(mnum != nullptr);
  SAFECRACKER_ASSERT(count >= 2 && count <= kMaxCombination);
  positionEnded_ = true;
  SAFECRACKER_DOC("evt");
  doc["code"] = "position";
  doc["s"] = seq;
  doc["ph"] = phase;
  doc["pos"] = milli(posMnum);
  JsonArray n = doc["n"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    n.add(milli(mnum[i]));
  }
  doc["left"] = milli(leftMnum);
  doc["right"] = milli(rightMnum);
  ReporterAccess::send(*this, doc);
}

void Reporter::lowPoint(int phase, bool found, int32_t lowMnum,
                        int32_t widthMnum, int32_t highMnum, uint32_t seq) {
  SAFECRACKER_DOC("evt");
  doc["code"] = "low_point";
  doc["s"] = seq;
  doc["ph"] = phase;
  if (found) {
    doc["n"] = milli(lowMnum);
  } else {
    doc["n"] = nullptr;
  }
  doc["w"] = milli(widthMnum);
  doc["high"] = milli(highMnum);
  ReporterAccess::send(*this, doc);
}

void Reporter::dialSlip(int phase, int32_t posMnum, const SlipResult& r,
                        uint32_t seq) {
  SAFECRACKER_ASSERT(r.slipped);
  SAFECRACKER_DOC("evt");
  doc["code"] = "dial_slip";
  doc["s"] = seq;
  doc["ph"] = phase;
  doc["pos"] = milli(posMnum);
  doc["at"] = r.index;
  doc["shift"] = milli(r.shiftMnum);
  JsonArray d = doc["d"].to<JsonArray>();
  d.add(milli(r.leftMnum));
  d.add(milli(r.rightMnum));
  JsonArray ref = doc["ref"].to<JsonArray>();
  ref.add(milli(r.refMnum[0]));
  ref.add(milli(r.refMnum[1]));
  JsonArray lim = doc["lim"].to<JsonArray>();
  lim.add(milli(r.limitMnum[0]));
  lim.add(milli(r.limitMnum[1]));
  ReporterAccess::send(*this, doc);
}

void Reporter::deferred(int phase, int32_t posMnum, int wheel, int count,
                        const char* why, uint32_t seq) {
  SAFECRACKER_ASSERT(count >= 1);
  SAFECRACKER_ASSERT(why != nullptr);
  SAFECRACKER_ASSERT(wheel >= 0 && wheel <= kMaxCombination);
  SAFECRACKER_DOC("evt");
  doc["code"] = "deferred";
  doc["s"] = seq;
  doc["ph"] = phase;
  doc["pos"] = milli(posMnum);
  if (wheel > 0) {
    doc["wheel"] = wheel;
  }
  doc["n"] = count;
  doc["why"] = why;
  ReporterAccess::send(*this, doc);
}

void Reporter::redo(int phase, int count, uint32_t seq) {
  SAFECRACKER_ASSERT(count >= 1);
  SAFECRACKER_DOC("evt");
  doc["code"] = "redo";
  doc["s"] = seq;
  doc["ph"] = phase;
  doc["n"] = count;
  ReporterAccess::send(*this, doc);
}

void Reporter::redone(int phase, int32_t posMnum, int wheel, bool ok, int left,
                      uint32_t seq) {
  SAFECRACKER_ASSERT(left >= 0);
  SAFECRACKER_ASSERT(wheel >= 0 && wheel <= kMaxCombination);
  SAFECRACKER_DOC("evt");
  doc["code"] = "redone";
  doc["s"] = seq;
  doc["ph"] = phase;
  doc["pos"] = milli(posMnum);
  if (wheel > 0) {
    doc["wheel"] = wheel;
  }
  doc["ok"] = ok;
  doc["n"] = left;
  ReporterAccess::send(*this, doc);
}

void Reporter::wheelId(int32_t gateMnum, const int32_t* widthMnum,
                       const bool* tested, int count, int wheel,
                       int32_t highMnum, int32_t lowMnum, uint32_t seq) {
  SAFECRACKER_ASSERT(widthMnum != nullptr && tested != nullptr);
  SAFECRACKER_ASSERT(count >= 2 && count <= kMaxCombination);
  SAFECRACKER_DOC("evt");
  doc["code"] = "wheel_id";
  doc["s"] = seq;
  doc["ph"] = 6;
  doc["n"] = milli(gateMnum);
  if (wheel > 0) {
    doc["wheel"] = wheel;
  } else {
    doc["wheel"] = nullptr;
  }
  JsonArray w = doc["w"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    if (tested[i]) {
      w.add(milli(widthMnum[i]));
    } else {
      w.add(nullptr);
    }
  }
  doc["high"] = milli(highMnum);
  doc["low"] = milli(lowMnum);
  ReporterAccess::send(*this, doc);
}

void Reporter::trial(int phase, const int32_t* mnum, int count, bool opened,
                     int32_t stopMnum, int32_t peakUnm, int32_t baseUnm,
                     uint32_t seq) {
  SAFECRACKER_ASSERT(mnum != nullptr);
  SAFECRACKER_ASSERT(count >= 2 && count <= kMaxCombination);
  positionEnded_ = true;
  SAFECRACKER_DOC("evt");
  doc["code"] = "trial";
  doc["s"] = seq;
  doc["ph"] = phase;
  JsonArray n = doc["n"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    n.add(milli(mnum[i]));
  }
  doc["opened"] = opened;
  if (opened) {
    doc["stop"] = milli(stopMnum);
  } else if (peakUnm >= 0) {
    doc["peak_unm"] = peakUnm;
  }
  if (baseUnm >= 0) {
    doc["base_unm"] = baseUnm;
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::wheelCount(int used, int measured, int32_t parkedMnum,
                          const int32_t* levelUnm, int turns,
                          const int32_t* pickMnum, const bool* pickFound,
                          uint32_t seq) {
  SAFECRACKER_ASSERT(levelUnm != nullptr && pickMnum != nullptr &&
                     pickFound != nullptr);
  SAFECRACKER_ASSERT(measured >= 0 && measured <= kMaxCombination);
  SAFECRACKER_DOC("evt");
  doc["code"] = "wheel_count";
  doc["s"] = seq;
  doc["n"] = used;
  if (measured > 0) {
    doc["meas"] = measured;
  } else {
    doc["meas"] = nullptr;
  }
  doc["at"] = milli(parkedMnum);
  JsonArray unm = doc["unm"].to<JsonArray>();
  for (int i = 0; i < turns; ++i) {
    unm.add(levelUnm[i]);
  }
  JsonArray pick = doc["pick"].to<JsonArray>();
  for (int i = 0; i < measured; ++i) {
    if (pickFound[i]) {
      pick.add(milli(pickMnum[i]));
    } else {
      pick.add(nullptr);
    }
  }
  ReporterAccess::send(*this, doc);
}

void Reporter::pong(uint32_t n) {
  SAFECRACKER_DOC("pong");
  doc["n"] = n;
  ReporterAccess::send(*this, doc);
}

void Reporter::setting(const SettingDef& d, bool isSet, int32_t value) {
  SAFECRACKER_ASSERT(d.name != nullptr && d.unit != nullptr);
  SAFECRACKER_DOC("set");
  doc["k"] = d.name;
  if (isSet) {
    doc["v"] = value;
  } else {
    doc["v"] = nullptr;
  }
  doc["u"] = d.unit;
  doc["layer"] = d.layer == Layer::Robot ? "robot" : "run";
  ReporterAccess::send(*this, doc);
}

#undef SAFECRACKER_DOC

}  // namespace safecracker
