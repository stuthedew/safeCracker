# Design process for printed parts

This is how a part, or the whole rig, goes from Stuart's request to a verified print. Stuart asked for it on 9 Dec 2026, so that "lets start the final gripper design" leads to a fleshed-out idea instead of a design that is "spit out" at once. He and Claude defined the process one step at a time on 9 and 10 Dec 2026. The `design-decision` skill tells Claude how to run it.

| Step | Output | Definition |
|---|---|---|
| 1. Frame the task | `docs/design/rig-vN/<subject>/brief.md` | [step-1-frame.md](step-1-frame.md) |
| 2. Requirements from first principles | `requirements.md` plus calculation scripts | [step-2-requirements.md](step-2-requirements.md) |
| 3. Concepts | `concepts.md`, sketches, scripts | [step-3-concepts.md](step-3-concepts.md) |
| 4. Layout and sizing | `layout.md`, scripts, simulation files and picture summaries | [step-4-layout.md](step-4-layout.md) |
| 5. Detail and print prep | Fusion design, STEP file, print package, `detail.md` | [step-5-detail.md](step-5-detail.md) |
| 6. Verify and learn | `verification.md`, lessons in the working files | [step-6-verify.md](step-6-verify.md) |

Every output lives in the folder of its rig version (rig v1 original prototype, rig v2 polished prototype, rig v3 finalish design) and opens with a status line; [versions.md](versions.md) has the rules and the automatic check.

Steps 1, 2 and 5 end with Stuart's OK on a decision card: the brief and requirements state his intent and scope, and printing spends his time and filament. Steps 3 and 4 end with a short report, because concept choice and sizing are engineering questions (Stuart, 10 Dec 21:34Z and 11 Dec 01:55Z; step 3, "Ends with"). Since 10 Dec 01:41Z he has asked to see only what is critical: "If there is anything critical you need me to review give me clear concise message her with approriate context and specfic questions(follow best practice technical writing guidelines)".

[fea-example/](fea-example/) holds the CalculiX feasibility check behind step 4 (a cantilever within 1.6% of beam theory) and the script that draws the picture summary.

The sections below were copied from the working record kept while the steps were defined. Time stamps are UTC on 9 Dec 2026 unless marked otherwise.

## Who set each decision (Stuart 9 Dec 16:43Z)

Stuart asked that write-ups separate what he asked for from what Claude proposed and he accepted, because the bar to change them differs.
- **Stuart's request (S):** change only after Claude presents a case and Stuart decides. Includes choices he made between options on a card.
- **Claude's proposal, accepted (C):** he agreed or did not object; Claude may change it when a compelling reason appears, and reports the change and why.

S, Stuart's requests:
- Don't jump to a design; research a best-practice flow, present it, then drill into each step together (15:27Z).
- First-principles approach (15:28Z).
- Use Fusion's tools "where appropriate" (simulation etc.) and consider 3D-printing strength settings (15:30Z); simulation tool not chosen, compare options (16:23Z).
- Simulate geometry and print settings together "where appropriate" (15:55Z).
- Simulation tool: CalculiX only, run by Claude; each new kind of analysis first checked on a published known-answer problem; Fusion as fallback. History: Stuart tapped "Approve, pilot both tools" (00:54Z), then asked (00:55Z) "why do we need to pilot fusion if CalculiX does same thing and you can do it without me having to click buttons? Honest question"; Claude agreed and offered the switch; Stuart 00:57Z: "Calculix only. But can you still give me visuals on simulation so i can watch and understand what is going on to (can be summary after the simulation is run) just because i find it interesting".
- Request: every simulation ends with a picture summary for Stuart (mesh, deformed shape, stress map, convergence plot, a plain sentence each) (00:57Z).
- Constraints common to every printed part set once and applied on top of part-specific ones (15:53Z, as a question; the idea is his).
- Next rig: polished, Sparrows-specific, fully functional, no adjustability unless a specific need appears (15:58Z, 16:39Z).
- A fresh thread per step (16:00Z); superseded at 22:39Z: "Don't ask me to approve a new thread to continue every time".
- Every part gets the full step-1 brief, no cut-down version (16:19Z).
- Other robots wait until step 3 (16:19Z, chosen on a card over a "problems only" option).
- Print settings (wall count, infill type and density) derived for each part from best practice, calculation or simulation where appropriate, never picked as "more than usual" (16:53Z).
- Project rules 1 and 8 (PR #187, merged 17:19Z): a hedge such as "where appropriate" triggers best-practice research, never a decision from memory (16:59Z); Claude's own approach only "as a last resort when no best practice that applies", "clearly be labeled as your idea", tested with "the null hypothesis being it's a bad idea that cuts corners or doesn't follow best practice, isn't adequately researched etc. Only present it to me if null hypothesis fails" (17:02Z). Applies to defining steps 3-6.

- No life tests and no scheduled inspections: parts here are one-offs, designed with margin and reprinted if they fail in use (11 Dec 00:12Z: "We aren't doing life cycle testing. This isn't a production part. It's a one off"; 00:14Z: "It's still asking for mid cycle inspections"). Replaces the life-test rule added with the scoping fixes.

C, Claude's proposals he accepted:
- The six steps, their contents and order, and the stop for his OK after each (15:58Z "ok sounds all good").
- Steps 1-3 once for the whole rig before any part; how later steps scale for simple parts is settled under "Scaling" in Agreed flow.
- The three constraint layers and where each lives.
- The step-4 loop details (orientation, walls and infill, Z-strength check); Strecs3D is only a candidate.
- Each version as its own pass; clean interfaces only at gripper-to-shaft and rig-to-safe (16:00Z "sounds good").
- Step 1's ten items, how it runs, and saving the brief at docs/design/<subject>/brief.md (since 12 Dec under the rig version folder; see [versions.md](versions.md)).
- Step 2's contents, how it runs, and saving the list at docs/design/<subject>/requirements.md (now under the rig version folder) (Stuart tapped "Approve revised step 2", 22:38Z; see Step 2 as agreed).
- Full step 2 for every part, no light pass (Claude extended his step-1 ruling; labelled as Claude's idea).
- Writing the agreed flow into the skills after all six steps.
- Step 3's contents and how it runs (Stuart 10 Dec 00:43Z, answering the step-3 card: "whatever is researched best practice"). This includes the per-part gate (option A, the researched Pahl & Beitz option); Claude picked it under his delegation, so it is C, not S.
- Four scoping additions (10 Dec): life events with how often, how long and a failure definition, and Stuart's usage targets labelled Objective, in step 1 item 4; service life and storage in step 2's checklist; cycle counting in step 2. Stuart 22:16Z: "as long as they are the best way to achieve what we want, aren't reinventing the wheel on the best way to do it, and are the right choice then i agree". Sources: NASA SE Handbook 4.1, Pugh's product design specification, ReliaSoft, NASA-STD-5017B.

## Stuart's additions, in his words (9 Dec)

Quote these, never a paraphrase, and keep his qualifiers. Each line says whether it is intent, a request, a suggestion, a question or information.
- Intent (15:28Z): "Want to use a first principles approach in design".
- Intent (15:30Z): "should leverage fusions tools where appropriate (simulation etc) to optimize design. Will need to make sure that 3d printing aspects are considered (print orientation important given asymmetric strength based on layer lines, figure out wall thickness, infill pattern, infill density, other settings as indicated for strength)". Note "where appropriate": no simulation tool is chosen. Stuart 16:23Z: "I anticipate this is the route we pick, but still want to consider others to make sure we don't have premature closure on a set up" and "Not locking us in without thought". Compare simulation options when step 4 is defined, Fusion as one candidate. (Building the CAD models in Fusion via MCP was decided separately on 8 Dec.)
- Suggestion (15:32Z): "potentially use stuff like this [CNC Kitchen video] (or updated approach since old video". A candidate, not a decision.
- Information (15:50Z): "education has unlimited cloud credits for fusion FYI. Doesn't mean we have to use for sim if better option, but take that into account". It removes cost as a reason against Fusion studies; it does not choose Fusion. Autodesk's Education product manager says extensions are free for education: https://forums.autodesk.com/t5/fusion-support/fusion-360-extensions-credits-help/td-p/11760687
- Question, answered yes (15:53Z): "Can we set constraints for stuff like that globally, and then just understand when we print a part, those constraints apply in addition to part specific ones?" Claude proposed the three constraint layers below; Stuart then said "ok sounds all good".
- Request (15:55Z): "can we use simulation where appropriate for part geometry as well as infill settings etc. when appropriate. Like we should simulate part design and printing settings, and those things should work synergistically". Note "where appropriate" and "when appropriate": simulate when it answers a stated question, not by default.
- Intent (15:58Z): "the rig I want to design is the next prototype rig that is a polished version of what I have now (specific to sparrows vault, doesn't need to be adjustable as a proof of concept but fully functional). Once that's all figured out, then down the road, expand to maybe a universal gripper, safe mount with magnets or something, etc". Note "doesn't need to be adjustable": adjustability is not required, and it is not forbidden. Note "maybe ... or something": later versions are ideas, not commitments.
  - Clarification (16:39Z): "My current prototype fits the sparrows vault with both sitting on a table. I figured we'd probably use the original prototype at least for alignment and such. When I said it doesn't need to be adjustable, I was trying to say I didn't think it needed to be adjustable since we have the info from first prototype and can remeasure if needed, but didn't want to give a hard prohibition incase there was an edge case I wasn't thinking ... But I really don't want to go down an unnecessary rabbit hole of making it adjustable if we didn't need to for the next sparrows specific prototype". Reading: design fixed geometry for the Sparrows vault on a table, with numbers taken from the first prototype (remeasured if needed); add adjustability only if a requirement shows a specific case that needs it, and say which. In the step-1 brief, the vault-and-table geometry measured on Cracker goes in as constraints with Stuart's measurement as source (item 6); Cracker's part shapes stay out (item 8).
- Request (16:53Z): "Also, for "Print strength: Prusa, perimeters over infill" yes, that is true and well known principle. But the question comes down to how much infill vs wall. How many walls, what type of infil? How much? The niave approach is just pick an arbitrary number of walls than you normally do and pick an arbitrary infill percentage that is higher than you normally do. What I'm hoping from you is a little more nuanced decision making using best practice, calculations, or simulation where appropriate. Not just, "we normally do 3 walls but we want this to be strong so we will do 5 because 5 is more than 3."" Step 4 must give each print setting a stated basis (a cited test, a calculation, or a simulation result), and say which.

## Agreed flow

1. Frame the task. Goal, where the part sits in the rig, how it is set up and used on each safe, constraints, what "done" means. Questions only, no designs.
2. Requirements from first principles. Functions; a number for each derived from physics with sources; hard requirements vs wishes; a verification method each (test, demonstration, inspection, analysis). List opens with "layers 1 and 2 apply".
3. Concepts. At least two, in words, sketches and quick calculations (Slocum FRDPARRC table: functional requirement, design parameter, analysis, references, risk, countermeasures). Only then look at other robots and practitioners' builds. Compare, recommend, fresh-context review.
4. Layout and sizing (embodiment). Load path and stiffness, bought parts. Loop: FEA on the shape where a written question needs it (tool decided 10 Dec 00:57Z: CalculiX only, see step-4-layout.md) -> orientation so loads run along layers -> walls (count) and infill (type, density) sized from the stresses, each with its basis per Stuart 16:53Z, not a rule of thumb -> re-check stresses vs the filament's across-layer (Z) strength -> change shape -> repeat. Variable infill (Strecs3D a candidate) only when a mass or print-time wish exists; see step-4-layout.md item 12d. Premortem.
5. Detail and print prep. Full Fusion model to cad/README rules, print_check.py, test coupons for fits, a one-action print package (settings sheet as the fallback; see step-5-detail.md).
6. Verify and learn. Check the print against each requirement by its method; record results and lessons in the repo.

Around it:
- Stop for Stuart's OK after steps 1, 2 and 5 (decision card); steps 3 and 4 end with a report (changed 11 Dec at his objection to a concept card). No step's output feeds the next until he has looked at it (Stuart, 11 Dec 06:00Z, standing: "I want you to run the output from each step for the next step for me to look at first").
- Steps 1-3 run once for the whole rig before any part.
- Scaling (settled 10 Dec; the earlier "light pass for simple parts" idea is replaced by these rules). Step 1: Stuart 9 Dec 16:19Z, "No cut down brief. Should be standard approach for all" -> every part gets the full step-1 brief. Step 2 also runs in full for every part (agreed 22:38Z; detail scales with the part per INCOSE C2). Step 3 for parts: the Pahl & Beitz gate (agreed 10 Dec, see step-3-concepts.md). Step 4: every part gets all items; simulation scales by itself ("where appropriate"); a part with no load case (after assembly loads are checked) gets the maker's profile with that basis (agreed 10 Dec). Steps 5-6 scaling as in their definitions (review in step 5 only for load/alignment parts; step 6 rows per part, vault validation per version).
- Constraint layers: (1) every printed part = cad/README.md, add room temperature range and filaments on hand; (2) whole rig, from the rig's run of steps 1-3 (safes it fits, torque-path stiffness, stepper surface temperature); (3) the part, plus exceptions. NASA calls layer 1 "crosscutting requirements" (https://www.nasa.gov/reference/4-2-technical-requirements-definition).
- Versions: each version is its own pass, scoped in step 1. Future items are recorded as later versions, not current requirements. Architecture (Claude's proposal at 15:59Z; Stuart's next message, 16:00Z, began "sounds good" and asked for a new thread): clean interfaces only where a later swap is expected (gripper-to-shaft, rig-to-safe mount); everything inside the torque path designed together for stiffness (Ulrich 1995, Research Policy 24:419, pp. 427, 432, 436: https://me.psu.edu/simpson/courses/me546/ulrich.RP95.prod-arch.pdf).

## Sources behind the flow

- Generic core shared across models: Gericke & Blessing, ICED 2011 https://designsociety.org/download-publication/30438/comparisons_of_design_methodologies_and_process_models_across_domains_a_literature_review
- Pahl & Beitz phases and "never systematic for its own sake": https://theoriesaboutengineering.org/gerhard_pahl_and_wolfgang_beitz.html
- NASA SE Handbook 4.0 (implementation-free needs), 4.4 (recursion), Appendix C (requirement writing): https://www.nasa.gov/reference/4-0-system-design-processes , https://www.nasa.gov/reference/4-4-design-solution-definition/ , https://www.nasa.gov/seh/appendix-c-how-to-write-a-good-requirement
- Slocum, FUNdaMENTALs Topic 1 (FRDPARRC slide 1-13; ten steps slide 1-15; solid models from step 5): https://ocw.mit.edu/courses/2-75-precision-machine-design-fall-2001/fde22c3c1be52641434edbadc992dc84_topic1designisaprocess.pdf
- Fixation: Crilly 2019 review of Jansson & Smith 1991 https://core.ac.uk/download/237398528.pdf ; Linsey et al. 2010 J Mech Des 132(4):041003 https://www.lrdc.pitt.edu/Schunn/papers/JMD041003.pdf
- Hobby scale: FRC 1511 https://penfieldrobotics.com/robot-design-process ; FIRST Design 101 https://www.firstinspires.org/hubfs/web/program/frc/resources/design-101.pdf
- Fusion: tokens https://help.autodesk.com/cloudhelp/ENU/Fusion-CloudCredits/files/GUID-97268379-A0C4-4426-8929-2FB3F3FB439C.htm ; isotropic only https://forums.autodesk.com/t5/fusion-design-validate-document/3d-printed-material-for-fea/td-p/6378125 ; no simulation API (Stuart clicks Solve) https://forums.autodesk.com/t5/fusion-api-and-scripts-forum/can-the-api-used-for-simulation-features/m-p/11242438
- Printed-part FEA: Scapin & Peroni 2021 https://pmc.ncbi.nlm.nih.gov/articles/PMC8399301 ; Gonabadi et al. 2022 (about 9% error at 100% infill, worse at 50%) https://link.springer.com/article/10.1007/s00170-021-07940-4
- Print strength: Prusa, perimeters over infill https://help.prusa3d.com/en/article/layers-and-perimeters_1748 ; CNC Kitchen hook https://hackaday.com/2019/02/06/finite-element-analysis-results-in-smart-infill ; Strecs3D https://3dprinting.com/news/keios-strecs3d-brings-free-stress-driven-infill-to-3d-printing-slicers/ ; Stuart's video = CNC Kitchen "SIMULATION in FUSION 360: IMPROVE the STRENGTH of your 3D prints!" https://www.youtube.com/watch?v=LBZAH5RMR2c (contents not read: YouTube fetch limited)
