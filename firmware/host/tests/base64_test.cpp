// Base 64 (safecracker/base64.h) against the test vectors of RFC 4648,
// section 10.
#include "safecracker/base64.h"

#include <gtest/gtest.h>
#include <stdint.h>
#include <string.h>

#include <string>

using safecracker::base64Encode;
using safecracker::base64Length;

namespace {

std::string encoded(const char* text) {
  char out[64];
  const size_t n = base64Encode(reinterpret_cast<const uint8_t*>(text),
                                strlen(text), out, sizeof out);
  EXPECT_EQ(n, strlen(out));
  EXPECT_EQ(n, base64Length(strlen(text)));
  return out;
}

}  // namespace

TEST(Base64, TheTestVectorsOfRfc4648) {
  EXPECT_EQ(encoded(""), "");
  EXPECT_EQ(encoded("f"), "Zg==");
  EXPECT_EQ(encoded("fo"), "Zm8=");
  EXPECT_EQ(encoded("foo"), "Zm9v");
  EXPECT_EQ(encoded("foob"), "Zm9vYg==");
  EXPECT_EQ(encoded("fooba"), "Zm9vYmE=");
  EXPECT_EQ(encoded("foobar"), "Zm9vYmFy");
}

TEST(Base64, EveryByteValueUsesTheAlphabetsLastCharacters) {
  const uint8_t in[] = {0xFB, 0xFF, 0xBF, 0x00, 0x10, 0x83};
  char out[16];
  ASSERT_EQ(base64Encode(in, sizeof in, out, sizeof out), 8u);
  EXPECT_STREQ(out, "+/+/ABCD");
}

TEST(Base64, ABufferTooSmallGetsNothing) {
  const uint8_t in[] = {1, 2, 3};
  char out[4] = {'x', 'x', 'x', 'x'};
  EXPECT_EQ(base64Encode(in, sizeof in, out, sizeof out), 0u);
  EXPECT_EQ(out[0], '\0');
  char fits[5];
  EXPECT_EQ(base64Encode(in, sizeof in, fits, sizeof fits), 4u);
  EXPECT_STREQ(fits, "AQID");
}
