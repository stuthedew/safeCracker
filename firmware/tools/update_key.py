#!/usr/bin/env python3
"""The key that signs firmware update images.

The robot installs an image received over Wi-Fi only if it carries a
signature made with this key (docs/firmware-architecture.md, "Update
signature"). The rules this tool follows are listed there with their sources.

  - The key is ECDSA P-256 and signs with SHA-256.
  - It is made on this computer and kept in the operating system's credential
    store (Keychain on macOS, Credential Locker on Windows, Secret Service on
    Linux) through the `keyring` package. It is never written to a file.
  - The first build makes it (`ensure`), so there is no step to remember.
    ESPHome's set-up does the same with its one key per device.
  - There is no backup. If the key is lost, the next build makes another and
    one install over USB puts its public half on the robot.
  - `sign` warns when the key is older than three years.

The signed image has the format of the Arduino core's own tool
(tools/bin_signing.py): the image, then the DER signature padded with zero
bytes to 512 bytes.

Commands:
  update_key.py ensure              make the key if there is none (build.sh)
  update_key.py new [--replace]     make the key, or replace it
  update_key.py status              say whether there is a key and how old
  update_key.py header <file>       write the public key as a C++ header
  update_key.py sign <in> <out>     sign an image
  update_key.py verify <file>       check a signed image against the key

Tests use a throwaway key in a file instead: set SAFECRACKER_TEST_KEY_FILE to
its path. Such a key never goes onto the robot.

Needs: pip install cryptography keyring
"""

import argparse
import datetime
import hashlib
import os
import pathlib
import sys

try:
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
except ImportError:
    sys.exit("update_key: the `cryptography` package is missing. "
             "Install it with: pip install cryptography keyring")

SERVICE = "safecracker-firmware-update"
KEY_ENTRY = "signing-key"
CREATED_ENTRY = "signing-key-created"
TEST_KEY_ENV = "SAFECRACKER_TEST_KEY_FILE"
SIGNATURE_FIELD = 512  # bytes; fixed by the Arduino core's Update library
MAX_AGE_DAYS = 3 * 365  # NIST SP 800-57 Part 1, 5.3.6: one to three years

EXIT_NO_KEY = 3


class KeyringStore:
    """The operating system's credential store."""

    is_test = False

    def __init__(self):
        try:
            import keyring  # pylint: disable=import-outside-toplevel
            import keyring.errors  # pylint: disable=import-outside-toplevel
        except ImportError:
            sys.exit("update_key: the `keyring` package is missing. "
                     "Install it with: pip install keyring")
        self._keyring = keyring
        self._errors = keyring.errors

    def _get(self, entry):
        try:
            return self._keyring.get_password(SERVICE, entry)
        except self._errors.KeyringError:
            return None  # no credential store on this computer

    def load(self):
        """Returns (PEM text, creation date text), or (None, None)."""
        return self._get(KEY_ENTRY), self._get(CREATED_ENTRY)

    def save(self, pem, created):
        """False if this computer has no credential store."""
        try:
            self._keyring.set_password(SERVICE, KEY_ENTRY, pem)
            self._keyring.set_password(SERVICE, CREATED_ENTRY, created)
        except self._errors.KeyringError:
            return False
        return True


class TestFileStore:
    """A throwaway key in a plain file, for tests only."""

    is_test = True

    def __init__(self, path):
        self._path = pathlib.Path(path)

    def load(self):
        if not self._path.exists():
            return None, None
        lines = self._path.read_text(encoding="ascii").split("\n", 1)
        return lines[1], lines[0]

    def save(self, pem, created):
        self._path.write_text(created + "\n" + pem, encoding="ascii")
        return True


def open_store():
    test_file = os.environ.get(TEST_KEY_ENV)
    return TestFileStore(test_file) if test_file else KeyringStore()


def load_key(store):
    """Returns (private key, creation date), or (None, None)."""
    pem, created = store.load()
    if pem is None:
        return None, None
    key = serialization.load_pem_private_key(pem.encode("ascii"),
                                             password=None)
    if not (isinstance(key, ec.EllipticCurvePrivateKey)
            and isinstance(key.curve, ec.SECP256R1)):
        sys.exit("update_key: the stored key is not an ECDSA P-256 key")
    try:
        day = datetime.date.fromisoformat(created or "")
    except ValueError:
        day = None
    return key, day


def public_pem(key):
    return key.public_key().public_bytes(
        serialization.Encoding.PEM,
        serialization.PublicFormat.SubjectPublicKeyInfo)


def fingerprint(key):
    """SHA-256 of the public key, as it is commonly shown for a key."""
    der = key.public_key().public_bytes(
        serialization.Encoding.DER,
        serialization.PublicFormat.SubjectPublicKeyInfo)
    return hashlib.sha256(der).hexdigest()


def key_id(key):
    """The short fingerprint the robot reports in its `update` status event."""
    return fingerprint(key)[:16]


def age_days(created, today=None):
    if created is None:
        return None
    return ((today or datetime.date.today()) - created).days


def make_key(store):
    """Makes and stores a key. Returns it, or None without a store."""
    key = ec.generate_private_key(ec.SECP256R1())
    pem = key.private_bytes(serialization.Encoding.PEM,
                            serialization.PrivateFormat.PKCS8,
                            serialization.NoEncryption()).decode("ascii")
    if not store.save(pem, datetime.date.today().isoformat()):
        return None
    print(f"New update key, fingerprint {key_id(key)}. It is kept in this "
          "computer's credential store.")
    print("The robot needs one install over USB before it accepts updates "
          "signed with this key.")
    return key


def cmd_new(store, replace):
    existing, _ = load_key(store)
    if existing is not None and not replace:
        sys.exit("update_key: there is a key already (fingerprint "
                 f"{key_id(existing)}). `new --replace` destroys "
                 "it. The robot then needs one install over USB.")
    if make_key(store) is None:
        sys.exit("update_key: this computer has no credential store the key "
                 "could go into")
    return 0


def cmd_ensure(store):
    """Makes the key on the first build. Quiet when there is one."""
    key, _ = load_key(store)
    if key is None and make_key(store) is None:
        print("No credential store on this computer, so no update key.")
        return EXIT_NO_KEY
    return 0


def cmd_status(store):
    key, created = load_key(store)
    if key is None:
        print("No update key on this computer.")
        return EXIT_NO_KEY
    kind = "TEST key" if store.is_test else "Update key"
    days = age_days(created)
    age = "of unknown age" if days is None else f"made {created}, {days} days old"
    print(f"{kind}, ECDSA P-256, fingerprint {key_id(key)}, {age}.")
    if days is not None and days > MAX_AGE_DAYS:
        print("The key is more than three years old. Replace it: "
              "update_key.py new --replace")
    return 0


def header_text(key, is_test):
    """The public key as the PEM text mbed TLS parses, with its final 0."""
    if key is None:
        return ("// Written by tools/update_key.py. Not in version control.\n"
                "// There is no update key on the computer that built this "
                "firmware, so it\n// does not accept updates over Wi-Fi.\n"
                "#pragma once\n"
                "#define SAFECRACKER_UPDATE_KEY 0\n")
    data = public_pem(key) + b"\x00"
    rows = []
    for start in range(0, len(data), 12):
        row = ", ".join(f"0x{byte:02x}" for byte in data[start:start + 12])
        rows.append(f"    {row},")
    note = ("// TEST KEY: never install this firmware on the robot.\n"
            if is_test else "")
    return ("// Written by tools/update_key.py. Not in version control.\n"
            "// The public half of the key that signs update images: ECDSA "
            "P-256, PEM.\n"
            f"// Fingerprint (SHA-256): {fingerprint(key)}\n" + note +
            "#pragma once\n"
            "#include <stdint.h>\n"
            "#define SAFECRACKER_UPDATE_KEY 1\n"
            f"#define SAFECRACKER_UPDATE_KEY_IS_TEST {1 if is_test else 0}\n"
            f'#define SAFECRACKER_UPDATE_KEY_ID "{key_id(key)}"\n'
            "inline constexpr uint8_t kUpdatePublicKey[] = {\n" +
            "\n".join(rows) + "\n};\n")


def cmd_header(store, path):
    key, _ = load_key(store)
    text = header_text(key, store.is_test)
    target = pathlib.Path(path)
    # The file is rewritten only when it changes, so that an unchanged key
    # does not force a full rebuild.
    if not target.exists() or target.read_text(encoding="ascii") != text:
        target.write_text(text, encoding="ascii")
    if key is None:
        print("No update key on this computer: this firmware will not accept "
              "updates over Wi-Fi.")
        return EXIT_NO_KEY
    if store.is_test:
        print("WARNING: built with a TEST key. Not for the robot.")
    return 0


def sign_image(key, image):
    signature = key.sign(image, ec.ECDSA(hashes.SHA256()))
    if len(signature) > SIGNATURE_FIELD:
        sys.exit("update_key: the signature does not fit its field")
    return image + signature + bytes(SIGNATURE_FIELD - len(signature))


def der_length(field):
    """Length of the DER SEQUENCE at the start of a zero-padded field."""
    if len(field) < 2 or field[0] != 0x30 or field[1] >= 0x80:
        return None  # a P-256 signature is shorter than 128 bytes
    return 2 + field[1]


def check_image(public_key, signed):
    """True if `signed` is an image followed by a valid signature field."""
    if len(signed) <= SIGNATURE_FIELD:
        return False
    image, field = signed[:-SIGNATURE_FIELD], signed[-SIGNATURE_FIELD:]
    length = der_length(field)
    if length is None or any(field[length:]):
        return False
    try:
        public_key.verify(field[:length], image, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        return False
    return True


def cmd_sign(store, source, target):
    key, created = load_key(store)
    if key is None:
        print("Not signed: there is no update key on this computer.")
        return EXIT_NO_KEY
    signed = sign_image(key, pathlib.Path(source).read_bytes())
    if not check_image(key.public_key(), signed):
        sys.exit("update_key: the new signature does not verify")
    pathlib.Path(target).write_bytes(signed)
    print(f"Signed image: {target} (key {key_id(key)})")
    days = age_days(created)
    if days is not None and days > MAX_AGE_DAYS:
        print("WARNING: the update key is more than three years old. "
              "Replace it: tools/update_key.py new --replace")
    return 0


def cmd_verify(store, path):
    key, _ = load_key(store)
    if key is None:
        print("No update key on this computer.")
        return EXIT_NO_KEY
    if check_image(key.public_key(), pathlib.Path(path).read_bytes()):
        print("The signature is valid.")
        return 0
    print("The signature is NOT valid for this key.")
    return 1


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="The key that signs firmware update images.")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("ensure", help="make the key if there is none")
    new = commands.add_parser("new", help="make the key")
    new.add_argument("--replace", action="store_true",
                     help="destroy the present key and make another")
    commands.add_parser("status", help="show the key's age and fingerprint")
    header = commands.add_parser("header", help="write the public key header")
    header.add_argument("file")
    sign = commands.add_parser("sign", help="sign an image")
    sign.add_argument("source")
    sign.add_argument("target")
    verify = commands.add_parser("verify", help="check a signed image")
    verify.add_argument("file")
    args = parser.parse_args(argv)

    store = open_store()
    if args.command == "ensure":
        return cmd_ensure(store)
    if args.command == "new":
        return cmd_new(store, args.replace)
    if args.command == "status":
        return cmd_status(store)
    if args.command == "header":
        return cmd_header(store, args.file)
    if args.command == "sign":
        return cmd_sign(store, args.source, args.target)
    return cmd_verify(store, args.file)


if __name__ == "__main__":
    sys.exit(main())
