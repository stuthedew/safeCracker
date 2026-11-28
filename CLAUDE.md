# safeCracker

Hobby robot that opens Stuart's own combination safes by manipulation. The project's working rules are in the Claude project instructions; when running outside that project, read `docs/project-instructions.md` first.

- The firmware is in `firmware/` and implements `docs/firmware-architecture.md`. The 2023 code in `safeCracker/` (Arduino sketch, TMC2130 stepper driver, `Dial` class) is disposable. Read it only to see what data Stuart collected and how; do not extend, refactor or preserve it.
- The design documents linked from `docs/README.md` are the source of truth for requirements, hardware choices and bench tests.
- `docs/project-instructions.md` is the version-controlled copy of the project instructions. Change it only through the `rule-change` skill.

## Firmware commands

Run from the repository root. `firmware/README.md` has the rest.

- Every host check (format, warnings as errors, tests, clang-tidy): `firmware/tools/check.sh`
- One group of tests, after a check has built them: `firmware/host/build/sc_tests --gtest_filter='Faults.*'`
- Robot build (needs Arduino CLI): `firmware/tools/build.sh`
