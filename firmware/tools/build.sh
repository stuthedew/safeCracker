#!/bin/sh
# Builds the robot firmware with Arduino CLI. Extra arguments go to
# `arduino-cli compile`, for example:  tools/build.sh --upload -p /dev/ttyACM0
# The firmware version is the `git describe` string at build time (F18).
set -eu
cd "$(dirname "$0")/.."
version=$(git describe --always --dirty)
printf '// Written by tools/build.sh. Not in version control.\n#define SAFECRACKER_FW_VERSION "%s"\n' \
  "$version" > safecracker/fw_version.h
arduino-cli compile --profile nano_esp32 --warnings all "$@" safecracker
echo "Built firmware version $version"
