#include "safecracker/crc32.h"

namespace safecracker {

namespace {

// Table for the byte-at-a-time CRC, built at compile time from the
// reflected polynomial 0xEDB88320.
struct CrcTable {
  uint32_t v[256];
};
constexpr CrcTable makeCrcTable() {
  CrcTable t{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) {
      c = (c & 1u) != 0 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    t.v[i] = c;
  }
  return t;
}
constexpr CrcTable kCrcTable = makeCrcTable();

}  // namespace

uint32_t crc32Update(uint32_t state, const uint8_t* data, size_t len) {
  uint32_t c = state;
  for (size_t i = 0; i < len; ++i) {
    c = kCrcTable.v[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  }
  return c;
}

uint32_t crc32(const uint8_t* data, size_t len) {
  return crc32Final(crc32Update(kCrc32Start, data, len));
}

}  // namespace safecracker
