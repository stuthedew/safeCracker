#include "safecracker/base64.h"

#include "safecracker/assert.h"

namespace safecracker {

namespace {

// RFC 4648, Table 1: The Base 64 Alphabet.
constexpr char kAlphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

}  // namespace

size_t base64Encode(const uint8_t* in, size_t n, char* out, size_t outSize) {
  SAFECRACKER_ASSERT(out != nullptr && outSize >= 1);
  SAFECRACKER_ASSERT(in != nullptr || n == 0);
  out[0] = '\0';
  const size_t chars = base64Length(n);
  if (chars + 1 > outSize) {
    return 0;
  }
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    // "the encoding process represents 24-bit groups of input bits as
    // output strings of 4 encoded characters" (RFC 4648, 4). A last group
    // of one or two bytes is filled with zero bits and padded with "=".
    const size_t left = n - i;
    const uint32_t b0 = in[i];
    const uint32_t b1 = left > 1 ? in[i + 1] : 0U;
    const uint32_t b2 = left > 2 ? in[i + 2] : 0U;
    const uint32_t group = (b0 << 16) | (b1 << 8) | b2;
    out[o] = kAlphabet[(group >> 18) & 0x3FU];
    out[o + 1] = kAlphabet[(group >> 12) & 0x3FU];
    out[o + 2] = left > 1 ? kAlphabet[(group >> 6) & 0x3FU] : '=';
    out[o + 3] = left > 2 ? kAlphabet[group & 0x3FU] : '=';
    o += 4;
  }
  SAFECRACKER_ASSERT(o == chars);
  out[o] = '\0';
  return o;
}

}  // namespace safecracker
