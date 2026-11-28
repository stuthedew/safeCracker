#!/bin/sh
# Runs every host-side check on the Core. No robot is needed.
#   1. Formatting: Google C++ style, by clang-format.
#   2. Build with all warnings as errors, then the unit tests and the
#      simulator test.
#   3. Static analysis: clang-tidy, findings as errors.
#   4. Assertion report. It is printed and never fails the check
#      (docs/firmware-architecture.md, "Assertions").
#   5. Coverage report of the device drivers, when gcov is installed: a
#      separate build in host/build-cov, the unit tests once more, then
#      tools/coverage.py. Printed, never fails the check
#      (docs/firmware/driver-review.md).
# Extra arguments go to ctest, for example:  tools/check.sh -R sil_protocol
set -eu
cd "$(dirname "$0")/.."

echo "== 1/5 formatting"
find libraries/SafecrackerCore libraries/SafecrackerDevices host/sim host/tests \
  safecracker \
  \( -name '*.h' -o -name '*.cpp' -o -name '*.ino' \) ! -name fw_version.h \
  ! -name update_public_key.h ! -name build_opt.h ! -path 'safecracker/build/*' \
  -exec clang-format --dry-run --Werror {} +

echo "== 2/5 build and tests"
cmake -S host -B host/build > /dev/null
cmake --build host/build --parallel
ctest --test-dir host/build --output-on-failure "$@"

echo "== 3/5 static analysis"
cmake -S host -B host/build-tidy -DSAFECRACKER_CLANG_TIDY=ON > /dev/null
cmake --build host/build-tidy --parallel

echo "== 4/5 assertion report"
python3 tools/assert_density.py host/build | tail -n 2

echo "== 5/5 coverage report"
if command -v gcov > /dev/null 2>&1; then
  {
    cmake -Wno-dev -S host -B host/build-cov -DSAFECRACKER_COVERAGE=ON \
      -DCMAKE_BUILD_TYPE=Debug > /dev/null &&
      cmake --build host/build-cov --parallel --target safecracker_tests \
        > /dev/null &&
      find host/build-cov -name '*.gcda' -delete &&
      mkdir -p host/build-cov/wire &&
      SAFECRACKER_WIRE_LOG_DIR="$PWD/host/build-cov/wire" \
        host/build-cov/safecracker_tests --gtest_brief=1 > /dev/null &&
      python3 tools/coverage.py host/build-cov
  } || echo "coverage report failed (not a check failure)"
else
  echo "gcov is not installed: no coverage report"
fi

echo "All checks passed"
