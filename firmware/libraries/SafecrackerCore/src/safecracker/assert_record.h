// The place of a failed assertion, kept across the restart that follows it.
// "The file and line number the assert took place at" is what a developer
// needs first after a failure (Memfault, Using Asserts in Embedded Systems,
// https://interrupt.memfault.com/blog/asserts-in-embedded-systems).
//
// The Target layer keeps one AssertRecord in memory that a restart does not
// clear. After a power-on that memory holds anything at all, so a record is
// used only when its check value matches, and it is never asserted on.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace safecracker {

constexpr size_t kAssertFileMax = 31;   // characters kept of the file name
constexpr size_t kAssertPlaceMax = 44;  // "file:line" and its end, in bytes

struct AssertRecord {
  uint32_t check;  // sum over the other fields when the record is valid
  int32_t line;
  char file[kAssertFileMax + 1];
};

// Stores the file name without its folders, and the line. Called from
// assertFailed, so it asserts nothing itself.
void recordAssert(AssertRecord& record, const char* file, int line);

// Writes "file:line" to `out` and returns true when the record is valid.
bool assertPlace(const AssertRecord& record, char* out, size_t size);

// Makes the record invalid, so one failure is reported after one restart.
void clearAssert(AssertRecord& record);

}  // namespace safecracker
