#!/bin/sh
# Builds the firmware and installs it on the robot, in one step:
#   firmware/tools/update.sh          over Wi-Fi; over USB if the robot is
#                                     not on the network and is on the cable
#   firmware/tools/update.sh --usb    over the USB cable
# tools/update_robot.py lists the other options and the exit codes.
set -eu
cd "$(dirname "$0")"
./build.sh
exec python3 update_robot.py "$@"
