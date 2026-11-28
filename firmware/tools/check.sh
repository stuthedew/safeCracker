#!/bin/sh
# Runs every host-side check on the Core. No robot is needed.
#   1. Formatting: Google C++ style, by clang-format.
#   2. Build with all warnings as errors, then the unit tests and the
#      simulator test.
#   3. Static analysis: clang-tidy, findings as errors.
# Extra arguments go to ctest, for example:  tools/check.sh -R sil_protocol
set -eu
cd "$(dirname "$0")/.."

echo "== 1/3 formatting"
find libraries/SafecrackerCore host/sim host/tests safecracker \
  \( -name '*.h' -o -name '*.cpp' -o -name '*.ino' \) ! -name fw_version.h \
  -exec clang-format --dry-run --Werror {} +

echo "== 2/3 build and tests"
cmake -S host -B host/build > /dev/null
cmake --build host/build --parallel
ctest --test-dir host/build --output-on-failure "$@"

echo "== 3/3 static analysis"
cmake -S host -B host/build-tidy -DSAFECRACKER_CLANG_TIDY=ON > /dev/null
cmake --build host/build-tidy --parallel

echo "All checks passed"
