// FRAM chip driver against the simulated MB85RS chip.
#include "safecracker/devices/fram.h"

#include <gtest/gtest.h>

#include "fram_sim.h"

using safecracker::FramChip;
using safecracker::Status;

TEST(Fram, ReadsIdAndSizesTheMB85RS2MTA) {
  fram_sim::SimFram sim;
  FramChip chip(sim);
  EXPECT_EQ(chip.sizeBytes(), 0u);
  ASSERT_EQ(chip.begin(), Status::Ok);
  EXPECT_EQ(chip.sizeBytes(), 256u * 1024u);
  EXPECT_EQ(chip.id().manufacturer, 0x04);
  EXPECT_EQ(chip.id().product1, 0x48);
}

TEST(Fram, DensityCodesMatchTheKnownParts) {
  // Sizes from the Adafruit FRAM SPI library's device table.
  EXPECT_EQ(FramChip::bytesForDensity(0x27 & 0x1F), 128u * 1024u);  // 1MT
  EXPECT_EQ(FramChip::bytesForDensity(0x48 & 0x1F), 256u * 1024u);  // 2MTA
  EXPECT_EQ(FramChip::bytesForDensity(0x28 & 0x1F), 256u * 1024u);  // 2MT
  EXPECT_EQ(FramChip::bytesForDensity(0x49 & 0x1F), 512u * 1024u);  // 4MT
  EXPECT_EQ(FramChip::bytesForDensity(0x03 & 0x1F), 8u * 1024u);    // 64V
  // MB85RS4MT
  fram_sim::SimFram big(0x49, 0x03);
  FramChip chip(big);
  ASSERT_EQ(chip.begin(), Status::Ok);
  EXPECT_EQ(chip.sizeBytes(), 512u * 1024u);
}

TEST(Fram, RefusesWhatItDoesNotKnow) {
  fram_sim::SimFram small(0x03, 0x02);  // MB85RS64V: 16-bit addresses
  FramChip a(small);
  EXPECT_EQ(a.begin(), Status::Invalid);
  EXPECT_EQ(a.sizeBytes(), 0u);
  fram_sim::SimFram other(0x48, 0x03, 0xC2, 0x7F);  // another maker
  FramChip b(other);
  EXPECT_EQ(b.begin(), Status::Invalid);
  uint8_t byte = 0;
  EXPECT_EQ(b.read(0, &byte, 1), Status::NotReady);
}

TEST(Fram, NoChipReadsAsAllOnesOrAllZeros) {
  fram_sim::SimFram ones(0xFF, 0xFF, 0xFF, 0xFF);
  FramChip a(ones);
  EXPECT_EQ(a.begin(), Status::IoError);
  fram_sim::SimFram zeros(0, 0, 0, 0);
  FramChip b(zeros);
  EXPECT_EQ(b.begin(), Status::IoError);
}

TEST(Fram, WritesAndReadsBackWithWriteEnableEveryTime) {
  fram_sim::SimFram sim;
  FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  const uint8_t data[5] = {1, 2, 3, 4, 5};
  ASSERT_EQ(chip.write(0x3FFFB, data, sizeof(data)), Status::Ok);  // the top
  sim.powerOn();  // a restart of the chip alone resets the latch
  ASSERT_EQ(chip.write(0x12345, data, sizeof(data)), Status::Ok);
  uint8_t back[5] = {};
  ASSERT_EQ(chip.read(0x3FFFB, back, sizeof(back)), Status::Ok);
  EXPECT_EQ(0, memcmp(back, data, sizeof(data)));
  ASSERT_EQ(chip.read(0x12345, back, sizeof(back)), Status::Ok);
  EXPECT_EQ(0, memcmp(back, data, sizeof(data)));
  EXPECT_EQ(sim.memory()[0x12345], 1);
  EXPECT_EQ(sim.writesWithoutWel, 0);
}

TEST(Fram, RefusesTransfersPastTheEnd) {
  fram_sim::SimFram sim;
  FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  uint8_t b[4] = {};
  EXPECT_EQ(chip.read(0x3FFFE, b, 4), Status::Invalid);
  EXPECT_EQ(chip.write(0x40000, b, 1), Status::Invalid);
  EXPECT_EQ(chip.write(0x3FFFC, b, 4), Status::Ok);
}

TEST(Fram, ClearsBlockProtectLeftByAnEarlierOwner) {
  fram_sim::SimFram sim;
  sim.setStatusRegister(0x0C);  // BP1 BP0: the whole array protected
  FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  EXPECT_EQ(sim.statusRegister() & 0x0C, 0);
  const uint8_t v = 0x42;
  ASSERT_EQ(chip.write(0x30000, &v, 1), Status::Ok);
  EXPECT_EQ(sim.memory()[0x30000], 0x42);
}

TEST(Fram, BusFailureIsReported) {
  fram_sim::SimFram sim;
  FramChip chip(sim);
  ASSERT_EQ(chip.begin(), Status::Ok);
  sim.cut.arm(0);
  const uint8_t v = 1;
  EXPECT_EQ(chip.write(0, &v, 1), Status::IoError);
  uint8_t b = 0;
  EXPECT_EQ(chip.read(0, &b, 1), Status::IoError);
  EXPECT_EQ(chip.begin(), Status::IoError);
}
