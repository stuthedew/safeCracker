# safeCracker

Hobby robot that opens Stuart's own combination safes by manipulation. The project's working rules are in the Claude project instructions; when running outside that project, read `docs/project-instructions.md` first.

- The firmware is in `firmware/` and implements `docs/firmware-architecture.md`. It was written from scratch. Stuart's 2023 Arduino sketch was removed on 28 Nov 2026; `git show 679401d:safeCracker/safeCracker.ino` prints it.
- Printed parts and the printability check are in `cad/`; `cad/README.md` has the X1C facts and design rules with sources.
- Design files are kept per rig version (rig v1 original prototype, v2 polished prototype, v3 finalish design): `docs/design/rig-vN/` and `cad/rig-vN/`, with older versions in `docs/archive/` and `cad/archive/`, which are not read unless a brief names the file. Rules: `docs/design-process/versions.md`; check: `python docs/tools/check_versions.py --base origin/main`.
- The circuit has its own versions, independent of rig versions (same `versions.md`). Circuit v2, the current one, is the breadboard circuit in `docs/breadboard-wiring.md`. The November 2026 carrier board design (the "Controller PCB" documents, whose drafts are numbered up to v8, and the firmware comments citing "drawings v6") is parked: where it differs, the breadboard document is the circuit.
- Stuart dropped all dial holder design work done before his clean restart on 11 Dec 2026 (21:39Z), so rig v2 is designed only from the current files. Do not read or rebuild that work from git history, closed pull requests, old threads or session transcripts.
- The design documents linked from `docs/README.md` are the source of truth for requirements, hardware choices and bench tests.
- Threads run a claim check before each message they send: `.claude/hooks/thread_hooks.py` installs it at thread start (Stuart's cloud environment runs that file), and it holds a message whose claims no tool result in the thread supports. The same file installs a decision summary check, which holds a decision card unless the message posted just before it opens with "What you're deciding:" or "What you're approving:" (project rule 9). Hook tests: `python3 -m pytest -q .claude/hooks`.
- `docs/project-instructions.md` is the version-controlled copy of the project instructions. Change it only through the `rule-change` skill.

## Firmware commands

Run from the repository root. `firmware/README.md` has the rest.

- Every host check (format, warnings as errors, tests, clang-tidy): `firmware/tools/check.sh`
- One group of tests, after a check has built them: `firmware/host/build/safecracker_tests --gtest_filter='Faults.*'`
- Robot build (needs Arduino CLI): `firmware/tools/build.sh`

## Printed-part commands

Run from the repository root after `pip install -r cad/requirements.txt`.

- Check one part: `python cad/tools/print_check.py part.step --stress 0,0,1 --views part-views.png`
- Tests of the check: `python -m pytest -q cad/tests`
