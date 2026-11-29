#!/bin/sh
# Builds the robot firmware with Arduino CLI and signs the image for updates
# over Wi-Fi. tools/update.sh builds and installs in one step. Extra
# arguments go to `arduino-cli compile`.
# The files land in firmware/build:
#   safecracker.ino.bin     for the first install and any install over USB
#   safecracker.signed.bin  for an update over Wi-Fi (needs the update key)
# The firmware version is the `git describe` string at build time (F18): the
# commit the firmware was built from, plus "-dirty" when the checkout had
# uncommitted changes. Tags are left out (--exclude), so the text is the
# abbreviated commit name: 7 characters now, more as the repository grows
# ("the length of the abbreviation scales as the repository grows",
# git-describe(1)). `hello` keeps boot_n within its 256 bytes with up to 9,
# 15 with "-dirty" (protocol_test.cpp, test
# HelloLeavesTheStartCountOutWhereItWouldNotFit). Without --exclude, the
# first annotated tag would make it "v0.1.0-12-g62ab299-dirty" and push
# boot_n out of `hello`, which the dashboard uses to tell a restart from a
# reconnect. The dashboard names its own code with the same command.
set -eu
cd "$(dirname "$0")/.."
version=$(git describe --always --dirty --exclude='*')
printf '// Written by tools/build.sh. Not in version control.\n#define SAFECRACKER_FW_VERSION "%s"\n' \
  "$version" > safecracker/fw_version.h

# The public half of the update key goes into the firmware. The first build
# on a computer makes the key. On a computer without a credential store
# there is no key, and the firmware is built to take no update over Wi-Fi.
# Exit code 3 means "no key"; anything else that is not 0 stops the build.
have_key=1
python3 tools/update_key.py ensure || [ $? -eq 3 ] || exit 1
python3 tools/update_key.py header safecracker/update_public_key.h || {
  [ $? -eq 3 ] || exit 1
  have_key=0
}

# update_sign.h switches on the signature check of the Arduino core's update
# library; the file says why it is put in front of every source this way.
arduino-cli compile --profile nano_esp32 --warnings all --output-dir build \
  --build-property "compiler.cpp.extra_flags=-include $PWD/safecracker/update_sign.h" \
  "$@" safecracker
rm -f build/safecracker.signed.bin
if [ "$have_key" = 1 ]; then
  # The signature check must be inside the image, in the update library and
  # in the code that receives the image. The linker's map lists what it
  # kept after the line "Linker script and memory map".
  for symbol in UpdateClass16installSignature ArduinoOTAClass12setSignature \
      UpdaterECDSAVerifier6verify; do
    awk '/^Linker script and memory map/{keep=1} /^Cross Reference Table/{keep=0} keep' \
        build/safecracker.ino.map | grep -q "$symbol" || {
      echo "build.sh: the signature check is missing from the image ($symbol)" >&2
      rm -f build/safecracker.ino.bin
      exit 1
    }
  done
  python3 tools/update_key.py sign build/safecracker.ino.bin build/safecracker.signed.bin
fi
echo "Built firmware version $version"
