// AS5600 driver against a simulated chip: every status path of the bus and
// of the magnet, and the configuration register (docs/firmware/sensors.md).
#include "safecracker/devices/as5600.h"

#include <gtest/gtest.h>

#include "sim_as5600.h"

namespace {

using safecracker::As5600;
using safecracker::Magnet;
using safecracker::Status;

struct Rig {
  sim::SimAs5600 chip;
  As5600 enc{chip};
};

TEST(As5600, NameAndResolution) {
  Rig r;
  EXPECT_STREQ(r.enc.name(), "AS5600");
  EXPECT_EQ(r.enc.countsPerRev(), 4096u);
  EXPECT_EQ(r.enc.magnet(), Magnet::Unknown);
}

TEST(As5600, ReadsStatusAndRawAngleInOneTransfer) {
  Rig r;
  r.chip.setAngle(0x0ABC);
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(counts, 0x0ABC);
  EXPECT_EQ(r.chip.transfers, 1);
  EXPECT_EQ(r.chip.lastWrite, 0x0B);
  EXPECT_EQ(r.chip.lastReadLen, 3u);
  EXPECT_EQ(r.enc.magnet(), Magnet::Ok);
}

TEST(As5600, ReadsBothEndsOfTheRange) {
  Rig r;
  uint16_t counts = 1;
  r.chip.setAngle(0);
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(counts, 0);
  r.chip.setAngle(4095);
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(counts, 4095);
}

TEST(As5600, IgnoresTheUnusedHighBitsOfRawAngle) {
  Rig r;
  r.chip.regs[0x0C] = 0xF1;
  r.chip.regs[0x0D] = 0x23;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(counts, 0x123);
}

TEST(As5600, NoAnswerIsAnIoErrorEverywhere) {
  Rig r;
  r.chip.noAnswer = true;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::IoError);
  EXPECT_EQ(r.enc.selfTest(), Status::IoError);
  EXPECT_EQ(r.enc.configure(-1), Status::IoError);
}

// The cause the fault record carries (AngleSensor::problem).
TEST(As5600, ProblemNamesTheCauseOfTheLastFailure) {
  Rig r;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.problem(), nullptr);
  r.chip.noAnswer = true;
  EXPECT_EQ(r.enc.read(counts), Status::IoError);
  EXPECT_STREQ(r.enc.problem(), "no_answer");
  r.chip.noAnswer = false;
  const struct {
    Magnet magnet;
    const char* code;
  } cases[] = {{Magnet::Missing, "no_magnet"},
               {Magnet::TooWeak, "magnet_weak"},
               {Magnet::TooStrong, "magnet_strong"}};
  for (const auto& c : cases) {
    r.chip.setMagnet(c.magnet);
    EXPECT_EQ(r.enc.selfTest(), Status::Invalid);
    EXPECT_STREQ(r.enc.problem(), c.code);
  }
  r.chip.setMagnet(Magnet::Ok);
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(r.enc.problem(), nullptr);
}

// After a failed transfer the driver sends the address alone, which tells
// a chip that does not acknowledge from a bus held low (ESP-IDF
// i2c_master_probe: ESP_ERR_NOT_FOUND, ESP_ERR_TIMEOUT) and from a chip
// that answers its address but whose read failed.
TEST(As5600, AProbeAfterAFailureNamesTheBusProblem) {
  Rig r;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::Ok);
  EXPECT_EQ(r.chip.probes, 0);  // never after a transfer that worked
  r.chip.timeout = true;
  EXPECT_EQ(r.enc.read(counts), Status::Timeout);
  EXPECT_STREQ(r.enc.problem(), "bus_stuck");
  EXPECT_EQ(r.chip.probes, 1);
  r.chip.timeout = false;
  r.chip.shortBy = 1;
  EXPECT_EQ(r.enc.read(counts), Status::IoError);
  EXPECT_STREQ(r.enc.problem(), "read_failed");
  r.chip.shortBy = 0;
  r.chip.noAnswer = true;
  EXPECT_EQ(r.enc.selfTest(), Status::IoError);
  EXPECT_STREQ(r.enc.problem(), "no_answer");
  r.chip.noAnswer = false;
  r.chip.ignoreWrites = true;  // it answers, but keeps its old CONF
  EXPECT_EQ(r.enc.configure(5), Status::IoError);
  EXPECT_STREQ(r.enc.problem(), "write_failed");
}

TEST(As5600, ATimeoutIsPassedOn) {
  Rig r;
  r.chip.timeout = true;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::Timeout);
  EXPECT_EQ(r.enc.selfTest(), Status::Timeout);
  EXPECT_EQ(r.enc.configure(3), Status::Timeout);
}

TEST(As5600, AShortReadIsAnIoError) {
  Rig r;
  r.chip.shortBy = 1;
  uint16_t counts = 0;
  EXPECT_EQ(r.enc.read(counts), Status::IoError);
  EXPECT_EQ(r.enc.configure(-1), Status::IoError);
  r.chip.shortBy = 3;  // nothing at all
  EXPECT_EQ(r.enc.read(counts), Status::IoError);
  r.chip.shortBy = 2;
  EXPECT_EQ(r.enc.selfTest(), Status::IoError);
}

TEST(As5600, AMagnetOutOfRangeFailsReadAndSelfTest) {
  struct Case {
    Magnet magnet;
    Status status;
  };
  const Case cases[] = {{Magnet::Ok, Status::Ok},
                        {Magnet::Missing, Status::Invalid},
                        {Magnet::TooWeak, Status::Invalid},
                        {Magnet::TooStrong, Status::Invalid}};
  for (const Case& c : cases) {
    Rig r;
    r.chip.setMagnet(c.magnet);
    r.chip.setAngle(100);
    uint16_t counts = 0;
    EXPECT_EQ(r.enc.read(counts), c.status);
    EXPECT_EQ(counts, 100);  // the angle the chip gave is still returned
    EXPECT_EQ(r.enc.magnet(), c.magnet);
    EXPECT_EQ(r.enc.selfTest(), c.status);
  }
}

TEST(As5600, MagnetDetectedClearIsMissingWhateverTheGainBits) {
  Rig r;
  r.chip.regs[0x0B] = 0x00;
  EXPECT_EQ(r.enc.selfTest(), Status::Invalid);
  EXPECT_EQ(r.enc.magnet(), Magnet::Missing);
  r.chip.regs[0x0B] = 0x08;  // MH set, MD clear
  EXPECT_EQ(r.enc.selfTest(), Status::Invalid);
  EXPECT_EQ(r.enc.magnet(), Magnet::Missing);
}

TEST(As5600, MinusOneKeepsTheChipFilter) {
  Rig r;
  r.chip.regs[0x07] = 0x2B;  // WD on, FTH 010, SF 11
  r.chip.regs[0x08] = 0x03;  // LPM3
  EXPECT_EQ(r.enc.configure(-1), Status::Ok);
  EXPECT_EQ(r.chip.regs[0x07], 0x0B);  // watchdog off, filter kept
  EXPECT_EQ(r.chip.regs[0x08], 0x00);  // normal power mode
}

TEST(As5600, WritesTheFilterSetting) {
  for (int32_t f = 0; f <= 31; ++f) {
    Rig r;
    EXPECT_EQ(r.enc.configure(f), Status::Ok);
    EXPECT_EQ(r.chip.regs[0x07], static_cast<uint8_t>(f));
  }
}

TEST(As5600, KeepsTheBitsItDoesNotOwn) {
  Rig r;
  r.chip.regs[0x07] = 0xC0;  // blank bits that "may contain factory settings"
  r.chip.regs[0x08] = 0xFC;  // PWMF, OUTS and HYST
  EXPECT_EQ(r.enc.configure(5), Status::Ok);
  EXPECT_EQ(r.chip.regs[0x07], 0xC5);
  EXPECT_EQ(r.chip.regs[0x08], 0xFC);
}

TEST(As5600, RefusesAFilterOutsideTheRegister) {
  Rig r;
  EXPECT_EQ(r.enc.configure(32), Status::Invalid);
  EXPECT_EQ(r.enc.configure(-2), Status::Invalid);
  EXPECT_EQ(r.enc.configure(255), Status::Invalid);
  EXPECT_EQ(r.chip.transfers, 0);
}

TEST(As5600, AWriteThatDidNotTakeIsAnIoError) {
  Rig r;
  r.chip.regs[0x08] = 0x01;  // LPM1, which must be switched off
  r.chip.ignoreWrites = true;
  EXPECT_EQ(r.enc.configure(-1), Status::IoError);
  r.chip.regs[0x08] = 0x00;
  EXPECT_EQ(r.enc.configure(4), Status::IoError);  // SF stays 00
}

TEST(As5600, ReadsTheGain) {
  Rig r;
  r.chip.regs[0x1A] = 64;
  uint8_t agc = 0;
  EXPECT_EQ(r.enc.readAgc(agc), Status::Ok);
  EXPECT_EQ(agc, 64);
  r.chip.noAnswer = true;
  EXPECT_EQ(r.enc.readAgc(agc), Status::IoError);
}

TEST(As5600, NeverWritesTheBurnRegister) {
  Rig r;
  uint16_t counts = 0;
  for (int32_t f = -1; f <= 31; ++f) {
    (void)r.enc.configure(f);
    (void)r.enc.read(counts);
    (void)r.enc.selfTest();
  }
  EXPECT_EQ(r.chip.burns, 0);
}

}  // namespace
