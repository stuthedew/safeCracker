# Protocol schema and GitHub checks

Design note of the work package "Protocol schema and GitHub checks" (`../../firmware/README.md`, "Working in parallel"). It records what the package decided, the source of each decision, and what is still open.

The package adds two checks that protect the firmware while several threads merge into it:

1. A JSON Schema of the host protocol, and a test that checks the firmware's messages against it.
2. A GitHub Actions workflow that runs `firmware/tools/check.sh` and `firmware/tools/build.sh` on pull requests and on `main`.

Nothing here runs on the robot. The schema test runs on the host against the simulator and the README.

## Part 1: the JSON Schema

**What it is.** JSON Schema is "a declarative language for defining structure and constraints for JSON data" ([JSON Schema](https://json-schema.org/overview/what-is-jsonschema)). A schema file says which fields a message may have, which are required, and what type and range each value has. A validator program reads the schema and a message and says whether the message fits. The firmware design asks that "every message the firmware writes is checked against the dashboard's JSON Schema" (`../firmware-architecture.md`, "Host unit tests").

**Files.**

| File | What it is |
| --- | --- |
| `firmware/protocol/protocol.schema.json` | The schema. `#/$defs/robot_to_host` is every line the firmware writes; `#/$defs/host_to_robot` is every line the host may send |
| `firmware/protocol/requirements.txt` | The Python package the test needs, `jsonschema` |
| `firmware/host/tests/schema_test.py` | The test |

### Decisions

| Decision | Source and why it fits |
| --- | --- |
| JSON Schema draft 2020-12 | The dashboard will describe its messages with Pydantic ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4), `protocol.py`), and Pydantic's generated schemas are "compliant with ... JSON Schema Draft 2020-12" ([Pydantic, JSON Schema](https://docs.pydantic.dev/latest/concepts/json_schema/)). Using the same draft now means the dashboard can later generate this file without a change of format |
| Every message is closed: a field the schema does not list fails (`"additionalProperties": false`) | The brief requires that "a message that the schema does not know must fail the test". OCPP 2.0.1, the protocol between electric-vehicle chargers and their central system, publishes one JSON Schema per message with `"additionalProperties": false` on each object ([BootNotificationRequest.json](https://cdn.jsdelivr.net/npm/ocpp-standard-schema@2.2.0/build/src/ocpp-20-schemas/BootNotificationRequest.json)). It fits because it is the closest published case: a device and a host exchanging JSON messages, each side checking the other's against a schema |
| Closed sets of values are listed (`enum`): state names, fault codes, fit results, refusal reasons, setting names and units | Same OCPP schema: its boot reason is an `enum` of nine values. A list also tells the dashboard every value it must show text for |
| One definition per message, chosen by `t`, then `code` (events), `op` (commands) or `phase` (update events) | The firmware's own parser chooses the same way (`protocol.cpp`, `Parser::parse` and `parseCmd`) |
| Conditions the firmware keeps are written in: a refused `ack` has `why`; `done` and `reading` with fit `ok` have `cp`; `update` status has `key_id` exactly when `key` is true; `wifi` has `ip` exactly when online; `receiving` has `pct`; `failed` has `why` | Read from the code that writes each message (`protocol.cpp`, `machine.cpp`) |
| Ranges are only what the C++ types allow (for example 0 to 4294967295 for a `uint32_t`), not what is likely | A tighter range would be a guess with no source |
| Lines for the simulator alone (`"t":"sim"`) are not in the schema | The robot never sends them (`host/sim/sim_main.cpp`, header comment) |

### The test

`schema_test.py` checks four things and fails on the first kind that does not hold:

1. The schema is a valid draft 2020-12 schema.
2. The schema refuses lines it does not know: an unknown type, an unknown event code, an extra field, a refusal without a reason, an unknown setting name, an unknown command.
3. Every example in `firmware/README.md`, "Host protocol", fits. An example that leaves values out with "…" is checked for the fields it shows: each shown value must fit, and each named field must exist.
4. Every line of each wire log given with `--wire` fits.

A wire log has one message per line. `< ` starts a line the robot wrote and `> ` a line the host sent. This is the notation of OctoPrint's documentation of its virtual printer, a simulated 3D printer for host testing ("> M105" for host to printer, "< ok" for printer to host; [OctoPrint](https://docs.octoprint.org/en/devel/development/virtual_printer.html)).

The test prints which messages the README and the logs exercised. Against a log of the simulator test (recorded by hand on 28 Nov 2026, 5,205 lines) every message type appeared except these:

- Only in the README: `jog`, `settings` and `resend` commands, and the `assert` and `reading_rejected` events.
- In neither: the `otpw` event and the update progress events (`start`, `receiving`, `written`, `failed`). The unit tests write both; see "Open" below.

The test did its job before it was even in CTest: between writing the schema and the next merge of `main`, PR #24 added the events `rapid_limit`, `rapid_slowed` and `torque_margin`, and the test refused them until the schema had them.

### Differences found between the README and the code

| Where | README | Code | Schema follows |
| --- | --- | --- | --- |
| `update` event, `why` of `failed` | `signature`, `begin`, `connect`, `receive`, `end`, `unknown` | also `auth` (`safecracker/target_ota.h`, `otaErrorName`) | the code |
| `hello`, `sim` | example shows `"sim":false` | the field is left out when false (`protocol.cpp`, `Reporter::hello`) | both: `sim` is optional |

The Integration thread owns the README and has these.

### Open

1. **The test in CTest.** `host/CMakeLists.txt` and `host/tests/sil_test.py` belong to the Integration thread. The test runs in `check.sh` once that thread adds a wire log to the simulator test and a CTest entry for this test. The exact change is in its message from this package.
2. **Unit test lines.** The unit tests write the `otpw` and update events that the simulator test does not. A second wire log from `sim::CaptureLink` would cover them. That also needs the Integration thread, because `host/sim/sim.h` is its file.
3. **Who owns the schema.** Agreed with the thread "Design dashboard architecture" on 28 Nov 2026: the schema stays at `firmware/protocol/protocol.schema.json`, and the firmware threads edit it by hand until the dashboard's `protocol.py` exists. From then on `protocol.py` writes the same file, and a dashboard test fails when its result differs from the committed copy. The dashboard document records this in "One definition, two languages".

## Part 2: GitHub checks

`.github/workflows/firmware.yml` runs two jobs in parallel: "Host checks (check.sh)" and "Robot build (build.sh)".

### Decisions

| Decision | Source and why it fits |
| --- | --- |
| The checks run on pull requests and pushes to `main` that change `firmware/` or the workflow file; doc-only changes skip them. On pull requests a first job, "Find firmware changes", decides, and the two check jobs are skipped by a job condition rather than by a `paths` filter, so that they can be required checks: "a skipped job will report its status as Success", while a workflow skipped by path filtering leaves required checks "Pending" and blocks merging ([Troubleshooting required status checks](https://docs.github.com/en/pull-requests/how-tos/merge-and-close-pull-requests/troubleshooting-required-status-checks)) | Stuart's choice, 28 Nov 2026, asked before the first run because a private repository's Actions use counts toward his account. GitHub Free includes $12 a month and Pro $18, and a Linux 2-core runner costs $0.006 a minute ([GitHub billing](https://docs.github.com/en/billing/concepts/product-billing/github-actions)). Standard runners are free in public repositories (same page) |
| Runner `ubuntu-24.04` | The image has clang-format and clang-tidy 18.1.3 ([runner image](https://github.com/actions/runner-images/blob/main/images/ubuntu/Ubuntu2404-Readme.md)), the version `check.sh` is checked with (`firmware/README.md`, "Tools: … checked with LLVM 18"). The image also has 16 and 17, so the workflow puts the 18 tools first on the path. Formatting can differ between clang-format versions, so a different version could fail a file that passes on a laptop |
| Every action pinned to a full commit SHA, with the version in a comment | GitHub's security guide: "Pin references to actions to a commit SHA in your workflow files" ([Secure use](https://docs.github.com/en/actions/reference/security/secure-use)) |
| No secret, `contents: read` permission only | The brief: the update signing key never goes to GitHub. `build.sh` builds without a key when `update_key.py` exits with 3 (checked in this cloud session: "No update key on this computer", exit 3, then a complete build) |
| Arduino CLI 1.6.0 through `arduino/setup-arduino-cli` | The version the firmware is built with (`firmware/safecracker/sketch.yaml`). The action is Arduino's own ([setup-arduino-cli](https://github.com/arduino/setup-arduino-cli)) |
| The installed board package is cached, keyed on `sketch.yaml` | GitHub's cache action keys a cache on "hashFiles" of the file that pins the dependencies ([actions/cache](https://github.com/actions/cache)); `sketch.yaml` pins the board package and library versions. A new pin makes a new cache. The cold build here took 163 s, most of it downloading and installing 3.9 GB of board package; the compile alone took 42 s |
| GoogleTest is not cached | Its download took 0.55 s here (0.87 MB). A cache restore is not faster than that |
| A skipped test fails the job | `update_key` and the schema test skip (exit 77) when a Python package is missing. On GitHub every package is installed, so a skip means a broken set-up |
| A new push to a pull request cancels the older run | GitHub's `concurrency` setting with `cancel-in-progress`. Only the newest push decides a merge |

### Measured run time

First run on GitHub, PR #25, 28 Nov 2026 ([run 46163990636](https://github.com/stuthedew/safeCracker/actions/runs/46163990636)), both jobs green:

| Job | Whole job | The command itself |
| --- | --- | --- |
| Host checks | 2 min 27 s | `check.sh` 2 min 12 s |
| Robot build, nothing cached | 2 min 20 s | `build.sh` 1 min 45 s, then 22 s to save the cache |

The two jobs run at the same time, so a run takes about 2.5 minutes and uses about 5 runner minutes. For comparison, this cloud session (4 cores) took 150 s for `check.sh` from a clean build, and 163 s for `build.sh` with nothing installed (42 s with the board package installed).
