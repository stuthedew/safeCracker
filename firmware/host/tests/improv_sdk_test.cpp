// The vendored Improv Wi-Fi SDK (libraries/Improv) where this project has
// patched it. Its README lists the patches.
#include <gtest/gtest.h>
#include <improv.h>
#include <stdint.h>

#include <vector>

namespace {

// One RPC command frame as the Improv Bluetooth LE service sends it
// (https://www.improv-wifi.com/ble/): command, data length, data, then a
// checksum byte that is the low byte of the sum of all bytes before it.
std::vector<uint8_t> frame(uint8_t command, uint8_t data_length) {
  std::vector<uint8_t> out{command, data_length};
  out.resize(2U + data_length, 'a');
  uint32_t sum = 0;
  for (const uint8_t b : out) sum += b;
  out.push_back(static_cast<uint8_t>(sum));
  return out;
}

}  // namespace

TEST(ImprovSdk, ChecksumsAShortFrame) {
  EXPECT_EQ(
      improv::parse_improv_data(frame(improv::GET_DEVICE_INFO, 0)).command,
      improv::GET_DEVICE_INFO);
  std::vector<uint8_t> bad = frame(improv::GET_DEVICE_INFO, 0);
  bad.back() ^= 1U;
  EXPECT_EQ(improv::parse_improv_data(bad).command, improv::BAD_CHECKSUM);
}

// A frame of 257 or 258 bytes has 256 or 257 bytes before its checksum. The
// unpatched SDK counted them with an 8-bit counter, which wraps from 255 to
// 0 and never reaches 256, so these calls never returned (CodeQL
// cpp/comparison-with-wider-type, CWE-190).
TEST(ImprovSdk, ChecksumsTheLongestFrames) {
  for (const uint8_t data_length : {uint8_t{254}, uint8_t{255}}) {
    const std::vector<uint8_t> f = frame(improv::GET_DEVICE_INFO, data_length);
    EXPECT_EQ(f.size(), 3U + data_length);
    EXPECT_EQ(improv::parse_improv_data(f).command, improv::GET_DEVICE_INFO);
  }
}
