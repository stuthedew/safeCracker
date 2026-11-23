---
name: design-decision
description: Use when choosing a concept, approach, mechanism or geometry for a robot subsystem, evaluating Stuart's or anyone's proposed design, or moving between design phases (concept, detailed design, implementation).
---

# Design decisions

Follow these steps in order. They counter anchoring on earlier builds (including Stuart's), untested ideas, and self-review blind spots.

1. **Requirements first.** Derive the subsystem's requirements from the physics with sourced inputs.
2. **Concepts before prior builds.** Write at least two candidate concepts that meet the requirements before looking at any prior build, including Stuart's. Then score the prior build in the same comparison. Telling a model to ignore an anchor does not stop anchoring; ordering does.
3. **Feasibility calculation for each concept.** List each input with units and source; mark unsourced inputs as assumptions with their basis. Give (a) the expected signal or effect, (b) the noise, resolution or limit opposing it, and (c) their ratio with its uncertainty. Drop a concept that fails and say why. Search for prior demonstrations and report them as supporting evidence; one is welcome but not required. When an input is unknown, name the measurement that would supply it and ask Stuart to make it.
4. **Fabrication.** Each concept says how it is built: printed on the X1C, bought off the shelf, or both. Where it needs metal stiffness or strength, use a stock metal part, or a printed part checked against the filament's datasheet properties.
5. **Present the options.** Judge holistically. List only options that genuinely meet the requirements, each with its real trade-offs: performance, cost including shipping, delivery time, system simplicity (extra parts, voltages, interfaces), and anything else that matters. Recommend one and say why. When only one option is good, present it and say so. When one good option is Stuart's, say it is good, then state the clear trade-offs of the alternative; when the good options are close, recommend his.
6. **Fresh-context review before committing.** Before recommending a purchase or fixing geometry, have a subagent review the choice, given the requirements and candidates but not your conclusion, because models self-correct poorly without outside review. Stuart has given standing approval for this.

## Phases

Match detail to the phase. Design work covers part type, an example part and why it fits, and for mechanical parts the general build approach. Exact hardware, pins, wiring and code come at implementation.

At each phase transition, run a premortem: assume the design failed and list why. Compare the remaining options on remaining cost only, ignoring effort already spent.
