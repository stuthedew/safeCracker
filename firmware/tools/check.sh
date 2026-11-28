#!/bin/sh
# Runs every host-side check on the Core. No robot is needed.
#   1. Formatting: Google C++ style, by clang-format.
#   2. Build with all warnings as errors, then the unit tests and the
#      simulator test.
#   3. Static analysis: clang-tidy, findings as errors.
#   4. Assertion report. It is printed and never fails the check
#      (docs/firmware-architecture.md, "Assertions").
# Extra arguments go to ctest, for example:  tools/check.sh -R sil_protocol
set -eu
cd "$(dirname "$0")/.."

echo "== 1/4 formatting"
find libraries/SafecrackerCore libraries/SafecrackerDevices host/sim host/tests \
  safecracker \
  \( -name '*.h' -o -name '*.cpp' -o -name '*.ino' \) ! -name fw_version.h \
  ! -name update_public_key.h ! -name build_opt.h ! -path 'safecracker/build/*' \
  -exec clang-format --dry-run --Werror {} +

echo "== 2/4 build and tests"
cmake -S host -B host/build > /dev/null
cmake --build host/build --parallel
ctest --test-dir host/build --output-on-failure "$@"

echo "== 3/4 static analysis"
cmake -S host -B host/build-tidy -DSAFECRACKER_CLANG_TIDY=ON > /dev/null
cmake --build host/build-tidy --parallel

echo "== 4/4 assertion report"
python3 tools/assert_density.py host/build | tail -n 2

echo "All checks passed"
