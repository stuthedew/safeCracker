---
name: design-decision
description: Use when starting the design of the rig or a part (for example "let's start the final gripper design"), choosing a concept, approach, mechanism or geometry for a robot subsystem, evaluating Stuart's or anyone's proposed design, or moving between design phases.
---

# Design process

Stuart asked that a design request never be answered with a design "spit out" before the idea is fleshed out. Designs therefore go through six steps in order; steps 1, 2 and 5 end with his OK, steps 3 and 4 with a report. The order counters anchoring on earlier builds (including his), untested ideas, and self-review blind spots. The full definition of each step, with its sources, is in `docs/design-process/`; read a step's file before starting that step.

## Around every step

- Steps 1-3 run once for the whole rig before any part. A request for a part when the rig has no brief yet starts with the rig's step 1; say so. Take Stuart's part names at face value: the gripper is the dial holder, not the rig (Stuart, 10 Dec: "It's dial holder. The whole thing is the safe cracker."). Each part then runs the steps, citing the rig's documents. Outputs go in `docs/design/<subject>/`.
- Parts with no load or alignment role (a cable clip, a cover) may go through the steps together, one card per step for the batch. A snap fit or clamp still has a load case.
- Before Stuart sees a step's draft, run the "Fresh-context review" below; the reviewer tests each element against his null hypothesis that it cuts corners, departs from best practice or is under-researched (project rule 1).
- Stuart wants only what is critical. Steps 1, 2 and 5 end with a decision card and one short message giving the context and numbered, specific questions. Steps 3 and 4 end with a short report: choosing a concept or a size is engineering, so Claude decides and says why (Stuart, 11 Dec: "Isnt that an engineering question?"). Ask him only about intent or a trade-off he owns.
- A change to a part designed through this process re-enters at the step it touches (a print setting at step 4, a hole size at step 5) and re-runs that step's checks (change control, NASA SE Handbook 6.5). A part made before the process (Cracker, the encoder bracket) is reviewed under project rule 8 and the `printable-part-design` skill, with any print setting given a basis as in step 4, item 12.
- An unknown input is carried as "to be resolved" with a best estimate, but no decision that depends on it closes until it is calculated, looked up, or measured by Stuart (project rule 4).
- When comparing options partway through, count only the cost still to come, not the effort already spent.
- When evidence about how people think (fixation, brainstorming, debriefs) is applied to work Claude does, check the AI research too and say which holds (Stuart, 9 Dec).

## The steps

1. **Frame the task** (`step-1-frame.md`). A 10-item task brief, each item sourced or marked Assumed or Open. Ask only about Open items and assumptions that change the work. No designs, sketches, part numbers or other robots yet. Every part gets the full brief. Cracker's measured vault-and-table geometry goes in as constraints and its problems as lessons; its part shapes stay out.
2. **Requirements from first principles** (`step-2-requirements.md`). Functions; one-idea "shall" requirements with numbers derived from physics and sources; demand or wish; a verification method each; outer load cases; the total error budget. No concepts yet.
3. **Concepts** (`step-3-concepts.md`). Ask Stuart for his ideas before showing any. Build a function-means chart, then strategies, then at least two concepts, with up to three independent helper sessions adding their own. Screen against demands with quick calculations, then detail the survivors (see "Feasibility and fabrication"). Only then look at prior builds, Cracker included; a consensus of professionals doing the same task outweighs Claude's own reasoning. Compare with a Pugh matrix, Cracker as the first reference concept, without weights; use weighted scoring only if two stay close. Run a premortem, then the fresh-context review, then choose and report (see "Present the options"), keeping a backup. For each part after the rig, first ask whether a concept choice is still open; if the rig concept already fixes it, record that in one line. An idea Stuart raises for a later version (a magnetic safe mount) is recorded as a step-3 candidate for that version; if he asks what you think, give a short first-principles assessment (project rule 8).
4. **Layout and sizing** (`step-4-layout.md`). Published design practice for each element first (item 0 of the file: handbooks, design studies, professional products), then layout, load path, constraint check, error-budget split, filament, orientation, hand-calculated sizes. Simulation never picks a shape before that research. Simulate in CalculiX only for a question written down first that hand calculation cannot settle. Check each new kind of analysis on a published known-answer problem first, and every run with a hand estimate, mesh convergence and reaction forces, ending with a picture summary for Stuart. Every print setting gets a stated basis (item 12 of the file), never "more walls because more is stronger". One calibration beam per filament-and-settings combination checks the model against reality; ask for it as soon as the filament is chosen, so it does not hold up the step.
5. **Detail and print prep** (`step-5-detail.md`). The `printable-part-design` skill, plus change control against the step-4 layout, a fit table, a verification plan written before printing, a one-action print package and a print record.
6. **Verify and learn** (`step-6-verify.md`). A verification matrix to the plan, the guard band near limits, validation on the vault by Stuart, a debrief right after, and lessons written into the working files.

Designing a subsystem that is not a printed part (a sensing approach, a mechanism of bought parts) runs steps 1-3, then the `part-selection` or `bench-test` skill. Buying a part on its own, such as a spare, follows `part-selection` only.

## Feasibility and fabrication

For each concept, list each input with units and source, and mark unsourced inputs as assumptions with their basis. Give the expected signal or effect, the noise or limit opposing it, and their ratio with its uncertainty. Drop a concept that fails, and say why. When an input is unknown, name the measurement that would supply it. Say how each concept is built: printed on the X1C, bought off the shelf, or both, with a stock metal part where metal stiffness is needed.

## Present the options

Judge holistically. List only options that genuinely meet the requirements, each with its real trade-offs: performance, cost including shipping, delivery time, system simplicity, and anything else that matters. When the choice is engineering (a concept, a size, a mechanism), choose one and report it with the reasons; when it turns on his intent or a trade-off he owns (money, delivery time, his time), recommend one and ask. When only one option is good, say so. When the good options are close and one is Stuart's, pick his.

## Fresh-context review

Before showing Stuart a step's draft, recommending a purchase, or fixing geometry, have a subagent review it. Give it the requirements and candidates but not your conclusion, because models self-correct poorly without outside review (Huang et al., ICLR 2024). Stuart has given standing approval for this.
