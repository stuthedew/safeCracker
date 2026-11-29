#!/usr/bin/env python3
"""Installs the firmware that tools/build.sh built onto the robot.

tools/update.sh runs the build and then this program, so one command builds
and installs, as `esphome run`, `pio run -t upload`, `make flash` and
`arduino-cli compile --upload` do for their boards
(docs/firmware-architecture.md, "How an update is started").

Over Wi-Fi (the default):
  1. Finds the robot by its DNS-SD service, `_safecracker._tcp`. With
     several robots on the network, `--name <host name>` picks one. The TXT
     record carries the firmware version (`fw`), the fingerprint of the
     robot's update key (`key`) and the result of its last update (`update`).
  2. Stops with the reason if the robot has no key or another key than this
     computer's, and says so if the robot already runs this version.
  3. Sends the signed image with the Arduino core's own uploader, espota.py.
  4. Waits until the robot is back with the new version and has confirmed it.

It never sends `hello`, so it does not take the protocol link away from the
dashboard. The robot takes an update only in Idle, Stopped and Aborted,
where its motor driver is disabled.

Over USB: `arduino-cli upload`. Used with `--usb`, and by itself while a
Nano ESP32 is on the cable and the robot is not on the network, needs this
computer's key, or this computer has no key. The first install goes this
way. After a USB install that was stopped part-way, restart the robot before
the next one: the core's USB code carries on from the stopped transfer
(dfu_callbacks.cpp, tud_dfu_abort_cb).

With --table: over USB with the board in its download mode, through the
Esptool programmer. This also writes the bootloader, the partition table and
the recovery firmware, which a normal USB install leaves alone. It is needed
once, for the encrypted Wi-Fi partition (firmware/README.md, "Wi-Fi password
storage"). Arduino's steps: "Connect a jumper cable between the GND and B1
pins", press RST while they are shorted, remove the jumper, and press RST
after the upload ("Reset the Arduino bootloader on the Nano ESP32").

Exit codes:
  0  installed and confirmed, or the robot already runs this version
  1  the upload failed, or a tool is missing
  3  this computer has no update key and no Nano ESP32 is on USB
  4  the robot was not found on the network
  5  the robot needs one install over USB (no key, or another key)
  6  the robot did not take the update (not in Idle, Stopped or Aborted,
     or busy)
  7  the new firmware was not confirmed; the robot runs the previous one
  8  several robots are on the network and none was named with --name
  9  --table, and no board in download mode is on USB

Needs: pip install zeroconf, and Arduino CLI on the PATH.
"""

import argparse
import functools
import importlib.util
import json
import pathlib
import random
import re
import subprocess
import sys
import time

FIRMWARE = pathlib.Path(__file__).resolve().parents[1]
SKETCH = FIRMWARE / "safecracker"
SIGNED_IMAGE = FIRMWARE / "build" / "safecracker.signed.bin"
PROFILE = "nano_esp32"

SERVICE_TYPE = "_safecracker._tcp.local."
UPDATE_PORT = 3232  # ArduinoOTA's default port on the ESP32
NANO_ESP32_USB = ("0x2341", "0x0070")  # vid, pid (boards.txt, nano_nora)
# An ESP32-S3 in download mode shows its own USB port: boards.txt,
# esp32_family, "Generic definition to be used for USB discovery of
# CDC/JTAG".
DOWNLOAD_MODE_USB = ("0x303a", "0x1001")

FIND_S = 6  # one DNS-SD lookup
# After the first robot answers a browse, the time allowed for another one.
# Every responder answers a query within "20-120 ms" (RFC 6762, section 6),
# and a browser's second query comes "at least one second" after its first
# (section 5.2), so one second covers a robot that missed the first query.
SETTLE_S = 1.0
# A new firmware confirms itself within 60 s or the previous one returns
# (design, "Update sequence"). The restart and the second restart of a
# rollback come on top.
CONFIRM_S = 120
POLL_S = 2

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_NO_KEY = 3
EXIT_NOT_FOUND = 4
EXIT_NEEDS_USB = 5
EXIT_NOT_TAKEN = 6
EXIT_NOT_CONFIRMED = 7
EXIT_SEVERAL = 8
EXIT_NO_DOWNLOAD_MODE = 9

USB_HINT = "With the USB cable connected: firmware/tools/update.sh --usb"
DOWNLOAD_MODE_STEPS = (
    "No board in download mode is on USB. To put it there: connect a jumper "
    "between GND and B1, press the RST button, then remove the jumper. The "
    "LED turns purple or yellow. Then run the command again.")


def define(header, name):
    """The value of `#define name "value"` or `#define name value`."""
    try:
        text = pathlib.Path(header).read_text(encoding="ascii")
    except OSError:
        return None
    found = re.search(rf'^#define {name} "?([^"\n]*)"?$', text, re.MULTILINE)
    return found.group(1) if found else None


def built_firmware():
    """What tools/build.sh built: (version, key id or None)."""
    version = define(SKETCH / "fw_version.h", "SAFECRACKER_FW_VERSION")
    key = define(SKETCH / "update_public_key.h", "SAFECRACKER_UPDATE_KEY_ID")
    return version, key


def browse(responder, timeout_s, clock=time.monotonic, sleep=time.sleep):
    """The instance names of the robots that answer a browse of the service
    type. Stops SETTLE_S after the first answer."""
    import zeroconf as zc  # pylint: disable=import-outside-toplevel
    found = []

    # The package calls a handler with these four keyword arguments.
    def on_change(zeroconf, service_type, name, state_change):  # pylint: disable=unused-argument
        if state_change is zc.ServiceStateChange.Added and name not in found:
            found.append(name)

    browser = zc.ServiceBrowser(responder, SERVICE_TYPE, handlers=[on_change])
    end = clock() + timeout_s
    first = None
    while clock() < end:
        if found and first is None:
            first = clock()
        if first is not None and clock() - first >= SETTLE_S:
            break
        sleep(0.05)
    browser.cancel()
    return sorted(found)


def choose(instances, name):
    """The instance to ask, None when there is none, or the exit that tells
    the user to name one of several. A robot's service instance name is its
    host name (firmware/README.md, "Links and Wi-Fi")."""
    if name is not None:
        return f"{name}.{SERVICE_TYPE}"
    if len(instances) > 1:
        names = ", ".join(i[:-len(SERVICE_TYPE) - 1] for i in instances)
        print(f"Several robots are on the network: {names}. Name one with "
              "--name <host name>.")
        sys.exit(EXIT_SEVERAL)
    return instances[0] if instances else None


def find_robot(timeout_s=FIND_S, name=None):
    """The robot's DNS-SD record as a dict, or None.

    With `name`, the robot of that host name. Without it, the one robot that
    answers a browse of the service type. A new Zeroconf instance each time,
    so that the answer comes from the robot as it is now and not from a
    cache.
    """
    try:
        import zeroconf  # pylint: disable=import-outside-toplevel
    except ImportError:
        sys.exit("update_robot: the `zeroconf` package is missing. "
                 "Install it with: pip install zeroconf")
    responder = zeroconf.Zeroconf()
    try:
        instance = choose([] if name else browse(responder, timeout_s), name)
        info = None
        if instance is not None:
            info = responder.get_service_info(SERVICE_TYPE, instance,
                                              timeout=int(timeout_s * 1000))
    finally:
        responder.close()
    if info is None or not info.parsed_addresses():
        return None
    text = info.decoded_properties
    return {"address": info.parsed_addresses()[0],
            "fw": text.get("fw"), "key": text.get("key"),
            "update": text.get("update")}


def platform_path():
    """Where Arduino CLI keeps the core this sketch is built with."""
    try:
        shown = subprocess.run(
            ["arduino-cli", "compile", "--profile", PROFILE,
             "--show-properties", str(SKETCH)],
            capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"update_robot: Arduino CLI did not answer ({error})")
    found = re.search(r"^runtime\.platform\.path=(.*)$", shown, re.MULTILINE)
    if not found:
        sys.exit("update_robot: Arduino CLI did not name the core's folder")
    return pathlib.Path(found.group(1))


def send_image(address, image):
    """Sends the image with the core's uploader. True if the robot took it.

    The robot answers the uploader only after it has checked the signature
    and made the image the one that starts next (ArduinoOTA.cpp).
    """
    tool = platform_path() / "tools" / "espota.py"
    spec = importlib.util.spec_from_file_location("espota", tool)
    espota = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(espota)
    espota.PROGRESS = True
    # Seconds to wait for the answer to each of the uploader's 10
    # invitations. A robot that listens answers within one pass of its main
    # loop, so a robot in another state is reported after 10 s.
    espota.TIMEOUT = 1
    result = espota.serve(address, "0.0.0.0", UPDATE_PORT,
                          random.randint(10000, 60000), None, False,
                          str(image))
    return result == 0


def usb_port(ids=NANO_ESP32_USB):
    """The serial port of a Nano ESP32 on USB, or None. `ids` is the USB
    vendor and product id to look for."""
    try:
        listed = subprocess.run(
            ["arduino-cli", "board", "list", "--format", "json"],
            capture_output=True, text=True, check=True).stdout
        ports = json.loads(listed).get("detected_ports", [])
    except (OSError, subprocess.CalledProcessError, ValueError):
        return None
    for entry in ports:
        port = entry.get("port", {})
        found = port.get("properties", {})
        if (found.get("vid", "").lower(), found.get("pid", "").lower()) == ids:
            return port.get("address")
    return None


def install_over_usb(port, programmer=False):
    command = ["arduino-cli", "upload", "--profile", PROFILE, "--input-dir",
               str(FIRMWARE / "build")]
    if programmer:
        command += ["-P", "esptool"]
    if port:
        command += ["-p", port]
    try:
        return subprocess.run(command + [str(SKETCH)], check=False).returncode
    except OSError as error:
        sys.exit(f"update_robot: Arduino CLI did not start ({error})")


def usb(version, port):
    if install_over_usb(port) != 0:
        print("The install over USB failed. The robot's firmware is "
              "unchanged.")
        return EXIT_FAILED
    print(f"Installed {version} over USB. The robot restarts.")
    return EXIT_OK


def table(version):
    """The install that also writes the partition table."""
    port = usb_port(DOWNLOAD_MODE_USB)
    if port is None:
        print(DOWNLOAD_MODE_STEPS)
        return EXIT_NO_DOWNLOAD_MODE
    print(f"Installing {version} with the partition table, on {port}.")
    if install_over_usb(port, programmer=True) != 0:
        print("The install failed. Put the board in download mode again and "
              "run the command again.")
        return EXIT_FAILED
    print(f"Installed {version} with the partition table. Press the RST "
          "button: the robot starts and sets up its encrypted Wi-Fi store.")
    return EXIT_OK


class Update:
    """One update over Wi-Fi. The network and the clock are passed in, so
    that the tests run without a robot."""

    def __init__(self, find=find_robot, send=send_image, sleep=time.sleep,
                 clock=time.monotonic, say=print):
        self.find, self.send, self.sleep = find, send, sleep
        self.clock, self.say = clock, say

    def check(self, robot, version, key, force):
        """The exit code that ends the update before it starts, or None."""
        if robot["key"] is None:
            self.say("The robot's firmware has no update key, so it takes "
                     f"no update over Wi-Fi. {USB_HINT}")
            return EXIT_NEEDS_USB
        if robot["key"] != key:
            self.say(f"The robot trusts another update key ({robot['key']}) "
                     f"than this computer's ({key}). {USB_HINT}")
            return EXIT_NEEDS_USB
        if robot["update"] == "pending":
            self.say("The robot is still confirming its last update. Try "
                     "again in a minute.")
            return EXIT_NOT_TAKEN
        if robot["fw"] == version and "dirty" not in version and not force:
            self.say(f"The robot already runs {version}.")
            return EXIT_OK
        return None

    def confirm(self, version, before):
        """Waits for the restarted robot. Returns the exit code."""
        self.sleep(POLL_S)  # the restart has begun; old answers have ended
        end = self.clock() + CONFIRM_S
        seen = None
        while self.clock() < end:
            robot = self.find()
            if robot is not None:
                seen = robot
                if robot["update"] == "rolled_back":
                    self.say("The new firmware did not confirm itself. The "
                             f"robot went back to {robot['fw']}.")
                    return EXIT_NOT_CONFIRMED
                if robot["fw"] == version and robot["update"] == "confirmed":
                    self.say(f"The robot runs {version}.")
                    return EXIT_OK
            self.sleep(POLL_S)
        if seen is None:
            self.say(f"The robot took {version} but has not come back on "
                     "Wi-Fi. Without Wi-Fi the new firmware is not confirmed "
                     f"and the robot returns to {before} by itself.")
        else:
            self.say(f"The robot is back with {seen['fw']}, update result "
                     f"`{seen['update']}`, and did not confirm {version}.")
        return EXIT_NOT_CONFIRMED

    def run(self, version, key, image, host=None, force=False):
        self.say("Looking for the robot on the network.")
        robot = self.find()
        if robot is None and host is None:
            self.say("The robot was not found on the network. Check that it "
                     f"is powered and on Wi-Fi. {USB_HINT}")
            return EXIT_NOT_FOUND
        if robot is None:
            # The address was given, and discovery does not work from this
            # computer: the robot's own checks still apply.
            self.say(f"Discovery does not see the robot. Sending {version} "
                     f"to {host}.")
        else:
            ended = self.check(robot, version, key, force)
            if ended is not None:
                return ended
            self.say(f"Robot at {host or robot['address']} runs "
                     f"{robot['fw']}. Sending {version}.")
        if not self.send(host or robot["address"], image):
            self.say("The robot did not take the update. It takes one only "
                     "in Idle, Stopped and Aborted, and only an image signed "
                     "with its update key. Its firmware is unchanged.")
            return EXIT_NOT_TAKEN
        self.say("Sent. The robot restarts and checks the new firmware.")
        if robot is None:
            self.say("The dashboard shows the version once the robot is "
                     "back.")
            return EXIT_OK
        return self.confirm(version, robot["fw"])


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Installs the built firmware onto the robot.")
    parser.add_argument("--usb", action="store_true",
                        help="install over the USB cable")
    parser.add_argument("--table", action="store_true",
                        help="install over USB with the board in download "
                        "mode, writing the partition table too")
    parser.add_argument("--host", help="the robot's address, if it is known")
    parser.add_argument("--name", help="the robot's host name, when several "
                        "robots are on the network")
    parser.add_argument("--force", action="store_true",
                        help="send even if the robot runs this version")
    args = parser.parse_args(argv)

    version, key = built_firmware()
    if version is None:
        sys.exit("update_robot: nothing is built yet. Run tools/update.sh")
    if args.table:
        return table(version)
    if args.usb:
        print(f"Installing {version} over USB.")
        return usb(version, usb_port())
    if key is None or not SIGNED_IMAGE.exists():
        print("This computer has no update key, so the build cannot go over "
              "Wi-Fi, and a robot with this build takes no update over "
              "Wi-Fi.")
        code = EXIT_NO_KEY
    else:
        find = functools.partial(find_robot, name=args.name)
        code = Update(find=find).run(version, key, SIGNED_IMAGE, args.host,
                                     args.force)
    if code in (EXIT_NO_KEY, EXIT_NOT_FOUND, EXIT_NEEDS_USB):
        port = usb_port()
        if port is not None:
            print(f"A Nano ESP32 is on USB ({port}). Installing {version} "
                  "over USB instead.")
            return usb(version, port)
        if code == EXIT_NO_KEY:
            print(USB_HINT)
    return code


if __name__ == "__main__":
    sys.exit(main())
