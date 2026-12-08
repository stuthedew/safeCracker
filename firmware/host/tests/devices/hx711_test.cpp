// HX711 driver against a simulated chip: the read sequence, sign extension,
// the bad-sample checks, settling after a restart and the self-test
// (docs/firmware/sensors.md).
#include "safecracker/devices/hx711.h"

#include <gtest/gtest.h>

#include "sim_hx711.h"

namespace {

using safecracker::Hx711;
using safecracker::Status;

struct Rig {
  sim::SimHx711 chip;
  Hx711 lc{chip};
  // One sample inside the settling time after the first read, then the
  // clock moves past it.
  void settle() {
    chip.convert(0x000100);
    int32_t c = 0;
    EXPECT_EQ(lc.read(c), Status::NotReady);
    chip.now += safecracker::hx711::kSettlingUs;
    chip.pulses = 0;
  }
  Status readRaw(uint32_t raw, int32_t& counts) {
    chip.convert(raw);
    return lc.read(counts);
  }
};

TEST(Hx711, Name) {
  Rig r;
  EXPECT_STREQ(r.lc.name(), "HX711");
}

TEST(Hx711, ReadsTwentyFourBitsWithTwentyFivePulses) {
  Rig r;
  r.settle();
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x123456, counts), Status::Ok);
  EXPECT_EQ(counts, 0x123456);
  EXPECT_EQ(r.chip.pulses, 25);  // channel A, gain 128
  EXPECT_FALSE(r.lc.dataReady());
}

TEST(Hx711, SignExtends) {
  Rig r;
  r.settle();
  struct Case {
    uint32_t raw;
    int32_t counts;
  };
  const Case cases[] = {{0x000000, 0},       {0x000001, 1},
                        {0xFFFFFF, -1},      {0x800001, -8388607},
                        {0x7FFFFE, 8388606}, {0xABCDEF, -5517841},
                        {0x400000, 4194304}};
  for (const Case& c : cases) {
    int32_t counts = 0;
    EXPECT_EQ(r.readRaw(c.raw, counts), Status::Ok) << std::hex << c.raw;
    EXPECT_EQ(counts, c.counts) << std::hex << c.raw;
  }
}

TEST(Hx711, NotReadySendsNoPulse) {
  Rig r;
  r.settle();
  int32_t counts = 7;
  EXPECT_EQ(r.lc.read(counts), Status::NotReady);
  EXPECT_EQ(counts, 7);
  EXPECT_EQ(r.chip.pulses, 0);
  r.chip.convert(1);
  EXPECT_TRUE(r.lc.dataReady());
}

// 50 ms at 80 samples/s (datasheet p. 3, Table 2): the samples at 0, 12.5,
// 25 and 37.5 ms are discarded, the one at 50 ms is kept.
TEST(Hx711, DiscardsSamplesForFiftyMsAfterARestart) {
  Rig r;
  int32_t counts = 0;
  for (int i = 0; i < 4; ++i) {
    r.chip.now = i * 12500;
    EXPECT_EQ(r.readRaw(0x7FFFFF, counts), Status::NotReady);  // not judged
  }
  r.chip.now = 50000;
  EXPECT_EQ(r.readRaw(5, counts), Status::Ok);
  r.lc.restart();
  r.chip.now += 12500;
  EXPECT_EQ(r.readRaw(5, counts), Status::NotReady);
  EXPECT_EQ(r.chip.pulses, 25 * 6);  // discarded samples are still read out
}

// The settling time is time, not a number of samples: samples that come
// sooner than every 12.5 ms are still discarded until 50 ms have passed.
TEST(Hx711, SettlingCountsTimeNotSamples) {
  Rig r;
  r.lc.restart();
  int32_t counts = 0;
  for (int i = 0; i < 10; ++i) {
    r.chip.now = i * 4990;  // 0 to 44.9 ms
    EXPECT_EQ(r.readRaw(5, counts), Status::NotReady) << i;
  }
  r.chip.now = 49999;
  EXPECT_EQ(r.readRaw(5, counts), Status::NotReady);
  r.chip.now = 50000;
  EXPECT_EQ(r.readRaw(5, counts), Status::Ok);
}

TEST(Hx711, SaturationIsABadSample) {
  Rig r;
  r.settle();
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x7FFFFF, counts), Status::Invalid);
  EXPECT_EQ(counts, 8388607);
  EXPECT_EQ(r.readRaw(0x800000, counts), Status::Invalid);
  EXPECT_EQ(counts, -8388608);
}

// A broken E+ or E- wire leaves the bridge with no signal, and the board's
// excitation sense finds it (docs/breadboard-wiring.md, wires 5a and 5b).
TEST(Hx711, NoExcitationIsABadSampleWithItsOwnStatus) {
  Rig r;
  r.settle();
  r.chip.noExcitation = true;
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x000123, counts), Status::IoError);
  EXPECT_EQ(r.readRaw(0x7FFFFF, counts), Status::IoError);  // not "saturated"
  EXPECT_EQ(r.lc.selfTest(), Status::Invalid);
  r.chip.noExcitation = false;
  EXPECT_EQ(r.readRaw(0x000123, counts), Status::Ok);
  EXPECT_EQ(r.lc.selfTest(), Status::Ok);
}

TEST(Hx711, AMissedClockEdgeLeavesDoutLowAndIsABadSample) {
  Rig r;
  r.settle();
  r.chip.missPulse = 1;
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x123456, counts), Status::Invalid);  // LSB 0
  EXPECT_EQ(counts, 0x123456 >> 1);
}

TEST(Hx711, AMissedEdgeWithLsbOneIsNotCaught) {
  // A known limit of the check (docs/firmware/sensors.md): after a missed
  // edge DOUT shows the last data bit, which is 1 half the time.
  Rig r;
  r.settle();
  r.chip.missPulse = 1;
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x123457, counts), Status::Ok);
  EXPECT_EQ(counts, 0x123457 >> 1);
}

TEST(Hx711, AnExtraClockEdgeIsNotCaught) {
  // A known limit (docs/firmware/sensors.md): the value is shifted by one
  // bit and DOUT is high after pulse 25 as usual.
  Rig r;
  r.settle();
  r.chip.extraPulse = 3;
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(0x000100, counts), Status::Ok);
  EXPECT_EQ(counts, 0x000201);
}

TEST(Hx711, DoutStuckLowIsABadSample) {
  Rig r;
  r.settle();
  r.chip.stuckLow = true;
  int32_t counts = 1;
  EXPECT_EQ(r.lc.read(counts), Status::Invalid);
  EXPECT_EQ(counts, 0);
  EXPECT_EQ(r.lc.selfTest(), Status::Invalid);
}

TEST(Hx711, NoChipNeverReadsAndFailsTheSelfTest) {
  Rig r;
  r.chip.stuckHigh = true;
  r.chip.convert(1);
  int32_t counts = 0;
  EXPECT_EQ(r.lc.read(counts), Status::NotReady);
  EXPECT_EQ(r.chip.pulses, 0);
  EXPECT_EQ(r.lc.selfTest(), Status::Timeout);
}

TEST(Hx711, SelfTestNeedsAGoodSampleSinceTheLastOne) {
  Rig r;
  EXPECT_EQ(r.lc.selfTest(), Status::Timeout);
  r.settle();
  EXPECT_EQ(r.lc.selfTest(), Status::Timeout);  // settling samples don't count
  int32_t counts = 0;
  EXPECT_EQ(r.readRaw(100, counts), Status::Ok);
  EXPECT_EQ(r.lc.selfTest(), Status::Ok);
  EXPECT_EQ(r.lc.selfTest(), Status::Timeout);  // counts were cleared
}

TEST(Hx711, OneBadSampleFailsTheSelfTest) {
  Rig r;
  r.settle();
  int32_t counts = 0;
  for (int i = 0; i < 19; ++i) {
    EXPECT_EQ(r.readRaw(100, counts), Status::Ok);
  }
  EXPECT_EQ(r.readRaw(0x7FFFFF, counts), Status::Invalid);
  EXPECT_EQ(r.lc.selfTest(), Status::Invalid);
  EXPECT_EQ(r.readRaw(100, counts), Status::Ok);
  EXPECT_EQ(r.lc.selfTest(), Status::Ok);  // a later test starts afresh
}

}  // namespace
