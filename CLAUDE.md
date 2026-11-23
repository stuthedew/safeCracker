# safeCracker

Hobby robot that opens Stuart's own combination safes by manipulation. The project's working rules are in the Claude project instructions; when running outside that project, read `docs/project-instructions.md` first.

- The 2023 code in `safeCracker/` (Arduino sketch, TMC2130 stepper driver, `Dial` class) is disposable. New firmware will be written from scratch from the design documents. Read the old code only to see what data Stuart collected and how; do not extend, refactor or preserve it.
- The design documents linked from `docs/README.md` are the source of truth for requirements, hardware choices and bench tests.
- `docs/project-instructions.md` is the version-controlled copy of the project instructions. Change it only through the `rule-change` skill.
- When firmware exists, add its exact build and test commands here.
