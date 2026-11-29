// Base 64 as RFC 4648, section 4, defines it: "A 65-character subset of
// US-ASCII is used, enabling 6 bits to be represented per printable
// character", with the padding character "=" and no line feeds
// ("Implementations MUST NOT add line feeds to base-encoded data", 3.1).
// The protocol carries a run file's bytes this way (`run_data`), as
// protobuf's JSON form carries bytes: "JSON value will be the data encoded
// as a string using standard base64 encoding with paddings"
// (https://protobuf.dev/programming-guides/json/).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace safecracker {

// The characters `n` bytes take, without the zero byte at the end.
constexpr size_t base64Length(size_t n) { return (n + 2) / 3 * 4; }

// Writes `n` bytes as base 64 text with a zero byte at its end. Returns the
// number of characters, or 0 when `outSize` is less than base64Length(n) + 1
// (and for n = 0, whose text is empty).
size_t base64Encode(const uint8_t* in, size_t n, char* out, size_t outSize);

}  // namespace safecracker
