# Rig versions

Stuart versions whole rigs, not single parts (12 Dec 2026, his words: "Versions of rigs (original prototype ( what I made), polished prototype,  finalish design. I don't know the we need extensive versioning for every tweak to a part within those rig versions"). He asked for versioning mostly so Claude cannot mix versions up: "mostly so you can't mess it up".

| Label | Stuart's name | Status |
|---|---|---|
| rig v1 | original prototype (what he made, Cracker) | Built; no design files in this repository |
| rig v2 | polished prototype | Current: being designed |
| rig v3 | finalish design | Later |

## Rules

1. **Say the rig version.** Name parts and files with it, for example "rig v2 dial holder". FarmBot's naming rule is the reason: while a new version is being developed, leaving the version out lets one name mean two parts ([FarmBot part naming convention](https://meta.farm.bot/v2022/technology/hardware/part-naming-convention)).
2. **One folder per rig version.** Design files go in `docs/design/rig-vN/<subject>/`, where `<subject>` is `rig` for the whole rig or the part's name (for example `docs/design/rig-v2/dial-holder/brief.md`). Released STEP files go in `cad/rig-vN/<part>/`. Only the current version has folders there.
3. **Status line.** Every Markdown file in a version folder has this line within its first five lines: `Rig v2 · Status: Draft`, `Rig v2 · Status: Approved by Stuart <date>` or `Rig v2 · Status: Replaced by rig v3`. A reader sees the version and whether it is current before reading anything else. Old drawings are marked the same way: "REPLACED WITH CHANGE BY" the new one ([ASME Y14.35 summary, NDIA](https://ndia.dtic.mil/wp-content/uploads/2008/technical/GastonEngineeringDrawingsY14_35.pdf), slide 7).
4. **No revision labels inside a version.** Git records every change to a file, and Fusion numbers every save. The step 5 print record writes down the git commit and Fusion version of each print, so each print traces to exactly what was printed.
5. **Starting the next version.** In one pull request: set every status line in the old folders to `Replaced by rig vN`, then move `docs/design/rig-vN/` to `docs/archive/design/rig-vN/` and `cad/rig-vN/` to `cad/archive/rig-vN/` with `git mv`. Parts carried over unchanged are copied into the new version's folder with a new status line.
6. **Archive.** Do not read `docs/archive/` or `cad/archive/` unless the thread's brief names the file, for example step 1 item 8 reading the last version's lessons. Never edit the archive. The reason: language models given old and new documents together are "significantly influenced" by the outdated ones and favour what appears most often ([Xu et al., EMNLP 2024](https://aclanthology.org/2024.emnlp-main.486.pdf), sec. 3.2). Folder names and paths are signals an agent uses to judge relevance ([Anthropic, context engineering](https://www.anthropic.com/engineering/effective-context-engineering-for-ai-agents)), so the old version is kept out of the working folders, not only labelled.

## The check

`docs/tools/check_versions.py` enforces rules 2, 3, 5 and 6 on every pull request (`.github/workflows/design-versions.yml`). It fails when:
- `docs/design/` or `cad/` holds more than one `rig-vN` folder, or `docs/design/` holds anything else;
- a Markdown file in a version folder lacks the status line, names another version, or says it is replaced;
- a Markdown file in the archive does not say it is replaced by a later version;
- a pull request adds, edits or deletes a file in the archive, except by moving it there from the matching version folder.

Run it before committing design files: `python docs/tools/check_versions.py --base origin/main`.

Approval: rig-level versions, one folder per version, the status line, the archive and this check are what Stuart chose on a decision card ("Yes, set it up", 12 Dec 2026 01:34Z). The check itself is Claude's idea. It applies the ASME and NASA practice of a unique identifier and a marked replacement for every version ([NASA SE Handbook 6.5](https://www.nasa.gov/reference/6-5-configuration-management/): "unique identifiers for a product and its configuration documentation"). The automatic check follows the rule-change skill's point that a rule which cannot bend needs a check, not emphasis.
