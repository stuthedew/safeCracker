#!/usr/bin/env python3
"""Tests of tools/update_key.py, the tool that signs update images.

Every key here is a throwaway. Exit code 77 tells CTest the test was skipped
because the `cryptography` package is not installed.
"""

import contextlib
import datetime
import importlib.util
import io
import os
import pathlib
import re
import sys
import tempfile
import unittest

try:
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric import ec
except ImportError:
    print("skipped: the `cryptography` package is not installed")
    sys.exit(77)

TOOL = pathlib.Path(__file__).resolve().parents[2] / "tools" / "update_key.py"
spec = importlib.util.spec_from_file_location("update_key", TOOL)
update_key = importlib.util.module_from_spec(spec)
spec.loader.exec_module(update_key)

IMAGE = bytes(range(256)) * 40


def run(*argv):
    """Runs the tool. Returns (exit code, printed text)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            code = update_key.main(list(argv))
        except SystemExit as stop:
            if isinstance(stop.code, str):
                print(stop.code)
                code = 1
            else:
                code = stop.code
    return code, out.getvalue()


def key_from_header(text):
    """The public key a firmware built with this header would use."""
    array = text.split("kUpdatePublicKey[] = {", 1)[1].split("};", 1)[0]
    data = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-f]{2})",
                                                        array))
    assert data[-1] == 0  # mbed TLS wants the PEM text with its final 0
    return serialization.load_pem_public_key(data[:-1])


class WithTestKeyFile(unittest.TestCase):

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.path = pathlib.Path(self.dir.name)
        os.environ[update_key.TEST_KEY_ENV] = str(self.path / "test_key")
        self.addCleanup(os.environ.pop, update_key.TEST_KEY_ENV, None)
        (self.path / "image.bin").write_bytes(IMAGE)

    def file(self, name):
        return str(self.path / name)


class NoKey(WithTestKeyFile):

    def test_every_command_says_there_is_no_key(self):
        for argv in (["status"], ["sign", self.file("image.bin"),
                                  self.file("signed.bin")],
                     ["verify", self.file("image.bin")]):
            code, text = run(*argv)
            self.assertEqual(code, update_key.EXIT_NO_KEY, argv)
            self.assertIn("no update key", text.lower())
        self.assertFalse((self.path / "signed.bin").exists())

    def test_ensure_makes_the_key_once(self):
        code, text = run("ensure")
        self.assertEqual(code, 0)
        self.assertIn("New update key", text)
        before = (self.path / "test_key").read_text()
        self.assertEqual(run("ensure"), (0, ""))  # quiet when there is one
        self.assertEqual((self.path / "test_key").read_text(), before)

    def test_the_header_switches_updates_off(self):
        code, _ = run("header", self.file("key.h"))
        self.assertEqual(code, update_key.EXIT_NO_KEY)
        text = (self.path / "key.h").read_text()
        self.assertIn("#define SAFECRACKER_UPDATE_KEY 0", text)
        self.assertNotIn("kUpdatePublicKey", text)


class WithKey(WithTestKeyFile):

    def setUp(self):
        super().setUp()
        self.assertEqual(run("new")[0], 0)

    def test_the_key_is_ecdsa_p256(self):
        key, created = update_key.load_key(update_key.open_store())
        self.assertIsInstance(key.curve, ec.SECP256R1)
        self.assertEqual(created, datetime.date.today())

    def test_a_second_key_needs_replace(self):
        before = (self.path / "test_key").read_text()
        code, text = run("new")
        self.assertNotEqual(code, 0)
        self.assertIn("--replace", text)
        self.assertEqual((self.path / "test_key").read_text(), before)
        self.assertEqual(run("new", "--replace")[0], 0)
        self.assertNotEqual((self.path / "test_key").read_text(), before)

    def test_the_signed_image_has_the_cores_format(self):
        self.assertEqual(run("sign", self.file("image.bin"),
                             self.file("signed.bin"))[0], 0)
        signed = (self.path / "signed.bin").read_bytes()
        self.assertEqual(len(signed), len(IMAGE) + 512)
        self.assertEqual(signed[:len(IMAGE)], IMAGE)
        field = signed[len(IMAGE):]
        self.assertEqual(field[0], 0x30)  # a DER SEQUENCE
        self.assertFalse(any(field[2 + field[1]:]))  # zero padding
        self.assertEqual(run("verify", self.file("signed.bin"))[0], 0)

    def test_the_header_holds_the_key_that_signed(self):
        self.assertEqual(run("header", self.file("key.h"))[0], 0)
        text = (self.path / "key.h").read_text()
        self.assertIn("#define SAFECRACKER_UPDATE_KEY 1", text)
        self.assertIn("TEST KEY", text)
        key, _ = update_key.load_key(update_key.open_store())
        self.assertIn(f'KEY_ID "{update_key.key_id(key)}"', text)
        self.assertEqual(len(update_key.key_id(key)), 16)
        run("sign", self.file("image.bin"), self.file("signed.bin"))
        signed = (self.path / "signed.bin").read_bytes()
        self.assertTrue(update_key.check_image(key_from_header(text), signed))

    def test_an_unchanged_header_is_not_rewritten(self):
        run("header", self.file("key.h"))
        os.utime(self.file("key.h"), (1, 1))
        run("header", self.file("key.h"))
        self.assertEqual(os.stat(self.file("key.h")).st_mtime, 1)

    def test_a_changed_image_fails(self):
        run("sign", self.file("image.bin"), self.file("signed.bin"))
        signed = bytearray((self.path / "signed.bin").read_bytes())
        for place in (0, len(IMAGE) - 1, len(IMAGE) + 10, len(signed) - 1):
            bad = bytearray(signed)
            bad[place] ^= 1
            (self.path / "bad.bin").write_bytes(bad)
            self.assertEqual(run("verify", self.file("bad.bin"))[0], 1, place)
        (self.path / "bad.bin").write_bytes(IMAGE)  # no signature at all
        self.assertEqual(run("verify", self.file("bad.bin"))[0], 1)

    def test_another_keys_signature_fails(self):
        run("sign", self.file("image.bin"), self.file("signed.bin"))
        run("new", "--replace")
        self.assertEqual(run("verify", self.file("signed.bin"))[0], 1)

    def test_an_old_key_gives_a_warning(self):
        store = update_key.open_store()
        pem, _ = store.load()
        old = datetime.date.today() - datetime.timedelta(days=3 * 365 + 1)
        store.save(pem, old.isoformat())
        code, text = run("sign", self.file("image.bin"),
                         self.file("signed.bin"))
        self.assertEqual(code, 0)
        self.assertIn("more than three years old", text)
        self.assertIn("more than three years old", run("status")[1])


class WithCredentialStore(unittest.TestCase):
    """The real path, with the operating system's store replaced."""

    def setUp(self):
        try:
            import keyring  # pylint: disable=import-outside-toplevel
            import keyring.backend  # pylint: disable=import-outside-toplevel
        except ImportError:
            self.skipTest("the `keyring` package is not installed")

        class Memory(keyring.backend.KeyringBackend):
            priority = 1
            entries = {}

            def get_password(self, service, username):
                return self.entries.get((service, username))

            def set_password(self, service, username, password):
                self.entries[(service, username)] = password

            def delete_password(self, service, username):
                del self.entries[(service, username)]

        os.environ.pop(update_key.TEST_KEY_ENV, None)
        self.memory = Memory()
        before = keyring.get_keyring()
        keyring.set_keyring(self.memory)
        self.addCleanup(keyring.set_keyring, before)

    def test_without_a_credential_store_there_is_no_key(self):
        import keyring.backends.fail  # pylint: disable=import-outside-toplevel
        import keyring  # pylint: disable=import-outside-toplevel
        keyring.set_keyring(keyring.backends.fail.Keyring())
        code, text = run("ensure")
        self.assertEqual(code, update_key.EXIT_NO_KEY)
        self.assertIn("No credential store", text)
        self.assertNotEqual(run("new")[0], 0)

    def test_the_key_lives_in_the_store_and_signs(self):
        self.assertEqual(run("status")[0], update_key.EXIT_NO_KEY)
        self.assertEqual(run("ensure")[0], 0)
        self.assertEqual(
            sorted(entry for _, entry in self.memory.entries),
            sorted([update_key.CREATED_ENTRY, update_key.KEY_ENTRY]))
        code, text = run("status")
        self.assertEqual(code, 0)
        self.assertNotIn("TEST", text)
        with tempfile.TemporaryDirectory() as folder:
            image = pathlib.Path(folder, "image.bin")
            image.write_bytes(IMAGE)
            signed = str(pathlib.Path(folder, "signed.bin"))
            header = pathlib.Path(folder, "key.h")
            self.assertEqual(run("sign", str(image), signed)[0], 0)
            self.assertEqual(run("verify", signed)[0], 0)
            self.assertEqual(run("header", str(header))[0], 0)
            self.assertNotIn("TEST KEY", header.read_text())
            # Nothing secret was written beside the image.
            self.assertEqual(sorted(p.name for p in pathlib.Path(folder).iterdir()),
                             ["image.bin", "key.h", "signed.bin"])
            self.assertNotIn("PRIVATE", header.read_text())


if __name__ == "__main__":
    unittest.main()
