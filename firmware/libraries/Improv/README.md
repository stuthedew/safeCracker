# Improv Wi-Fi C++ SDK

Copy of `src/improv.h` and `src/improv.cpp` from [improv-wifi/sdk-cpp](https://github.com/improv-wifi/sdk-cpp), version 1.2.7 (its `library.json`), fetched from the `main` branch on 28 Nov 2026, with the one local change listed below. Licence: Apache 2.0, in `LICENSE`.

The SDK's own instructions are "Copy the src files into your project". It ships no `library.properties`, so the one here was written for the Arduino CLI build profile (`firmware/safecracker/sketch.yaml`).

To update: replace the two files, check whether upstream has fixed each local change below, apply again any it has not, change the version here and in `library.properties`, update the hashes, and run `firmware/tools/check.sh`.

## Local changes

| Date | File | Change | Why | Upstream |
| --- | --- | --- | --- | --- |
| 8 Dec 2026 | `src/improv.cpp`, `parse_improv_data` | Checksum loop counter `uint8_t i` became `size_t i`. | An 8-bit counter wraps from 255 to 0, so a checksummed frame of 257 or 258 bytes (data length 254 or 255) never leaves the loop. GitHub code scanning alert 1 (CodeQL `cpp/comparison-with-wider-type`). Test: `firmware/host/tests/improv_sdk_test.cpp`. | Reported privately on 8 Dec 2026 as [GHSA-pfq5-cr38-xj3m](https://github.com/improv-wifi/sdk-cpp/security/advisories/GHSA-pfq5-cr38-xj3m) (visible to the maintainers until published). |

The robot's own Improv code never reaches this loop: serial packets are passed in with `check_checksum` false. Bluetooth LE frames carry the checksum, and the robot does not use Bluetooth LE.

The changed file carries a notice at the change, as section 4(b) of the Apache 2.0 licence requires.

| File | SHA-256 |
| --- | --- |
| `src/improv.h` | `42e4146fadb5c5065cb61b3ef8e1726c97898694b0342f5dfaaff2e0b40d5d2d` |
| `src/improv.cpp` | `d01cfe4895b4a1578bfe7ee1b3b4a5ab8b3c82a557ae47b01a6658dcb7babf45` (upstream 1.2.7: `f1b70f0380a5e1ac4edde737ff172124f2347fb8fadbd0b5036392a9f162b510`) |
