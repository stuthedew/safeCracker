// TMC2209 driver module against the simulated chip (tmc2209_sim.h). Each
// failure the brief names is forced: no supply, wrong checksum, lost write,
// broken line, reset after a supply loss.
#include <gtest/gtest.h>

#include "tmc2209_sim.h"

namespace {

namespace t = safecracker::tmc2209;
using safecracker::DriverConfig;
using safecracker::DriverStatus;
using safecracker::Status;

constexpr safecracker::Tmc2209Board kBoard{3, 110, 11};

DriverConfig config(int32_t runMa = 800, int32_t holdMa = 400) {
  return DriverConfig{runMa, holdMa, 0, -1, -1, -1, -1};
}

struct Rig {
  simtmc::Chip chip;
  simtmc::Steps steps;
  safecracker::Tmc2209 drv{chip, steps, kBoard};
};

// ------------------------------------------------------------- datagrams

// Expected bytes from Klipper's own CRC routine (tmc_uart.py, _calc_crc8),
// an implementation independent of this one.
TEST(Tmc2209Datagram, ReadRequestMatchesKlipperCrc) {
  uint8_t out[t::kReadLength];
  t::encodeRead(3, t::kIfcnt, out);
  const uint8_t want[] = {0x05, 0x03, 0x02, 0x62};
  EXPECT_EQ(0, memcmp(out, want, sizeof(want)));
}

TEST(Tmc2209Datagram, WriteHighByteFirstWithWriteBit) {
  uint8_t out[t::kWriteLength];
  t::encodeWrite(3, t::kGconf, 0x140, out);
  const uint8_t want[] = {0x05, 0x03, 0x80, 0x00, 0x00, 0x01, 0x40, 0x6B};
  EXPECT_EQ(0, memcmp(out, want, sizeof(want)));
}

TEST(Tmc2209Datagram, ReplyDecodedAndChecked) {
  uint8_t in[t::kReplyLength] = {0x05, 0xFF, 0x02, 0, 0, 0, 0x07, 0xE2};
  uint32_t v = 0;
  EXPECT_TRUE(t::decodeReply(in, t::kIfcnt, v));
  EXPECT_EQ(7u, v);
  EXPECT_FALSE(t::decodeReply(in, t::kGstat, v));  // other register
  in[7] ^= 1;
  EXPECT_FALSE(t::decodeReply(in, t::kIfcnt, v));  // checksum
  in[7] ^= 1;
  in[1] = 0x03;
  EXPECT_FALSE(t::decodeReply(in, t::kIfcnt, v));  // not to the master
}

// ---------------------------------------------------- defaults and current

TEST(Tmc2209Defaults, FactoryOtpGivesDatasheetSpreadCycleValues) {
  const t::ChipDefaults d = t::defaultsFromOtp(0);
  EXPECT_EQ(3, d.toff);
  EXPECT_EQ(5, d.hstrt);
  EXPECT_EQ(0, d.hend);
  EXPECT_EQ(2, d.tbl);
  EXPECT_EQ(1, d.iholddelay);
}

TEST(Tmc2209Defaults, SpreadCycleOtpCarriesChopconfBits) {
  // otp2.7 set; OTP1 = 0b1011'0100: TOFF=4, hstrt0=1, hstrt1=1, hend0=1;
  // otp2.0 = hend1; otp0.7 = TBL %01; otp2.3..2.4 = %11 -> IHOLDDELAY 8.
  const uint32_t otp =
      (1u << 23) | (3u << 19) | (1u << 16) | (0xB4u << 8) | (1u << 7);
  const t::ChipDefaults d = t::defaultsFromOtp(otp);
  EXPECT_EQ(4, d.toff);
  EXPECT_EQ(3, d.hstrt);
  EXPECT_EQ(3, d.hend);
  EXPECT_EQ(1, d.tbl);
  EXPECT_EQ(8, d.iholddelay);
}

// I = (CS+1)/32 * V_FS / (R + 20 mOhm) / sqrt(2), R = 110 mOhm (DS p. 53).
TEST(Tmc2209Current, LowRangeWhenItReaches) {
  t::CurrentBits cb{};
  ASSERT_TRUE(t::currentBits(800, 400, 110, cb));
  EXPECT_TRUE(cb.vsense);
  EXPECT_EQ(25u, cb.irun);   // 32*0.13*0.8*1.414/0.18 = 26.1 -> 26 - 1
  EXPECT_EQ(12u, cb.ihold);  // 13.07 -> 13 - 1
}

TEST(Tmc2209Current, HighRangeAboveLowFullScale) {
  t::CurrentBits cb{};
  ASSERT_TRUE(t::currentBits(1500, 750, 110, cb));
  EXPECT_FALSE(cb.vsense);
  EXPECT_EQ(26u, cb.irun);  // 32*0.13*1.5*1.414/0.325 = 27.15 -> 27 - 1
  EXPECT_EQ(13u, cb.ihold);
}

TEST(Tmc2209Current, AboveFullScaleRefused) {
  t::CurrentBits cb{};
  EXPECT_FALSE(t::currentBits(1900, 500, 110, cb));
  EXPECT_FALSE(t::currentBits(0, 500, 110, cb));
  // The limit the Core is given is the last value that is accepted.
  for (int32_t sense : {50, 110, 220}) {
    const int32_t top = t::maxRunCurrentMa(sense);
    EXPECT_TRUE(t::currentBits(top, top, sense, cb)) << sense;
    EXPECT_FALSE(t::currentBits(top + 1, top, sense, cb)) << sense;
  }
  EXPECT_EQ(t::maxRunCurrentMa(110), 1795);
}

TEST(Tmc2209Current, HoldNeverAboveRun) {
  t::CurrentBits cb{};
  ASSERT_TRUE(t::currentBits(500, 900, 110, cb));
  EXPECT_EQ(cb.irun, cb.ihold);
}

// ------------------------------------------------------------- configure

TEST(Tmc2209Configure, WritesEveryRegisterAndClearsReset) {
  Rig r;
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  EXPECT_EQ(0x140u, r.chip.reg(t::kGconf));
  EXPECT_EQ(12u | 25u << 8 | 1u << 16, r.chip.reg(t::kIholdIrun));
  // intpol, vsense, TBL=2, HEND=0, HSTRT=5, TOFF=3.
  EXPECT_EQ((1u << 28) | (1u << 17) | (2u << 15) | (5u << 4) | 3u,
            r.chip.reg(t::kChopconf));
  EXPECT_TRUE(r.chip.hasWritten(t::kTcoolthrs));
  EXPECT_TRUE(r.chip.hasWritten(t::kSgthrs));
  DriverStatus ds{};
  ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
  EXPECT_FALSE(ds.anyError());
  EXPECT_EQ(6u, r.chip.reg(t::kIfcnt));  // GSTAT + 5 registers
}

TEST(Tmc2209Configure, SettingsOverrideDefaults) {
  Rig r;
  DriverConfig c = config();
  c.chopper = 1;
  c.toff = 4;
  c.tbl = 1;
  c.hstrt = 3;
  c.hend = 2;
  ASSERT_EQ(Status::Ok, r.drv.configure(c));
  EXPECT_EQ(0x144u, r.chip.reg(t::kGconf));  // en_SpreadCycle
  EXPECT_EQ((1u << 28) | (1u << 17) | (1u << 15) | (2u << 7) | (3u << 4) | 4u,
            r.chip.reg(t::kChopconf));
}

// IOIN VERSION 0x21 (DS p. 25). Another chip in the socket, here a TMC2208
// (0x20), is refused before any register is written.
TEST(Tmc2209Identity, WrongVersionRefusedBeforeAnyWrite) {
  Rig r;
  r.chip.version = 0x20;
  EXPECT_EQ(Status::IoError, r.drv.configure(config()));
  EXPECT_STREQ(r.drv.commProblem(), "wrong_chip");
  EXPECT_EQ(0u, r.chip.reg(t::kIfcnt));
  EXPECT_FALSE(r.chip.hasWritten(t::kGconf));
}

// "A high level on the pin SPREAD inverts this flag" (DS p. 23): with the
// pin high, en_SpreadCycle is written inverted, so the chopper is still the
// one the setting asks for.
TEST(Tmc2209Identity, SpreadPinHighInvertsTheBit) {
  Rig r;
  r.chip.spreadPin = true;
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));  // StealthChop
  EXPECT_TRUE(r.drv.spreadPinHigh());
  EXPECT_EQ(0x144u, r.chip.reg(t::kGconf));
  DriverConfig c = config();
  c.chopper = 1;  // SpreadCycle
  ASSERT_EQ(Status::Ok, r.drv.configure(c));
  EXPECT_EQ(0x140u, r.chip.reg(t::kGconf));
  r.chip.spreadPin = false;
  ASSERT_EQ(Status::Ok, r.drv.configure(c));
  EXPECT_FALSE(r.drv.spreadPinHigh());
  EXPECT_EQ(0x144u, r.chip.reg(t::kGconf));
}

TEST(Tmc2209Configure, OutOfRangeRefusedBeforeAnyWrite) {
  const auto bad = [](void (*change)(DriverConfig&)) {
    Rig r;
    DriverConfig c = config();
    change(c);
    EXPECT_EQ(Status::Invalid, r.drv.configure(c));
    EXPECT_FALSE(r.chip.hasWritten(t::kGconf));
  };
  bad([](DriverConfig& c) { c.toff = 0; });  // driver off
  bad([](DriverConfig& c) { c.toff = 16; });
  bad([](DriverConfig& c) { c.tbl = 4; });
  bad([](DriverConfig& c) { c.hstrt = 8; });
  bad([](DriverConfig& c) { c.hend = 16; });
  bad([](DriverConfig& c) { c.chopper = 2; });
  bad([](DriverConfig& c) { c.runCurrentMa = 2500; });
  bad([](DriverConfig& c) {  // TOFF=1 needs TBL >= 2
    c.toff = 1;
    c.tbl = 1;
  });
  bad([](DriverConfig& c) {  // effective HEND + HSTRT = 12 + 8 > 16
    c.hend = 15;
    c.hstrt = 7;
  });
}

TEST(Tmc2209Configure, RefusedWhileLatched) {
  Rig r;
  r.drv.faultReaction();
  EXPECT_EQ(Status::Latched, r.drv.configure(config()));
  EXPECT_EQ(0, r.chip.datagrams);
}

// ------------------------------------------------------------- failures

// The host's register read takes the registers the datasheet marks R or RW
// (section 5, "Register Map") and no others.
TEST(Tmc2209HostRead, ReadsTheDatasheetsReadableRegistersOnly) {
  Rig r;
  uint32_t v = 0;
  ASSERT_EQ(Status::Ok,
            r.drv.readDriverRegister(safecracker::tmc2209::kChopconf, v));
  EXPECT_EQ(v, 0x10000053u);  // the chip's reset value
  int readable = 0;
  for (int reg = 0; reg <= 127; ++reg) {
    readable +=
        safecracker::Tmc2209::readable(static_cast<uint8_t>(reg)) ? 1 : 0;
  }
  EXPECT_EQ(readable, 15);
  // Write-only: IHOLD_IRUN, TCOOLTHRS, SGTHRS. Not a register: 0x7F.
  for (const uint8_t reg :
       {uint8_t{0x10}, uint8_t{0x14}, uint8_t{0x40}, uint8_t{0x7F}}) {
    v = 77;
    EXPECT_EQ(Status::Invalid, r.drv.readDriverRegister(reg, v)) << int{reg};
    EXPECT_EQ(v, 77u);
  }
}

TEST(Tmc2209HostRead, NoSupplyIsTimeout) {
  Rig r;
  r.chip.powerOff();
  uint32_t v = 0;
  EXPECT_EQ(Status::Timeout,
            r.drv.readDriverRegister(safecracker::tmc2209::kIoin, v));
}

TEST(Tmc2209Failure, NoSupplyIsTimeout) {
  Rig r;
  r.chip.powerOff();
  EXPECT_EQ(Status::Timeout, r.drv.configure(config()));
  DriverStatus ds{};
  EXPECT_EQ(Status::Timeout, r.drv.readStatus(ds));
  EXPECT_STREQ(r.drv.commProblem(), "no_answer");
}

TEST(Tmc2209Failure, WrongChecksumRetried) {
  Rig r;
  r.chip.badCrcReplies = 4;
  uint32_t v = 0;
  EXPECT_EQ(Status::Ok, r.drv.readRegister(t::kOtpRead, v));
  EXPECT_EQ(r.drv.commProblem(), nullptr);  // the last attempt worked
  r.chip.badCrcReplies = 5;
  EXPECT_EQ(Status::IoError, r.drv.readRegister(t::kOtpRead, v));
  EXPECT_STREQ(r.drv.commProblem(), "bad_reply");
}

TEST(Tmc2209Failure, ShortReplyIsIoError) {
  Rig r;
  r.chip.shortReplies = 5;
  uint32_t v = 0;
  EXPECT_EQ(Status::IoError, r.drv.readRegister(t::kGstat, v));
  EXPECT_STREQ(r.drv.commProblem(), "bad_reply");
}

TEST(Tmc2209Failure, LostWriteRetriedThroughIfcnt) {
  Rig r;
  r.chip.lostWrites = 4;
  EXPECT_EQ(Status::Ok, r.drv.writeRegister(t::kGconf, 0x140));
  EXPECT_EQ(0x140u, r.chip.reg(t::kGconf));
  r.chip.lostWrites = 5;
  EXPECT_EQ(Status::IoError, r.drv.writeRegister(t::kGconf, 0x144));
  EXPECT_STREQ(r.drv.commProblem(), "write_failed");  // IFCNT did not count
}

// After a datagram it rejects, the chip ignores the line until it has been
// idle for 12 bit times (DS p. 18). Every datagram waits for that first, so
// a rejected write costs no further attempt.
TEST(Tmc2209Failure, EveryDatagramWaitsForTheRecoveryIdle) {
  Rig r;
  r.chip.lostWrites = 1;
  const int before = r.chip.datagrams;
  ASSERT_EQ(Status::Ok, r.drv.writeRegister(t::kGconf, 0x140));
  const int sent = r.chip.datagrams - before;
  EXPECT_EQ(r.chip.idleWaits, r.chip.datagrams);
  // IFCNT, lost write, IFCNT, write, IFCNT: no read was lost.
  EXPECT_EQ(5, sent);
}

TEST(Tmc2209Failure, MissingEchoIsIoError) {
  Rig r;
  r.chip.echo = false;
  uint32_t v = 0;
  EXPECT_EQ(Status::IoError, r.drv.readRegister(t::kGstat, v));
  EXPECT_STREQ(r.drv.commProblem(), "no_echo");
  EXPECT_EQ(Status::IoError, r.drv.configure(config()));
}

TEST(Tmc2209Failure, SupplyLossResetsAndConfigureRestores) {
  Rig r;
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  r.chip.powerOff();
  r.chip.powerOn();  // Stop button released: registers at reset values
  DriverStatus ds{};
  ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
  EXPECT_TRUE(ds.reset);
  EXPECT_EQ(0x101u, r.chip.reg(t::kGconf));
  // IFCNT went back to 0: the cached count must not fool the write check.
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
  EXPECT_FALSE(ds.reset);
  EXPECT_EQ(0x140u, r.chip.reg(t::kGconf));
}

TEST(Tmc2209Failure, DriverErrorClearedByConfigure) {
  Rig r;
  r.chip.setGstatBits(t::kGstatDrvErr);
  DriverStatus ds{};
  ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
  EXPECT_TRUE(ds.driverError);
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
  EXPECT_FALSE(ds.driverError);
}

// ---------------------------------------------------------------- status

TEST(Tmc2209Status, EachFlagMapped) {
  struct Case {
    uint32_t drv;
    uint32_t gstat;
    bool DriverStatus::*flag;
  };
  const Case cases[] = {
      {1u << 0, 0, &DriverStatus::overtempWarning},
      {1u << 1, 0, &DriverStatus::overtemp},
      {1u << 2, 0, &DriverStatus::shortToGroundA},
      {1u << 3, 0, &DriverStatus::shortToGroundB},
      {1u << 4, 0, &DriverStatus::lowSideShortA},
      {1u << 5, 0, &DriverStatus::lowSideShortB},
      {0, t::kGstatDrvErr, &DriverStatus::driverError},
      {0, t::kGstatUvCp, &DriverStatus::chargePumpUv},
  };
  for (const Case& c : cases) {
    Rig r;
    ASSERT_EQ(Status::Ok, r.drv.configure(config()));
    r.chip.setDrvStatus(c.drv);
    r.chip.setGstatBits(c.gstat);
    DriverStatus ds{};
    ASSERT_EQ(Status::Ok, r.drv.readStatus(ds));
    EXPECT_TRUE(ds.*c.flag);
    EXPECT_EQ(c.flag != &DriverStatus::overtempWarning, ds.anyError());
  }
}

// ----------------------------------------------------------- Stop button

TEST(Tmc2209StopButton, SupplyLevelsWithHysteresis) {
  Rig r;
  r.chip.pinMv = 900;  // 9.9 V: between the levels, still "no supply"
  EXPECT_TRUE(r.drv.stopButtonPressed());
  r.chip.pinMv = 910;  // 10.01 V
  EXPECT_FALSE(r.drv.stopButtonPressed());
  EXPECT_EQ(10010, r.drv.supplyMv());
  r.chip.pinMv = 870;  // 9.57 V: between the levels, still supplied
  EXPECT_FALSE(r.drv.stopButtonPressed());
  r.chip.pinMv = 860;  // 9.46 V
  EXPECT_TRUE(r.drv.stopButtonPressed());
  r.chip.pinMv = -1;  // failed reading
  EXPECT_TRUE(r.drv.stopButtonPressed());
}

TEST(Tmc2209StopButton, EnableLineReadOnlyWhileEnabled) {
  Rig r;
  r.chip.enableLineOpen = true;
  EXPECT_FALSE(r.drv.stopButtonPressed());  // disabled: line high anyway
  ASSERT_EQ(Status::Ok, r.drv.enable());
  EXPECT_TRUE(r.drv.stopButtonPressed());
  r.chip.enableLineOpen = false;
  EXPECT_FALSE(r.drv.stopButtonPressed());
}

// ------------------------------------------------------ enable and steps

TEST(Tmc2209Enable, EnableLineFollowsCommandAndFault) {
  Rig r;
  ASSERT_EQ(Status::Ok, r.drv.enable());
  EXPECT_TRUE(r.chip.enabled);
  ASSERT_EQ(Status::Ok, r.drv.runForward());
  r.drv.faultReaction();
  EXPECT_TRUE(r.steps.forced);
  EXPECT_FALSE(r.chip.enabled);
  EXPECT_EQ(Status::Latched, r.drv.enable());
  EXPECT_FALSE(r.chip.enabled);
}

TEST(Tmc2209Enable, RefusedWithoutPulsePeripheral) {
  Rig r;
  r.steps.isReady = false;
  EXPECT_EQ(Status::IoError, r.drv.enable());
  EXPECT_FALSE(r.chip.enabled);
}

TEST(Tmc2209Steps, CommandsPassThrough) {
  Rig r;
  ASSERT_EQ(Status::Ok, r.drv.enable());
  ASSERT_EQ(Status::Ok, r.drv.setSpeedInMilliHz(32000));
  ASSERT_EQ(Status::Ok, r.drv.setAcceleration(500));
  ASSERT_EQ(Status::Ok, r.drv.move(-320));
  EXPECT_EQ(32000u, r.steps.speed);
  EXPECT_EQ(500u, r.steps.accel);
  EXPECT_EQ(-320, r.steps.lastMove);
  EXPECT_TRUE(r.drv.isRunning());
  r.drv.stopMove();
  EXPECT_FALSE(r.drv.isRunning());
  ASSERT_EQ(Status::Ok, r.drv.runBackward());
  EXPECT_FALSE(r.steps.forward);
}

TEST(Tmc2209Steps, PulsePositionFromCounter) {
  Rig r;
  r.steps.counter = -40000;
  EXPECT_EQ(-40000, r.drv.pulsePosition());
}

// ------------------------------------------------------------------ DIAG

TEST(Tmc2209Diag, StallTestWritesAndConfigureTurnsItOff) {
  Rig r;
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  ASSERT_EQ(Status::Ok, r.drv.setStallOutputTest(true));
  EXPECT_EQ(0xFFFFFu, r.chip.reg(t::kTcoolthrs));
  EXPECT_EQ(255u, r.chip.reg(t::kSgthrs));
  ASSERT_EQ(Status::Ok, r.drv.configure(config()));
  EXPECT_EQ(0u, r.chip.reg(t::kTcoolthrs));
  EXPECT_EQ(0u, r.chip.reg(t::kSgthrs));
  r.chip.diag = true;
  EXPECT_TRUE(r.drv.diagHigh());
}

}  // namespace
