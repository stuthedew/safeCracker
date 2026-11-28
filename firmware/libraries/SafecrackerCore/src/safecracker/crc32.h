// CRC-32/ISO-HDLC: the CRC of zlib, Ethernet and littlefs. Polynomial
// 0x04C11DB7 reflected (0xEDB88320), initial value and final XOR
// 0xFFFFFFFF, the table of littlefs's lfs_util.c. The CRC of the nine bytes
// "123456789" is 0xCBF43926, which Python's zlib.crc32 also gives. The
// sources and the reasons for this CRC are in docs/firmware/sample-log.md,
// "Decisions". One CRC serves the whole firmware: the checkpoint and the
// sample ring (docs/firmware/run-storage.md).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace safecracker {

// CRC of `len` bytes.
uint32_t crc32(const uint8_t* data, size_t len);

// The same CRC in pieces: start with kCrc32Start, feed each piece to
// crc32Update, and finish with crc32Final. crc32(d, n) equals
// crc32Final(crc32Update(kCrc32Start, d, n)).
constexpr uint32_t kCrc32Start = 0xFFFFFFFFu;
uint32_t crc32Update(uint32_t state, const uint8_t* data, size_t len);
constexpr uint32_t crc32Final(uint32_t state) { return state ^ 0xFFFFFFFFu; }

}  // namespace safecracker
