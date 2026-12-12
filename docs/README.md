# Design documents

The working documents live as Claude Docs. Each link opens the current version.

| Document | What it covers |
|---|---|
| [Design doc](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy) | Manipulation theory, requirements, hardware map, bench tests |
| [Controller, host link and dashboard](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) | Microcontroller choice (ESP32-S3), Wi-Fi/USB link and message format, Python dashboard stack |
| [Firmware architecture](https://claude.ai/artifact/YcKEYFyJ2TpSfynVkuuHb6) ([repository copy](firmware-architecture.md)) | Firmware design before any code: tasks and cores, motion and sampling timing, PackML state machine, manipulation procedure, faults and stop, settings, Wi-Fi/USB host communication, OTA update, testing |
| [Dashboard architecture](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) | The laptop dashboard: screens, protocol use, run recording, laptop fit; the [mock-up](https://claude.ai/artifact/T4ByFU2juiiajeKYGbM3A9) and the [live sensor debug view](https://claude.ai/artifact/KknPFi7LcyX63qP1B8mnH7) |
| [Field survey](https://claude.ai/artifact/LnvmRYbssg1CpNZnj8YLrg) | Non-destructive opening methods compared |
| [Biology/engineering review](https://claude.ai/artifact/7V6zNvJhshKekn5JUribr6) | Ideas borrowed from biological touch sensing, checked against the physics |
| [Reasoning pitfalls](https://claude.ai/artifact/ACBAZtmpjqrcg8ok8aGggh) | Known reasoning biases and the countermeasures used in this project |
| [Price survey](https://claude.ai/artifact/QbSBPGkbgPH65UuH9Y2AaH) | Typical Adafruit/SparkFun prices per part type, used as the cost yardstick |

What torque the lock can take, Stuart's decision that the robot cannot damage it and the evidence, is in [lock-torque.md](lock-torque.md). The firmware that implements the firmware architecture is in [`firmware/`](../firmware/README.md). The current circuit, circuit v2, is the breadboard wired in [breadboard-wiring.md](breadboard-wiring.md); the circuit has its own versions ([versions.md](design-process/versions.md)). The dashboard is in [`dashboard/`](../dashboard/README.md). Printed parts, the X1C design rules and the printability check are in [`cad/`](../cad/README.md). The six-step design process for the rig and its printed parts, with its sources, is in [design-process/](design-process/README.md). Design records are in `design/rig-vN/`, one folder per rig version ([versions.md](design-process/versions.md)); older versions move to `archive/`. Rig v2's records so far: the [rig brief](design/rig-v2/rig/brief.md), and for the gripper its [brief](design/rig-v2/dial-holder/brief.md), [requirements](design/rig-v2/dial-holder/requirements.md), [concept](design/rig-v2/dial-holder/concepts.md) and [layout and sizing](design/rig-v2/dial-holder/layout.md).

Repository security settings (branch rules, required checks, vulnerability reporting, Dependabot) and the reason for each are in [repository-security.md](repository-security.md).
