// TMC2209 driver module. Sources of every value: tmc2209.h and
// docs/firmware/motor-driver.md. Has not run on a board.
#include "safecracker/devices/tmc2209.h"

#include <string.h>

#include "safecracker/assert.h"

namespace safecracker {

namespace tmc2209 {

uint8_t crc8(const uint8_t* data, size_t len) {
  SAFECRACKER_ASSERT(data != nullptr);
  uint8_t crc = 0;
  for (size_t i = 0; i < len; ++i) {
    uint8_t byte = data[i];
    for (int bit = 0; bit < 8; ++bit) {
      const bool feedback = ((crc >> 7) ^ (byte & 0x01)) != 0;
      crc = static_cast<uint8_t>(crc << 1);
      if (feedback) {
        crc ^= 0x07;
      }
      byte = static_cast<uint8_t>(byte >> 1);
    }
  }
  return crc;
}

void encodeWrite(uint8_t node, uint8_t reg, uint32_t value,
                 uint8_t (&out)[kWriteLength]) {
  SAFECRACKER_ASSERT(node <= 3 && reg < kWriteBit);
  out[0] = kSync;
  out[1] = node;
  out[2] = static_cast<uint8_t>(reg | kWriteBit);
  // "The 32 bit data words are transmitted with the highest byte first."
  out[3] = static_cast<uint8_t>(value >> 24);
  out[4] = static_cast<uint8_t>(value >> 16);
  out[5] = static_cast<uint8_t>(value >> 8);
  out[6] = static_cast<uint8_t>(value);
  out[7] = crc8(out, kWriteLength - 1);
}

void encodeRead(uint8_t node, uint8_t reg, uint8_t (&out)[kReadLength]) {
  SAFECRACKER_ASSERT(node <= 3 && reg < kWriteBit);
  out[0] = kSync;
  out[1] = node;
  out[2] = reg;
  out[3] = crc8(out, kReadLength - 1);
}

// Klipper accepts a reply only if it equals the write datagram it would
// build from the value (tmc_uart.py, _decode_read). The same test here.
bool decodeReply(const uint8_t (&in)[kReplyLength], uint8_t reg,
                 uint32_t& value) {
  if (in[0] != kSync || in[1] != kMasterAddress || in[2] != reg ||
      crc8(in, kReplyLength - 1) != in[kReplyLength - 1]) {
    return false;
  }
  value = (static_cast<uint32_t>(in[3]) << 24) |
          (static_cast<uint32_t>(in[4]) << 16) |
          (static_cast<uint32_t>(in[5]) << 8) | static_cast<uint32_t>(in[6]);
  return true;
}

// OTP memory map, DS pp. 26-27. With otp_en_SpreadCycle (otp2.7) clear, the
// chip starts with "SpreadCycle settings: HEND=0; HSTART=5; TOFF=3". With it
// set, OTP 1.0 to 1.7 and 2.0 are CHOPCONF bits 0 to 8. TBL comes from
// otp0.7 and IHOLDDELAY from otp2.3 and otp2.4 in both cases.
ChipDefaults defaultsFromOtp(uint32_t otpRead) {
  ChipDefaults d{};
  d.tbl = ((otpRead >> 7) & 1u) != 0 ? 1 : 2;
  static constexpr int32_t kIholdDelay[4] = {1, 2, 4, 8};
  d.iholddelay = kIholdDelay[(otpRead >> 19) & 3u];
  if (((otpRead >> 23) & 1u) == 0) {
    d.toff = 3;
    d.hstrt = 5;
    d.hend = 0;
  } else {
    const uint32_t chop = (otpRead >> 8) & 0x1FFu;  // CHOPCONF bits 0..8
    d.toff = static_cast<int32_t>(chop & 0x0Fu);
    d.hstrt = static_cast<int32_t>((chop >> 4) & 0x07u);
    d.hend = static_cast<int32_t>((chop >> 7) & 0x03u);
  }
  return d;
}

namespace {

// Full-scale sense voltage V_SRT: 325 mV with vsense=0, 180 mV with
// vsense=1 (DS p. 78). The sense path adds 20 mOhm to the resistor (DS
// p. 53).
int32_t fullScaleMv(bool vsense) { return vsense ? 180 : 325; }

// CS = 32 * (R + 20 mOhm) * I * sqrt(2) / V_FS - 1, rounded, from the RMS
// current formula on DS p. 53. Not clamped. Integer only: sqrt(2) as
// 1414214 / 10^6.
int64_t scaleFor(int32_t mA, int32_t senseMilliohm, bool vsense) {
  const int64_t num = int64_t{32} * (senseMilliohm + 20) * mA * 1414214;
  const int64_t den = int64_t{fullScaleMv(vsense)} * 1000 * 1000000;
  return (num + den / 2) / den - 1;
}

// The RMS current a scale gives, in microamperes.
int64_t microampsFor(int64_t cs, int32_t senseMilliohm, bool vsense) {
  return (cs + 1) * fullScaleMv(vsense) * int64_t{1000000000} /
         (int64_t{32} * (senseMilliohm + 20) * 1414214 / 1000);
}

int64_t clampScale(int64_t cs) { return cs < 0 ? 0 : (cs > 31 ? 31 : cs); }

int64_t absDiff(int64_t a, int64_t b) { return a > b ? a - b : b - a; }

}  // namespace

// Klipper's rule: the more sensitive range (vsense=1) unless its top
// setting falls short of the run current and the other range comes closer.
// The hold current is never above the run current.
bool currentBits(int32_t runMa, int32_t holdMa, int32_t senseMilliohm,
                 CurrentBits& out) {
  SAFECRACKER_ASSERT(senseMilliohm > 0);
  if (runMa <= 0 || holdMa <= 0 || scaleFor(runMa, senseMilliohm, false) > 31) {
    return false;
  }
  bool vsense = true;
  int64_t irun = clampScale(scaleFor(runMa, senseMilliohm, true));
  const int64_t wantUa = int64_t{runMa} * 1000;
  const int64_t got = microampsFor(irun, senseMilliohm, true);
  if (irun == 31 && got < wantUa) {
    const int64_t irun0 = clampScale(scaleFor(runMa, senseMilliohm, false));
    const int64_t got0 = microampsFor(irun0, senseMilliohm, false);
    if (absDiff(wantUa, got0) < absDiff(wantUa, got)) {
      vsense = false;
      irun = irun0;
    }
  }
  const int32_t hold = holdMa < runMa ? holdMa : runMa;
  out.vsense = vsense;
  out.irun = static_cast<uint32_t>(irun);
  out.ihold =
      static_cast<uint32_t>(clampScale(scaleFor(hold, senseMilliohm, vsense)));
  return true;
}

// scaleFor() rounds to 31 or less while
// 32 * (R + 20) * mA * sqrt(2) < 32.5 * V_FS, with vsense=0.
int32_t maxRunCurrentMa(int32_t senseMilliohm) {
  SAFECRACKER_ASSERT(senseMilliohm > 0);
  const int64_t perMa = int64_t{32} * (senseMilliohm + 20) * 1414214;
  const int64_t den = int64_t{fullScaleMv(false)} * 1000 * 1000000;
  return static_cast<int32_t>((den * 65 / 2 - 1) / perMa);
}

}  // namespace tmc2209

using tmc2209::ChipDefaults;
using tmc2209::CurrentBits;
using tmc2209::currentBits;
using tmc2209::decodeReply;
using tmc2209::defaultsFromOtp;
using tmc2209::encodeRead;
using tmc2209::encodeWrite;
using tmc2209::kChopconf;
using tmc2209::kChopconfHendShift;
using tmc2209::kChopconfHstrtShift;
using tmc2209::kChopconfIntpol;
using tmc2209::kChopconfTblShift;
using tmc2209::kChopconfVsenseShift;
using tmc2209::kDrvStatus;
using tmc2209::kGconf;
using tmc2209::kGconfEnSpreadCycle;
using tmc2209::kGconfMultistepFilt;
using tmc2209::kGconfPdnDisable;
using tmc2209::kGstat;
using tmc2209::kGstatDrvErr;
using tmc2209::kGstatReset;
using tmc2209::kGstatUvCp;
using tmc2209::kIfcnt;
using tmc2209::kIholdIrun;
using tmc2209::kIoin;
using tmc2209::kIoinSpread;
using tmc2209::kIoinVersionShift;
using tmc2209::kOtpRead;
using tmc2209::kReadLength;
using tmc2209::kReplyLength;
using tmc2209::kSgthrs;
using tmc2209::kTcoolthrs;
using tmc2209::kVersion;
using tmc2209::kWriteLength;

namespace {

bool inRange(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v <= hi; }

// Field ranges from CHOPCONF (DS pp. 33-34), with -1 = the chip's default.
// TOFF=0 is refused: it is "Driver disable, all bridges off", so a driver
// configured with it would never turn the motor.
bool settingsValid(const DriverConfig& c) {
  return inRange(c.chopper, 0, 1) && (c.toff == -1 || inRange(c.toff, 1, 15)) &&
         inRange(c.tbl, -1, 3) && inRange(c.hstrt, -1, 7) &&
         inRange(c.hend, -1, 15);
}

// Rules between fields (DS pp. 33-34): "%0001: 1 - use only with TBL >= 2",
// and "Effective HEND+HSTRT <= 16", where the effective values are HEND - 3
// and HSTRT + 1.
bool combinationValid(const DriverConfig& c) {
  return !(c.toff == 1 && c.tbl < 2) && (c.hend - 3) + (c.hstrt + 1) <= 16;
}

int32_t orDefault(int32_t v, int32_t d) { return v == -1 ? d : v; }

}  // namespace

Tmc2209::Tmc2209(Tmc2209Port& port, StepGenerator& steps,
                 const Tmc2209Board& board)
    : port_(port), steps_(steps), board_(board) {
  SAFECRACKER_ASSERT(board.address <= 3 && board.senseMilliohm > 0 &&
                     board.supplyDivider > 0);
}

// ------------------------------------------------------- register access

// Every datagram starts after the 12-bit-time recovery idle (DS p. 18). The
// driver cannot tell whether the chip saw an error in the last one: a write
// the chip rejected shows only in the IFCNT read that follows it.
bool Tmc2209::sendChecked(const uint8_t* data, size_t len) {
  SAFECRACKER_ASSERT(len <= kWriteLength);
  port_.waitIdle();
  port_.discardInput();
  port_.send(data, len);
  // RX sits on the line, so the datagram comes back first. A missing or
  // different echo means the line itself is broken.
  uint8_t echo[kWriteLength] = {};
  return port_.receive(echo, len, kReplyTimeoutUs) == len &&
         memcmp(echo, data, len) == 0;
}

Status Tmc2209::readOnce(uint8_t reg, uint32_t& value) {
  uint8_t request[kReadLength];
  encodeRead(board_.address, reg, request);
  if (!sendChecked(request, kReadLength)) {
    commProblem_.store("no_echo");
    return Status::IoError;
  }
  uint8_t reply[kReplyLength] = {};
  const size_t n = port_.receive(reply, kReplyLength, kReplyTimeoutUs);
  if (n == 0) {
    commProblem_.store("no_answer");
    return Status::Timeout;
  }
  if (n == kReplyLength && decodeReply(reply, reg, value)) {
    commProblem_.store(nullptr);
    return Status::Ok;
  }
  // The read access reply datagram is 8 bytes and ends with a CRC (DS
  // p. 16): a short reply, a wrong CRC or another register's reply is a
  // garbled one.
  commProblem_.store("bad_reply");
  return Status::IoError;
}

// Tries kAttempts times. Timeout only if the driver never answered. The
// problem named is the last one other than silence, because a reply that
// came at all says more about the line than a silent attempt.
Status Tmc2209::readRegister(uint8_t reg, uint32_t& value) {
  Status last = Status::Timeout;
  const char* heard = nullptr;
  for (int i = 0; i < kAttempts; ++i) {
    last = readOnce(reg, value);
    if (last == Status::Ok) {
      return Status::Ok;
    }
    if (last != Status::Timeout) {
      heard = commProblem_.load();
    }
  }
  if (heard == nullptr) {
    return Status::Timeout;  // commProblem_ is "no_answer"
  }
  commProblem_.store(heard);
  return Status::IoError;
}

bool Tmc2209::readable(uint8_t reg) {
  // GCONF, GSTAT, IFCNT, OTP_READ, IOIN, FACTORY_CONF, TSTEP, SG_RESULT,
  // MSCNT, MSCURACT, CHOPCONF, DRV_STATUS, PWMCONF, PWM_SCALE, PWM_AUTO.
  static constexpr uint8_t kReadable[] = {0x00, 0x01, 0x02, 0x05, 0x06,
                                          0x07, 0x12, 0x41, 0x6A, 0x6B,
                                          0x6C, 0x6F, 0x70, 0x71, 0x72};
  for (const uint8_t r : kReadable) {
    if (r == reg) {
      return true;
    }
  }
  return false;
}

Status Tmc2209::readDriverRegister(uint8_t reg, uint32_t& value) {
  return readable(reg) ? readRegister(reg, value) : Status::Invalid;
}

// Klipper's write (tmc_uart.py, MCU_TMC_uart.set_register): write, read
// IFCNT, and accept the write when IFCNT went up by one, up to 5 times.
// "Each accepted write datagram becomes acknowledged by the receiver by
// incrementing an internal cyclic datagram counter (8 bit)" (DS p. 18).
Status Tmc2209::writeRegister(uint8_t reg, uint32_t value) {
  uint8_t datagram[kWriteLength];
  encodeWrite(board_.address, reg, value, datagram);
  for (int i = 0; i < kAttempts; ++i) {
    uint32_t count = 0;
    if (ifcnt_ < 0) {
      const Status s = readRegister(kIfcnt, count);
      if (s != Status::Ok) {
        return s;
      }
      ifcnt_ = static_cast<int>(count & 0xFFu);
    }
    const bool sent = sendChecked(datagram, kWriteLength);
    const Status s = readRegister(kIfcnt, count);
    if (s != Status::Ok) {
      ifcnt_ = -1;
      return s;
    }
    const int before = ifcnt_;
    ifcnt_ = static_cast<int>(count & 0xFFu);
    if (sent && ifcnt_ == ((before + 1) & 0xFF)) {
      return Status::Ok;
    }
  }
  // The reads of IFCNT worked, so the line carries replies; the writes did
  // not count.
  commProblem_.store("write_failed");
  return Status::IoError;
}

// ---------------------------------------------------------- configuration

// GSTAT flags are cleared by writing 1 to them (DS p. 24). Klipper clears
// the flags it finds set when it enables a driver (tmc.py, start_checks).
// uv_cp "is not latched and thus does not need to be cleared".
Status Tmc2209::clearGstat() {
  uint32_t gstat = 0;
  const Status s = readRegister(kGstat, gstat);
  if (s != Status::Ok) {
    return s;
  }
  const uint32_t set = gstat & (kGstatReset | kGstatDrvErr);
  return set == 0 ? Status::Ok : writeRegister(kGstat, set);
}

// GCONF: UART controls the chip (pdn_disable), the run current comes from
// the internal reference so the module's trimmer does not matter
// (I_scale_analog=0), the module's external sense resistors
// (internal_Rsense=0), microsteps from the MS1 and MS2 pins
// (mstep_reg_select=0), and multistep_filt at its reset value 1 (DS p. 23).
// TCOOLTHRS=0 keeps the StallGuard output off DIAG (DS p. 29).
Status Tmc2209::writeConfig(const DriverConfig& c, const ChipDefaults& d,
                            const CurrentBits& cb) {
  // "A high level on the pin SPREAD inverts this flag" (DS p. 23), so the
  // bit is inverted too when the pin is high.
  const bool spreadCycle = (c.chopper == 1) != spreadPin_;
  const uint32_t gconf = kGconfPdnDisable | kGconfMultistepFilt |
                         (spreadCycle ? kGconfEnSpreadCycle : 0u);
  const uint32_t iholdIrun =
      cb.ihold | (cb.irun << 8) | (static_cast<uint32_t>(d.iholddelay) << 16);
  const uint32_t chopconf =
      kChopconfIntpol | (cb.vsense ? 1u << kChopconfVsenseShift : 0u) |
      (static_cast<uint32_t>(c.tbl) << kChopconfTblShift) |
      (static_cast<uint32_t>(c.hend) << kChopconfHendShift) |
      (static_cast<uint32_t>(c.hstrt) << kChopconfHstrtShift) |
      static_cast<uint32_t>(c.toff);
  const uint8_t regs[] = {kGconf, kIholdIrun, kChopconf, kTcoolthrs, kSgthrs};
  const uint32_t values[] = {gconf, iholdIrun, chopconf, 0u, 0u};
  for (size_t i = 0; i < sizeof(regs); ++i) {
    const Status s = writeRegister(regs[i], values[i]);
    if (s != Status::Ok) {
      return s;
    }
  }
  return Status::Ok;
}

// Every value is checked before the first write. GSTAT is cleared before
// the registers are written, so a reset during the writes stays visible to
// readStatus().
Status Tmc2209::doConfigure(const DriverConfig& c) {
  CurrentBits cb{};
  if (!settingsValid(c) ||
      !currentBits(c.runCurrentMa, c.holdCurrentMa, board_.senseMilliohm, cb)) {
    return Status::Invalid;
  }
  Status s = readIdentity();
  if (s != Status::Ok) {
    return s;
  }
  ChipDefaults d{};
  s = readDefaults(d);
  if (s != Status::Ok) {
    return s;
  }
  DriverConfig full = c;
  full.toff = orDefault(c.toff, d.toff);
  full.tbl = orDefault(c.tbl, d.tbl);
  full.hstrt = orDefault(c.hstrt, d.hstrt);
  full.hend = orDefault(c.hend, d.hend);
  if (!combinationValid(full)) {
    return Status::Invalid;
  }
  s = clearGstat();
  return s == Status::Ok ? writeConfig(full, d, cb) : s;
}

// IOIN: the chip version and the SPREAD pin (DS p. 25). Any version but
// 0x21 is a different chip, such as a TMC2208 module in the socket, and
// gets IoError before any register is written. janelia-arduino's TMC2209
// library checks the same field (isCommunicating(), getVersion() ==
// VERSION).
Status Tmc2209::readIdentity() {
  uint32_t ioin = 0;
  const Status s = readRegister(kIoin, ioin);
  if (s != Status::Ok) {
    return s;
  }
  if ((ioin >> kIoinVersionShift) != kVersion) {
    commProblem_.store("wrong_chip");
    return Status::IoError;
  }
  spreadPin_ = (ioin & kIoinSpread) != 0;
  return Status::Ok;
}

// The chip's power-up values, from OTP_READ, kept for chopperDefaults().
Status Tmc2209::readDefaults(ChipDefaults& d) {
  uint32_t otp = 0;
  const Status s = readRegister(kOtpRead, otp);
  if (s == Status::Ok) {
    defaults_ = defaultsFromOtp(otp);
    defaultsKnown_ = true;
    d = defaults_;
  }
  return s;
}

Status Tmc2209::chopperDefaults(ChopperDefaults& out) {
  ChipDefaults d{};
  const Status s = readDefaults(d);
  if (s != Status::Ok && !defaultsKnown_) {
    return s;
  }
  out = {defaults_.toff, defaults_.tbl, defaults_.hstrt, defaults_.hend};
  return Status::Ok;
}

// SGTHRS=255: "A stall is signaled with SG_RESULT <= SGTHRS*2", and
// SG_RESULT is at most 510 because "Bits 9 and 0 will always show 0". The
// stall output needs TCOOLTHRS >= TSTEP, so TCOOLTHRS takes its top value
// (DS p. 29).
Status Tmc2209::setStallOutputTest(bool on) {
  if (latched()) {
    return Status::Latched;
  }
  const Status s = writeRegister(kTcoolthrs, on ? 0xFFFFFu : 0u);
  return s == Status::Ok ? writeRegister(kSgthrs, on ? 255u : 0u) : s;
}

// DRV_STATUS (DS p. 37) and GSTAT (DS p. 24), read in that order as Klipper
// does (tmc.py, _do_periodic_check).
Status Tmc2209::doReadStatus(DriverStatus& out) {
  uint32_t drv = 0;
  uint32_t gstat = 0;
  Status s = readRegister(kDrvStatus, drv);
  if (s == Status::Ok) {
    s = readRegister(kGstat, gstat);
  }
  if (s != Status::Ok) {
    return s;
  }
  out.overtempWarning = (drv & (1u << 0)) != 0;
  out.overtemp = (drv & (1u << 1)) != 0;
  out.shortToGroundA = (drv & (1u << 2)) != 0;  // s2ga
  out.shortToGroundB = (drv & (1u << 3)) != 0;  // s2gb
  out.lowSideShortA = (drv & (1u << 4)) != 0;   // s2vsa
  out.lowSideShortB = (drv & (1u << 5)) != 0;   // s2vsb
  out.reset = (gstat & kGstatReset) != 0;
  out.driverError = (gstat & kGstatDrvErr) != 0;
  out.chargePumpUv = (gstat & kGstatUvCp) != 0;
  return Status::Ok;
}

// ------------------------------------------------- enable and Stop button

Status Tmc2209::doEnable() {
  if (!steps_.ready()) {
    return Status::IoError;
  }
  port_.setEnable(true);
  enableCommanded_.store(true);
  return Status::Ok;
}

void Tmc2209::doDisable() {
  port_.setEnable(false);
  enableCommanded_.store(false);
}

// Two readings (docs/firmware-architecture.md, "Hardware Stop button"): the
// motor supply behind the button, with RepRapFirmware's two levels as
// hysteresis, and, while the firmware drives the enable line low, that line
// read back. A failed reading counts as no supply.
bool Tmc2209::doStopButtonPressed() {
  const int32_t pinMv = port_.supplySenseMv();
  const int32_t mv = pinMv < 0 ? -1 : pinMv * board_.supplyDivider;
  supplyMv_.store(mv);
  if (mv < kSupplyLowMv) {
    supplyLow_ = true;
  } else if (mv >= kSupplyOkMv) {
    supplyLow_ = false;
  }
  const bool enableOpen = enableCommanded_.load() && port_.enableLineHigh();
  stopCause_.store(supplyLow_ ? "supply_off"
                              : (enableOpen ? "enable_open" : nullptr));
  return supplyLow_ || enableOpen;
}

// ------------------------------------------------------------ step pulses

Status Tmc2209::doSetSpeed(uint32_t mHz) {
  return steps_.setSpeedInMilliHz(mHz);
}
Status Tmc2209::doSetAcceleration(uint32_t stepsPerS2) {
  return steps_.setAcceleration(stepsPerS2);
}
Status Tmc2209::doMove(int32_t steps) { return steps_.move(steps); }
Status Tmc2209::doRun(bool forward) { return steps_.run(forward); }
void Tmc2209::doStopMove() { steps_.stopMove(); }
void Tmc2209::doForceStop() { steps_.forceStop(); }
bool Tmc2209::doIsRunning() const { return steps_.isRunning(); }

int32_t Tmc2209::doPulsePosition() const { return steps_.pulseCount(); }

}  // namespace safecracker
