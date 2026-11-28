#include "safecracker/assert_record.h"

#include <stdio.h>
#include <string.h>

namespace safecracker {

namespace {

constexpr uint32_t kSeed = 0x5AFEC0DEU;

// FNV-1a over the line and the file name. It tells a stored record from
// memory that was never written; it is not a defence against tampering.
uint32_t checkValue(const AssertRecord& record) {
  uint32_t hash = kSeed;
  const uint32_t line = static_cast<uint32_t>(record.line);
  for (uint32_t shift = 0; shift < 32; shift += 8) {
    hash = (hash ^ ((line >> shift) & 0xFFU)) * 16777619U;
  }
  for (size_t i = 0; i < sizeof(record.file); ++i) {
    hash = (hash ^ static_cast<uint8_t>(record.file[i])) * 16777619U;
  }
  return hash;
}

}  // namespace

void recordAssert(AssertRecord& record, const char* file, int line) {
  const char* name = file == nullptr ? "?" : file;
  for (const char* p = name; *p != '\0'; ++p) {
    if (*p == '/' || *p == '\\') {
      name = p + 1;
    }
  }
  (void)memset(record.file, 0, sizeof(record.file));
  (void)strncpy(record.file, name, kAssertFileMax);
  record.line = line;
  record.check = checkValue(record);
}

bool assertPlace(const AssertRecord& record, char* out, size_t size) {
  if (out == nullptr || size < kAssertPlaceMax) {
    return false;
  }
  out[0] = '\0';
  const bool ended = record.file[kAssertFileMax] == '\0';
  if (!ended || record.file[0] == '\0' || record.check != checkValue(record)) {
    return false;
  }
  (void)snprintf(out, size, "%s:%ld", record.file,
                 static_cast<long>(record.line));
  return true;
}

void clearAssert(AssertRecord& record) {
  (void)memset(&record, 0, sizeof(record));
}

}  // namespace safecracker
