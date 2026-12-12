# Rig and circuit versions

Stuart versions whole rigs, not single parts (12 Dec 2026, his words: "Versions of rigs (original prototype ( what I made), polished prototype,  finalish design. I don't know the we need extensive versioning for every tweak to a part within those rig versions"). He asked for versioning mostly so Claude cannot mix versions up: "mostly so you can't mess it up".

| Label | Stuart's name | Status |
|---|---|---|
| rig v1 | original prototype (what he made, Cracker) | Built; no design files in this repository |
| rig v2 | polished prototype | Current: being designed |
| rig v3 | finalish design | Later |

Stuart expects rig v2 to be Cracker with parts replaced one at a time (12 Dec 2026 03:47Z: "I imagine I will make this finished prototype will be replacing parts on my current prototype to make them better"). Each replacement runs the design process's part-upgrade mode, and parts not yet replaced stay as Cracker built them.

## Rules

1. **Say the rig version.** Name parts and files with it, for example "rig v2 dial holder". FarmBot's naming rule is the reason: while a new version is being developed, leaving the version out lets one name mean two parts ([FarmBot part naming convention](https://meta.farm.bot/v2022/technology/hardware/part-naming-convention)).
2. **One folder per rig version.** Design files go in `docs/design/rig-vN/<subject>/`, where `<subject>` is `rig` for the whole rig or the part's name (for example `docs/design/rig-v2/dial-holder/brief.md`). Released STEP files go in `cad/rig-vN/<part>/`. Only the current version has folders there.
3. **Status line.** Every Markdown file in a version folder has this line within its first five lines: `Rig v2 · Status: Draft`, `Rig v2 · Status: Approved by Stuart <date>` or `Rig v2 · Status: Replaced by rig v3`. A reader sees the version and whether it is current before reading anything else. Old drawings are marked the same way: "REPLACED WITH CHANGE BY" the new one ([ASME Y14.35 summary, NDIA](https://ndia.dtic.mil/wp-content/uploads/2008/technical/GastonEngineeringDrawingsY14_35.pdf), slide 7).
4. **No revision labels inside a version.** Git records every change to a file, and Fusion numbers every save. The step 5 print record writes down the git commit and Fusion version of each print, so each print traces to exactly what was printed.
5. **Starting the next version.** In one pull request: set every status line in the old folders to `Replaced by rig vN`, then move `docs/design/rig-vN/` to `docs/archive/design/rig-vN/` and `cad/rig-vN/` to `cad/archive/rig-vN/` with `git mv`. Parts carried over unchanged are copied into the new version's folder with a new status line.
6. **Archive.** Do not read `docs/archive/` or `cad/archive/` unless the thread's brief names the file, for example step 1 item 8 reading the last version's lessons. Never edit the archive. The reason: language models given old and new documents together are "significantly influenced" by the outdated ones and favour what appears most often ([Xu et al., EMNLP 2024](https://aclanthology.org/2024.emnlp-main.486.pdf), sec. 3.2). Folder names and paths are signals an agent uses to judge relevance ([Anthropic, context engineering](https://www.anthropic.com/engineering/effective-context-engineering-for-ai-agents)), so the old version is kept out of the working folders, not only labelled.

## Circuit versions

The circuit has its own version numbers, independent of rig numbers, because Stuart expects the circuit to be "semi-agnostic to rig" (12 Dec 2026). His words: "maybe leave out controller board, but maybe version circuit itself because that's where we would tweak on breadboard. I don't want to be ordering multiple versions of the board to prototype. All that will be on breadboard. Ideally, any custom circuit board would be one and done".

| Label | What it is | Status |
|---|---|---|
| circuit v1 | Stuart's 2023 circuit, with a TMC2130 driver on SPI (`git show 679401d:safeCracker/safeCracker.ino`) | Built; no design files in this repository |
| circuit v2 | The breadboard circuit: `docs/breadboard-wiring.md`, its drawings in `docs/breadboard/`, and the pin map in `firmware/safecracker/board_nano_carrier.h` | Current: tweaked on the breadboard |
| circuit v3 | Only if Stuart starts one, for example a cleaned-up final circuit | Not started |

1. **Say the circuit version** where it matters, for example "circuit v2". A circuit number says nothing about which rig it runs on.
2. **Tweaks keep the version.** Git records each change to the breadboard document (rule 4). Only Stuart starts a new circuit version.
3. **Status line.** `docs/breadboard-wiring.md` carries `Circuit v2 · Status: Draft` (or `Approved by Stuart <date>`) within its first five lines.
4. **No board versions.** The custom circuit board is drawn once, from the circuit's final state, and ordered once. Its silkscreen carries the circuit version and the date its files were sent, so the board matches its files ([OSHWA best practices](https://oshwa.org/resources/sharing-best-practices/): "Label the hardware with a version number or release date").
5. **The November 2026 board design is parked.** That is the "Controller PCB: preliminary design" and "Controller PCB Drawings" documents, whose drafts are numbered v1 to v8, and the firmware comments that cite "board drawings v6". A draft number such as v8 is not a circuit version. The design predates the breadboard; where it differs from `docs/breadboard-wiring.md`, the breadboard document is the circuit. When the board is drawn, the table "What differs from the carrier board" in that document lists what to decide again, because values tuned on a breadboard can be wrong on a circuit board ([Applied EE, Breadboarding Strategies](https://applied-ee.github.io/ee-notebook/docs/design-development/proof-of-concept/breadboarding-strategies/)).
6. **Starting circuit v3.** In one pull request: set the status line to `Replaced by circuit v3`, move the circuit v2 files to `docs/archive/circuit-v2/` with `git mv`, and change `CURRENT_CIRCUIT` and `CIRCUIT_DOCS` in the check. Rule 6 (the archive) then applies to them.

Why this shape: a revision label marks a released design, so changes before release are tracked by version control ([ASME Y14.35 summary, NDIA](https://ndia.dtic.mil/wp-content/uploads/2008/technical/GastonEngineeringDrawingsY14_35.pdf), slides 2 and 9: "Any change to a drawing after release" is recorded; the first issue needs no revision letter). Practitioners revise the circuit and the board separately: "the schematic has not changed, but the PCB has, so the schematic revision stays the same" ([KiCad forum poll](https://forum.kicad.info/t/poll-how-do-you-specify-pcb-board-versions/71499), posts 32 and 33). Firmware and hardware versions are independent, so the firmware's pin-map file names the circuit it matches ([Applied EE, Hardware Versioning Sanity](https://applied-ee.github.io/ee-notebook/docs/design-development/iteration-and-revision-control/hardware-versioning-sanity/)).

## The check

`docs/tools/check_versions.py` enforces rules 2, 3, 5 and 6 and circuit rules 3 and 6 on every pull request (`.github/workflows/design-versions.yml`). It fails when:
- `docs/design/` or `cad/` holds more than one `rig-vN` folder, or `docs/design/` holds anything else;
- a Markdown file in a version folder lacks the status line, names another version, or says it is replaced;
- a Markdown file in the archive does not say it is replaced by a later version;
- a pull request adds, edits or deletes a file in the archive, except by moving it there from the matching version folder;
- the circuit document lacks its circuit status line, names another circuit version, or says it is replaced;
- a Markdown file in `docs/archive/circuit-vN/` does not say it is replaced by a later circuit version, or a pull request changes that folder other than by moving files into it.

Run it before committing design files: `python docs/tools/check_versions.py --base origin/main`.

Approval: rig-level versions, one folder per version, the status line, the archive and this check are what Stuart chose on a decision card ("Yes, set it up", 12 Dec 2026 01:34Z). The check itself is Claude's idea. It applies the ASME and NASA practice of a unique identifier and a marked replacement for every version ([NASA SE Handbook 6.5](https://www.nasa.gov/reference/6-5-configuration-management/): "unique identifiers for a product and its configuration documentation"). The automatic check follows the rule-change skill's point that a rule which cannot bend needs a check, not emphasis.

Circuit versions: Stuart chose "Yes, set it up" on a decision card (12 Dec 2026 02:20Z). Two parts are Claude's ideas: calling the 2023 circuit circuit v1, to match rig v1, and extending the check to the circuit document.
