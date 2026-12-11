# Step 2, Requirements from first principles (agreed 9 Dec 2026)

Purpose: turn the brief's plain-words "done" (item 7) into numbered requirements, each with a number derived from physics and a way to check it, before any concept exists. Output: `docs/design/<subject>/requirements.md` next to the brief; each calculation saved as a script in the same folder so it can be rerun. Ends with Stuart's OK on a decision card; then it is the baseline.

Approval: Claude's proposal (C). Draft posted ~17:00Z; tested against Stuart's null-hypothesis rule by a fresh-context reviewer (null rejected for 10 of 14 elements; 4 fixed); Stuart tapped "Approve revised step 2" 22:38Z.

Contents:
1. Opens "layers 1 and 2 apply".
2. Function list: verb + noun, no solution (NASA 4.2 functional requirements; Stone & Wood 1999 verb-object form).
3. Requirements: one "shall" sentence, one idea, a number with units and a limit or tolerance, or pass/fail where no number fits. Types: function, performance, interface, environment and life (NASA 4.2; INCOSE R18, R31).
4. Derivation: inputs with units and sources, physics, result with uncertainty. Margin only with a researched basis (rule 1). Unknown input = TBR (to be resolved) with best estimate and the action that settles it; calculation or lookup first, Stuart's measurement last (his 8 Dec rule) (NASA Appendix C).
5. Load cases at the outer interfaces only (dial, safe, table): size, direction, hold time (printed PETG creeps: Stankevics et al. 2025), cycles, temperature. Cycles: count each kind separately (for example removals, runs, torque reversals, hard stops) from the brief's item 4 over the life, then add setup, test and contingency cycles (NASA-STD-5017B 4.19.3.3 worked example). Internal loads wait for step 4, which sizes orientation, walls and infill from them (Stuart 16:53Z).
6. Error budget: step 2 sets only the total allowed angle and torque error on the measurement path; the split among parts happens in steps 3-4 (Slocum uses it to judge concepts).
7. Demand or wish: each numeric requirement has a marginal value (demand: a concept missing it is dropped) and an ideal value (wish: ranks concepts in step 3). Wishes carry a priority (INCOSE A34). Claude proposes labels; Stuart confirms, because they set what counts as done (Mattmann et al. ICED 2015 citing Pahl & Beitz; Ulrich & Eppinger).
8. Verification method each: test, analysis, inspection or demonstration, with pass criterion (NASA 5.3). Analysis-verified ones name the question a simulation must answer; tool chosen in step 4.
   - Life requirements state the use, the cycle count, and the failure definition (ReliaSoft). Parts here are one-offs, so there is no life testing and no scheduled inspection (Stuart, 11 Dec 00:12Z: "We aren't doing life cycle testing. This isn't a production part. It's a one off"; 00:14Z, on scheduled checks: "It's still asking for mid cycle inspections"). Margin is designed in, and a part that fails in use is reprinted. NASA-STD-5017B A.2.12 gives the life test factor's purpose as confidence that "another unit will last as long"; a one-off has no other unit.
   - Calculation sizes the part for low stress, but it cannot predict printed-part wear or fatigue: a printed PETG press fit lost about a third of its press-in force after one cycle, with nothing studied past two (Jovanović Pešić et al. 2025); machined nylon press fits are calculated, then "must be experimentally validated" (Tasić et al. 2025); printed-part fatigue results do not generalize (Bakhtiari et al. 2023). So leave generous margin on wear-prone features.
   - Where a failure would go unseen (such as the dial holder slipping, which the angle sensor cannot see), name a step Stuart already does in normal use that would reveal it, such as reading the dial number at the index line when setting the dial position. Add no new inspection.
9. Traceability both ways: each requirement names its brief item; each "done" item has at least one requirement (NASA 4.2, Appendix C).

How it runs:
1. Claude drafts from the brief only. No concepts, no other robots.
2. Completeness pass: the brief's life phases (Mattmann et al. type 2, life-cycle requirements) and the main-headings checklist (geometry, kinematics, forces, energy, material, signals, safety, ergonomics, production, quality control, assembly, transport, operation, maintenance, recycling, costs, schedule), plus service life and storage from Pugh's product design specification. Storage matters for printed parts left under load, such as a press fit left in place, because they creep. Checklists raise counts (Becattini & Cascini 2014: 45 vs 17) but do not prove completeness.
3. Fresh-context reviewer: NASA's six validation questions, plus no conflicts and consistent units (INCOSE C11), and assumptions confirmed before baselining (NASA Appendix C).
4. Stuart reads the whole list (NASA: "do the requirements satisfy stakeholders?"); Claude also asks about TBRs needing his measurement and demand/wish labels.
5. Stuart approves on a card; list becomes the baseline. Changes after step 3 are expected (Ulrich & Eppinger refine specifications after concept selection) and go back to him.

Claude's own ideas, labelled and tested: calculation scripts next to the list; a fresh-context reviewer instead of a formal requirements review board (from the design-decision skill's "Fresh-context review"); full step 2 for every part. Left out on purpose: needs-metrics matrix and QFD (built for many customers; one user here).

Sources for step 2 (checked 9 Dec):
- NASA SE Handbook 4.2 https://www.nasa.gov/reference/4-2-technical-requirements-definition ; Appendix C https://www.nasa.gov/seh/appendix-c-how-to-write-a-good-requirement ; 5.3 https://www.nasa.gov/seh/5-3-product-verification ; 4.3 https://www.nasa.gov/seh/4-3-logical-decomposition
- INCOSE Guide to Writing Requirements v4 summary (C2, C11, R1, R18, R31, A1, A34) https://www.incose.org/docs/default-source/working-groups/requirements-wg/guidetowritingrequirements/incose_rwg_gtwr_v4_summary_sheet.pdf
- Mattmann, Gramlich & Kloberdanz, ICED 2015 https://designsociety.org/download-publication/37811/THE+MALICIOUS+LABYRINTH+OF+REQUIREMENTS+-+THREE+TYPES+OF+REQUIREMENTS+FOR+A+SYSTEMATIC+DETERMINATION+OF+PRODUCT+PROPERTIES
- Ulrich & Eppinger target specifications (Recktenwald slides) https://web.cecs.pdx.edu/~gerry/class/ME491/pdf/Engineering_Requirements_slides.pdf
- Slocum, Error Budgets https://meddevdesign.mit.edu/wp-content/uploads/simple-file-list/FUNdaMentals-Chapters/Precision-Machine-Design-Error-Budget.pdf
- Stone & Wood 1999, functional basis https://scholarsmine.mst.edu/mec_aereng_facwork/5683
- Becattini & Cascini 2014 https://www.designsociety.org/download-publication/35156/general-purpose_requirements_checklist_for_improving_the_completeness_of_a_design_specification ; main-headings checklist (unattributed, FAMU) https://web1.eng.famu.fsu.edu/~haik/ime.dir/notes.dir/wrd/figure%206-1.doc
- NASA-STD-5017B (2022), Design and Development Requirements for Mechanisms, 4.19.3: life test cycles = all operational and ground cycles (test, installation, maintenance) plus contingency, times 2.0 (4.0 where failure could cost a life); stops hit every cycle; performance test on first and last cycles. Written for spaceflight mechanisms, so its numbers fit this robot only moderately. https://standards.nasa.gov/sites/default/files/standards/NASA/B/2022-12-06-NASA-STD-5017B-Approved.pdf
- ReliaSoft and Pugh: see step 1's sources.
- Bakhtiari, Aamir & Tolouei-Rad 2023, Applied Sciences 13(2):904, review of printed-part fatigue: "it is hard to draw a general conclusion on the impact of each parameter"; prints "do not fully comply with the existing standards for the fatigue testing of polymers". https://www.mdpi.com/2076-3417/13/2/904
- Jovanović Pešić et al. 2025, Tribology in Industry 47(2):389, printed PETG press fit: about 33% lower press-in force and 17% lower pull-out force on the second cycle; more cycles left to future work. https://scidar.kg.ac.rs/bitstream/123456789/22638/1/M24-JovanovicPesic-Tribology%20in%20industry.pdf
- Tasić et al. 2025, Polymers 17(22):2971, machined PA6 press fit: calculated forces are "reference values that must be experimentally validated"; forces fell over the first two cycles and settled by the fourth. https://www.mdpi.com/2073-4360/17/22/2971
- Stankevics et al. 2025, Polymers 17(15):2075, PETG creep https://www.mdpi.com/2073-4360/17/15/2075
