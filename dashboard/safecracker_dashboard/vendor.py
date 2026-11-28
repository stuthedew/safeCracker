"""Fetches the Siemens iX web components the screens are built from.

Downloaded once from the npm registry, checked against the registry's
sha512 integrity value pinned here, and unpacked into dashboard/vendor/
(not in version control). After that the dashboard needs no internet, so
Stop never waits on a download.

    python -m safecracker_dashboard.vendor
"""
from __future__ import annotations

import base64
import hashlib
import io
import shutil
import sys
import tarfile
import urllib.request
from pathlib import Path

VENDOR = Path(__file__).resolve().parent.parent / "vendor"

# name, version, tarball, integrity (registry.npmjs.org, dist.integrity), the
# folder inside the package to keep, and where it goes.
PACKAGES = [
    ("@siemens/ix", "5.3.0", "https://registry.npmjs.org/@siemens/ix/-/ix-5.3.0.tgz",
     "sha512-7tbrWI2CYAYItx7AoVte5lNHcp0Psu55WP2zCg6StMlap3guaQLZdmIkA+x8bbKfuzvOmGBnaKhoY5oJI8x/Ag==",
     "package/dist/siemens-ix", "ix"),
    ("@siemens/ix-icons", "3.7.1", "https://registry.npmjs.org/@siemens/ix-icons/-/ix-icons-3.7.1.tgz",
     "sha512-tnswQGzAFi5fN3Unkem52AZLP/MobXbgPrEe1CKQ+Pa1O5qX23m6DctGFumuKxZxoKBeW/lnf3zt61AUXT8aRQ==",
     "package/dist/ix-icons", "ix-icons"),
]


def ready() -> bool:
    return all((VENDOR / dest / ".version").is_file()
               and (VENDOR / dest / ".version").read_text().strip() == version
               for _, version, _, _, _, dest in PACKAGES)


def _check(data: bytes, integrity: str) -> None:
    algo, _, want = integrity.partition("-")
    got = base64.b64encode(hashlib.new(algo, data).digest()).decode()
    if got != want:
        raise RuntimeError(f"integrity check failed: got {algo}-{got}")


def fetch(source: Path | None = None) -> None:
    """Downloads and unpacks the packages. `source` is a folder that already
    holds the tarballs (named as npm names them), for a computer offline."""
    VENDOR.mkdir(exist_ok=True)
    for name, version, url, integrity, inner, dest in PACKAGES:
        target = VENDOR / dest
        if (target / ".version").is_file() and (target / ".version").read_text().strip() == version:
            continue
        local = source / url.rsplit("/", 1)[1] if source else None
        if local and local.is_file():
            data = local.read_bytes()
        else:
            print(f"Downloading {name} {version}")
            with urllib.request.urlopen(url, timeout=60) as r:  # noqa: S310 - fixed https URL
                data = r.read()
        _check(data, integrity)
        if target.exists():
            shutil.rmtree(target)
        target.mkdir(parents=True)
        prefix = inner.rstrip("/") + "/"
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
            for m in tar.getmembers():
                if not m.name.startswith(prefix) or not (m.isfile() or m.isdir()):
                    continue
                rel = Path(m.name[len(prefix):])
                if rel.is_absolute() or ".." in rel.parts:
                    continue
                out = target / rel
                if m.isdir():
                    out.mkdir(parents=True, exist_ok=True)
                    continue
                out.parent.mkdir(parents=True, exist_ok=True)
                f = tar.extractfile(m)
                assert f is not None
                out.write_bytes(f.read())
        (target / ".version").write_text(version + "\n")
        print(f"{name} {version} in {target}")


if __name__ == "__main__":
    fetch(Path(sys.argv[1]) if len(sys.argv) > 1 else None)
