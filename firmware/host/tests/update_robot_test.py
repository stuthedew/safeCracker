#!/usr/bin/env python3
"""Tests of tools/update_robot.py, the program that installs a build.

The network, the uploader and the clock are replaced, so no robot is needed.
The lookup by DNS-SD, the upload and the USB install themselves are on the
list of on-target checks in firmware/README.md.
"""

import contextlib
import importlib.util
import io
import pathlib
import tempfile
import unittest
from unittest import mock

TOOL = pathlib.Path(__file__).resolve().parents[2] / "tools" / "update_robot.py"
spec = importlib.util.spec_from_file_location("update_robot", TOOL)
update_robot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(update_robot)

KEY = "cd52158354339fbe"
OLD, NEW = "v1-3-g1111111", "v1-4-g2222222"


def robot(fw=OLD, key=KEY, update="none"):
    return {"address": "192.168.1.23", "fw": fw, "key": key, "update": update}


class Bench:
    """A robot as the program sees it: a list of answers to each lookup."""

    def __init__(self, answers, takes=True):
        self.answers = list(answers)
        self.takes = takes
        self.sent = []
        self.lines = []
        self.now = 0.0

    def find(self):
        return self.answers.pop(0) if len(self.answers) > 1 else self.answers[0]

    def send(self, address, image):
        self.sent.append((address, image))
        return self.takes

    def sleep(self, seconds):
        self.now += seconds

    def run(self, version=NEW, key=KEY, **options):
        update = update_robot.Update(find=self.find, send=self.send,
                                     sleep=self.sleep, clock=lambda: self.now,
                                     say=self.lines.append)
        return update.run(version, key, "image.bin", **options)

    def said(self, text):
        return any(text in line for line in self.lines)


class OverWifi(unittest.TestCase):

    def test_installs_and_waits_for_the_confirmation(self):
        bench = Bench([robot(), None, robot(NEW, update="pending"),
                       robot(NEW, update="confirmed")])
        self.assertEqual(bench.run(), update_robot.EXIT_OK)
        self.assertEqual(bench.sent, [("192.168.1.23", "image.bin")])
        self.assertTrue(bench.said(f"The robot runs {NEW}."))

    def test_a_robot_that_is_not_found(self):
        bench = Bench([None])
        self.assertEqual(bench.run(), update_robot.EXIT_NOT_FOUND)
        self.assertEqual(bench.sent, [])
        self.assertTrue(bench.said("--usb"))

    def test_a_robot_without_a_key_or_with_another_key_needs_usb(self):
        for key in (None, "0000000000000000"):
            bench = Bench([robot(key=key)])
            self.assertEqual(bench.run(), update_robot.EXIT_NEEDS_USB, key)
            self.assertEqual(bench.sent, [])
            self.assertTrue(bench.said("--usb"))

    def test_the_same_version_is_not_sent_again(self):
        bench = Bench([robot(NEW, update="confirmed")])
        self.assertEqual(bench.run(), update_robot.EXIT_OK)
        self.assertEqual(bench.sent, [])
        self.assertTrue(bench.said("already runs"))

    def test_force_and_an_uncommitted_build_are_sent(self):
        bench = Bench([robot(NEW, update="confirmed")])
        self.assertEqual(bench.run(force=True), update_robot.EXIT_OK)
        self.assertEqual(len(bench.sent), 1)
        dirty = NEW + "-dirty"
        bench = Bench([robot(dirty), robot(dirty, update="confirmed")])
        self.assertEqual(bench.run(version=dirty), update_robot.EXIT_OK)
        self.assertEqual(len(bench.sent), 1)

    def test_a_robot_still_confirming_is_left_alone(self):
        bench = Bench([robot(update="pending")])
        self.assertEqual(bench.run(), update_robot.EXIT_NOT_TAKEN)
        self.assertEqual(bench.sent, [])

    def test_a_refused_upload(self):
        bench = Bench([robot()], takes=False)
        self.assertEqual(bench.run(), update_robot.EXIT_NOT_TAKEN)
        self.assertTrue(bench.said("Idle, Stopped and Aborted"))
        self.assertTrue(bench.said("unchanged"))

    def test_a_rollback_is_reported_with_the_version_that_runs(self):
        bench = Bench([robot(), None, robot(NEW, update="pending"),
                       robot(OLD, update="rolled_back")])
        self.assertEqual(bench.run(), update_robot.EXIT_NOT_CONFIRMED)
        self.assertTrue(bench.said(f"went back to {OLD}"))

    def test_a_robot_that_does_not_come_back(self):
        bench = Bench([robot(), None])
        self.assertEqual(bench.run(), update_robot.EXIT_NOT_CONFIRMED)
        self.assertGreaterEqual(bench.now, update_robot.CONFIRM_S)
        self.assertTrue(bench.said(f"returns to {OLD}"))

    def test_a_given_address_without_discovery(self):
        bench = Bench([None])
        self.assertEqual(bench.run(host="10.0.0.7"), update_robot.EXIT_OK)
        self.assertEqual(bench.sent, [("10.0.0.7", "image.bin")])
        self.assertTrue(bench.said("dashboard shows the version"))


class OverUsbByItself(unittest.TestCase):
    """main() with the build, the network and Arduino CLI replaced."""

    def run_main(self, key, wifi_exit, port):
        installs = []

        def install(used_port):
            installs.append(used_port)
            return 0

        signed = mock.Mock()
        signed.exists.return_value = key is not None
        text = io.StringIO()
        with mock.patch.object(update_robot, "built_firmware",
                               return_value=(NEW, key)), \
             mock.patch.object(update_robot, "SIGNED_IMAGE", signed), \
             mock.patch.object(update_robot.Update, "run",
                               return_value=wifi_exit), \
             mock.patch.object(update_robot, "usb_port", return_value=port), \
             mock.patch.object(update_robot, "install_over_usb", install), \
             contextlib.redirect_stdout(text):
            code = update_robot.main([])
        return code, installs, text.getvalue()

    def test_no_key_on_this_computer_installs_over_the_cable(self):
        code, installs, text = self.run_main(None, None, "/dev/ttyACM0")
        self.assertEqual(code, update_robot.EXIT_OK)
        self.assertEqual(installs, ["/dev/ttyACM0"])
        self.assertIn("takes no update over Wi-Fi", text)

    def test_no_key_and_no_cable(self):
        code, installs, text = self.run_main(None, None, None)
        self.assertEqual(code, update_robot.EXIT_NO_KEY)
        self.assertEqual(installs, [])
        self.assertIn("--usb", text)

    def test_a_robot_that_is_not_found_or_needs_usb(self):
        for wifi_exit in (update_robot.EXIT_NOT_FOUND,
                          update_robot.EXIT_NEEDS_USB):
            code, installs, _ = self.run_main(KEY, wifi_exit, "COM3")
            self.assertEqual(code, update_robot.EXIT_OK, wifi_exit)
            self.assertEqual(installs, ["COM3"])
            code, installs, _ = self.run_main(KEY, wifi_exit, None)
            self.assertEqual(code, wifi_exit)
            self.assertEqual(installs, [])

    def test_other_results_do_not_fall_back(self):
        for wifi_exit in (update_robot.EXIT_OK, update_robot.EXIT_NOT_TAKEN,
                          update_robot.EXIT_NOT_CONFIRMED):
            code, installs, _ = self.run_main(KEY, wifi_exit, "COM3")
            self.assertEqual(code, wifi_exit)
            self.assertEqual(installs, [])


class BuiltFirmware(unittest.TestCase):

    def test_reads_what_the_build_wrote(self):
        with tempfile.TemporaryDirectory() as folder:
            header = pathlib.Path(folder, "h.h")
            header.write_text('// note\n#define SAFECRACKER_FW_VERSION "abc"\n'
                              "#define SAFECRACKER_UPDATE_KEY 1\n"
                              f'#define SAFECRACKER_UPDATE_KEY_ID "{KEY}"\n',
                              encoding="ascii")
            self.assertEqual(
                update_robot.define(header, "SAFECRACKER_FW_VERSION"), "abc")
            self.assertEqual(
                update_robot.define(header, "SAFECRACKER_UPDATE_KEY_ID"), KEY)
            self.assertIsNone(update_robot.define(header, "MISSING"))
            self.assertIsNone(
                update_robot.define(pathlib.Path(folder, "none.h"), "X"))


if __name__ == "__main__":
    unittest.main()
